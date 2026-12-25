// SPDX-License-Identifier: Apache-2.0
// CMSIS-DAP commands for SWD and JTAG, with the lines driven from the processor's GPIO. Grown from craftcore's
// examples/probe-pico.
//
// SWD, as the target sees it: the host changes SWDIO after SWCLK has gone low and the target samples it on the rising
// edge; the target changes SWDIO after a rising edge and the host samples it before the next one. A transaction is
// an 8-bit request, a turnaround, a 3-bit acknowledge, then 32 data bits and a parity bit (with a turnaround
// before them when the host sends, or after them when the target does).
//
// JTAG: TMS and TDI are sampled on TCK's rising edge, TDO changes after the falling one. Every access is one scan of 35
// bits, which carries the request out and brings back the acknowledge and the data of the access before it.
#include "dap.h"

#include <string.h>

#include "lines.h"

#ifndef PROBE_VERSION
#define PROBE_VERSION "0"
#endif
#ifndef PROBE_PRODUCT
#define PROBE_PRODUCT "ProbeCraft CMSIS-DAP"
#endif

enum {
    ID_INFO = 0x00, ID_HOST_STATUS = 0x01, ID_CONNECT = 0x02, ID_DISCONNECT = 0x03, ID_TRANSFER_CONFIGURE = 0x04,
    ID_TRANSFER = 0x05, ID_TRANSFER_BLOCK = 0x06, ID_TRANSFER_ABORT = 0x07, ID_WRITE_ABORT = 0x08, ID_DELAY = 0x09,
    ID_RESET_TARGET = 0x0A, ID_SWJ_PINS = 0x10, ID_SWJ_CLOCK = 0x11, ID_SWJ_SEQUENCE = 0x12, ID_SWD_CONFIGURE = 0x13,
    ID_JTAG_SEQUENCE = 0x14, ID_JTAG_CONFIGURE = 0x15, ID_JTAG_IDCODE = 0x16,
    ID_SWO_TRANSPORT = 0x17, ID_SWO_MODE = 0x18, ID_SWO_BAUDRATE = 0x19, ID_SWO_CONTROL = 0x1A, ID_SWO_STATUS = 0x1B,
    ID_SWO_DATA = 0x1C, ID_SWD_SEQUENCE = 0x1D, ID_INVALID = 0xFF,
    // Vendor commands, the same as craftcore's probe-pico has
    ID_VENDOR_PINS = 0x80,      // [0x80, swap]: SWCLK and SWDIO the other way round, on a probe wired by hand
    ID_VENDOR_BOOTSEL = 0x81,   // restart into the chip's USB bootloader, for a new firmware
    ID_VENDOR_VREF = 0x82,      // the target's level in millivolts (u16)
};
// Transfer request bits and acknowledges
#define REQ_APnDP     0x01
#define REQ_RnW       0x02
#define REQ_MATCH     0x10
#define REQ_MASK      0x20
#define ACK_OK        1
#define ACK_WAIT      2
#define ACK_FAULT     4
#define ACK_ERROR     8   // no acknowledge, or a parity error
#define ACK_MISMATCH  16
#define DP_RDBUFF     0x0C
#define DP_ABORT      0x00
#define OK            0
#define ERROR         0xFF

#define JTAG_DEVICES  8
#define IR_ABORT      0x08
#define IR_DPACC      0x0A
#define IR_APACC      0x0B
#define IR_IDCODE     0x0E
#define IR_UNKNOWN    0xFF

enum { PORT_NONE = 0, PORT_SWD = 1, PORT_JTAG = 2 };

static struct {
    uint8_t port;
    uint8_t idle;           // idle cycles after each transfer
    uint16_t wait_retry, match_retry;
    uint32_t match_mask;
    uint8_t turnaround;     // clocks
    bool data_phase;        // clock the data phase after WAIT and FAULT too (overrun detection on)
} dap = { .wait_retry = 100, .match_mask = 0xFFFFFFFF, .turnaround = 1 };

static struct {
    uint8_t count, index;               // devices in the chain, the one spoken to; device 0 is nearest TDO
    uint8_t length[JTAG_DEVICES];       // of each instruction register
    uint8_t ir;                         // what the device's instruction register holds
} chain = { .count = 1, .length = { 4 }, .ir = IR_UNKNOWN };

static volatile bool aborted;
static uint8_t swo_transport, swo_mode;
static uint32_t swo_baud = 1000000;

void dap_abort(void) { aborted = true; }
bool dap_connected(void) { return dap.port != PORT_NONE; }

// ---------------------------------------------------------------- bits

static inline void write_bit(uint32_t bit) { clk_lo(); dio_set(bit); delay(); clk_hi(); delay(); }
static inline uint32_t read_bit(void) { clk_lo(); delay(); uint32_t b = dio_get(); clk_hi(); delay(); return b; }
static inline void cycle(void) { clk_lo(); delay(); clk_hi(); delay(); }
static void tms(uint32_t bits, uint32_t n) { for (; n; n--, bits >>= 1) write_bit(bits); }

static void write_bits(uint32_t n, const uint8_t *data) {
    for (uint32_t i = 0; i < n; i++) write_bit(data[i / 8] >> (i % 8));
}

// ---------------------------------------------------------------- one SWD transaction

static uint8_t swd_transfer(uint8_t req, uint32_t *data) {
    uint32_t a = req & 0x0F;
    uint32_t parity = __builtin_popcount(a) & 1;
    uint8_t head = 0x81 | (a << 1) | (parity << 5);
    for (int i = 0; i < 8; i++) write_bit(head >> i);
    dio_in();
    for (int i = 0; i < dap.turnaround; i++) cycle();
    uint32_t ack = read_bit();
    ack |= read_bit() << 1;
    ack |= read_bit() << 2;

    if (ack == ACK_OK) {
        if (req & REQ_RnW) {
            uint32_t v = 0, p = 0;
            for (int i = 0; i < 32; i++) { uint32_t b = read_bit(); v |= b << i; p ^= b; }
            uint32_t pb = read_bit();
            for (int i = 0; i < dap.turnaround; i++) cycle();
            dio_out();
            if (pb != p) ack = ACK_ERROR;
            else if (data) *data = v;
        } else {
            for (int i = 0; i < dap.turnaround; i++) cycle();
            dio_out();
            uint32_t v = *data, p = __builtin_popcount(v) & 1;
            for (int i = 0; i < 32; i++) write_bit(v >> i);
            write_bit(p);
        }
        for (int i = 0; i < dap.idle; i++) write_bit(0);
        dio_set(1);
        return ack;
    }
    if (ack == ACK_WAIT || ack == ACK_FAULT) {
        if (dap.data_phase && (req & REQ_RnW)) for (int i = 0; i < 33; i++) cycle();
        for (int i = 0; i < dap.turnaround; i++) cycle();
        dio_out();
        if (dap.data_phase && !(req & REQ_RnW)) for (int i = 0; i < 33; i++) write_bit(0);
        dio_set(1);
        return ack;
    }
    // No acknowledge or a garbled one: wait out a data phase the target may still clock out
    for (int i = 0; i < dap.turnaround + 33; i++) cycle();
    dio_out();
    dio_set(1);
    return ACK_ERROR | ack;
}

// ---------------------------------------------------------------- one JTAG scan
// Each starts and ends in Run-Test/Idle

static void jtag_ir(uint8_t ir) {
    if (chain.ir == ir) return;
    uint32_t before = 0, after = 0, n = chain.length[chain.index];
    for (int i = 0; i < chain.count; i++) {
        if (i < chain.index) before += chain.length[i];
        if (i > chain.index) after += chain.length[i];
    }
    tms(0x3, 4);                                    // Select-DR, Select-IR, Capture-IR, Shift-IR
    uint32_t total = before + n + after;
    for (uint32_t i = 0; i < total; i++) {
        // The others get ones, which is BYPASS. So do the bits above the fourth of a longer register of an Arm port
        uint32_t b = i >= before && i < before + n && i - before < 4 ? ir >> (i - before) : 1;
        clk_lo(); dio_set(i + 1 == total); tdi_set(b); delay(); clk_hi(); delay();
    }
    tms(0x1, 2);                                    // Update-IR, Run-Test/Idle
    tdi_set(1);
    chain.ir = ir;
}

// Shifts `out` into the device's data register and returns what was in it. The first `head` bits go before the 32.
static uint32_t jtag_dr(uint32_t head_bits, uint32_t head_out, uint32_t *head_in, uint32_t out) {
    uint32_t before = chain.index, after = chain.count - chain.index - 1;    // one bit for each bypassed device
    uint32_t total = before + head_bits + 32 + after, v = 0, h = 0;
    tms(0x1, 3);                                    // Select-DR, Capture-DR, Shift-DR
    for (uint32_t i = 0; i < total; i++) {
        uint32_t k = i - before, b = 1;             // k wraps far up while i < before
        if (k < head_bits) b = head_out >> k;
        else if (k - head_bits < 32) b = out >> (k - head_bits);
        clk_lo(); dio_set(i + 1 == total); tdi_set(b); delay();
        uint32_t in = tdo_get();
        clk_hi(); delay();
        if (k < head_bits) h |= in << k;
        else if (k - head_bits < 32) v |= in << (k - head_bits);
    }
    tms(0x1, 2);                                    // Update-DR, Run-Test/Idle
    tdi_set(1);
    if (head_in) *head_in = h;
    return v;
}

static uint8_t jtag_transfer(uint8_t req, uint32_t *data) {
    uint32_t ack, out = req & REQ_RnW ? 0 : *data;
    jtag_ir(req & REQ_APnDP ? IR_APACC : IR_DPACC);
    uint32_t v = jtag_dr(3, (req >> 1) & 7, &ack, out);     // RnW, A2, A3
    for (int i = 0; i < dap.idle; i++) write_bit(0);
    if (ack == 2) { if (data && (req & REQ_RnW)) *data = v; return ACK_OK; }
    return ack == 1 ? ACK_WAIT : ACK_ERROR;
}

static uint8_t transfer_retry(uint8_t req, uint32_t *data) {
    uint8_t ack;
    for (uint32_t n = 0;; n++) {
        ack = dap.port == PORT_JTAG ? jtag_transfer(req, data) : swd_transfer(req, data);
        if (ack != ACK_WAIT || n >= dap.wait_retry || aborted) return ack;
        dap_busy();
    }
}

static uint8_t read_rdbuff(uint32_t *data) { return transfer_retry(DP_RDBUFF | REQ_RnW, data); }

// A read whose value comes with a later access: of an AP always, of the DP too over JTAG
static bool posted(uint8_t r) { return dap.port == PORT_JTAG || (r & REQ_APnDP); }

// ---------------------------------------------------------------- the commands

static inline uint16_t get16(const uint8_t *p) { return p[0] | p[1] << 8; }
static inline uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint8_t *put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; return p + 4; }

static uint32_t info(uint8_t id, uint8_t *out) {
    const char *s = NULL;
    switch (id) {
    case 0x01: s = "Hardcraft"; break;
    case 0x02: s = PROBE_PRODUCT; break;
    case 0x03: s = dap_serial(); break;
    case 0x04: s = "2.1.0"; break;
    case 0x09: s = PROBE_VERSION; break;
    case 0xF0: out[0] = 1; out[1] = 0x01 | 0x02 | 0x04; return 2;         // SWD, JTAG, SWO as a UART
    case 0xFD: out[0] = 4; put32(out + 1, SWO_BUFFER); return 5;
    case 0xFE: out[0] = 1; out[1] = DAP_PACKET_COUNT; return 2;
    case 0xFF: out[0] = 2; out[1] = DAP_PACKET_SIZE; out[2] = 0; return 3;
    default: out[0] = 0; return 1;
    }
    size_t n = strlen(s) + 1;
    out[0] = n;
    memcpy(out + 1, s, n);
    return 1 + n;
}

static bool select_device(uint8_t index) {
    if (dap.port != PORT_JTAG) return dap.port == PORT_SWD;
    if (index >= chain.count) return false;
    if (index != chain.index) { chain.index = index; chain.ir = IR_UNKNOWN; }
    return true;
}

// DAP_Transfer. The value of a posted read is collected by the next posted read, or by a read of RDBUFF.
static uint32_t transfer(const uint8_t *req, uint8_t *res) {
    uint32_t count = req[2], done = 0, data = 0;
    const uint8_t *p = req + 3, *end = req + DAP_PACKET_SIZE;
    uint8_t *out = res + 3, *room = res + DAP_PACKET_SIZE;
    uint8_t ack = ACK_OK;
    bool pending = false, check_write = false;

    res[1] = res[2] = 0;
    if (!select_device(req[1])) return 3;
    for (; done < count && !aborted; done++) {
        // A count that the packet has no room for is the host's mistake: stop rather than read or write past the end
        if (p >= end) { ack = ACK_ERROR; break; }
        uint8_t r = *p++;
        bool wants_value = !(r & REQ_RnW) || (r & REQ_MATCH);
        if (wants_value && end - p < 4) { ack = ACK_ERROR; break; }
        if ((r & REQ_RnW) && !(r & REQ_MATCH) && room - out < 4 * (pending ? 2 : 1)) { ack = ACK_ERROR; break; }

        if (pending && !((r & REQ_RnW) && !(r & REQ_MATCH) && posted(r))) {
            ack = read_rdbuff(&data);                              // collect the pending read first
            if (ack != ACK_OK) break;
            out = put32(out, data);
            pending = false;
        }
        if (r & REQ_RnW) {
            check_write = false;
            if (r & REQ_MATCH) {
                uint32_t match = get32(p); p += 4;
                for (uint32_t n = dap.match_retry;; n--) {
                    if (posted(r)) {
                        ack = transfer_retry(r, NULL);
                        if (ack != ACK_OK) break;
                        ack = read_rdbuff(&data);
                    } else ack = transfer_retry(r, &data);
                    if (ack != ACK_OK || (data & dap.match_mask) == match || !n || aborted) break;
                    dap_busy();
                }
                if (ack == ACK_OK && (data & dap.match_mask) != match) ack |= ACK_MISMATCH;
                if (ack != ACK_OK) break;
            } else {
                ack = transfer_retry(r, &data);
                if (ack != ACK_OK) break;
                if (!posted(r) || pending) out = put32(out, data);
                pending = posted(r);
            }
        } else {
            data = get32(p); p += 4;
            if (r & REQ_MASK) { dap.match_mask = data; continue; }
            ack = transfer_retry(r, &data);
            if (ack != ACK_OK) break;
            check_write = true;
        }
    }
    if (ack == ACK_OK && (pending || check_write)) {
        // The last read's value, or a read that shows the last write went through
        ack = read_rdbuff(&data);
        if (pending && ack == ACK_OK) out = put32(out, data);
    }
    res[1] = done;
    res[2] = ack;
    return out - res;
}

static uint32_t transfer_block(const uint8_t *req, uint8_t *res) {
    uint32_t count = get16(req + 2), done = 0, data = 0;
    uint8_t r = req[4] & 0x0F, ack = ACK_OK;
    const uint8_t *p = req + 5;
    uint8_t *out = res + 4;

    res[1] = res[2] = res[3] = 0;
    if (!count || !select_device(req[1])) return 4;
    uint32_t most = (r & REQ_RnW) ? (DAP_PACKET_SIZE - 4) / 4 : (DAP_PACKET_SIZE - 5) / 4;
    if (count > most) { res[3] = ACK_ERROR; return 4; }
    if (r & REQ_RnW) {
        if (posted(r)) {
            ack = transfer_retry(r, NULL);                         // the first read only starts
            for (; ack == ACK_OK && done < count && !aborted; done++) {
                ack = done + 1 == count ? read_rdbuff(&data) : transfer_retry(r, &data);
                if (ack != ACK_OK) break;
                out = put32(out, data);
            }
        } else {
            for (; done < count && !aborted; done++) {
                ack = transfer_retry(r, &data);
                if (ack != ACK_OK) break;
                out = put32(out, data);
            }
        }
    } else {
        for (; done < count && !aborted; done++) {
            data = get32(p); p += 4;
            ack = transfer_retry(r, &data);
            if (ack != ACK_OK) break;
        }
        if (ack == ACK_OK) ack = read_rdbuff(NULL);
    }
    res[1] = done; res[2] = done >> 8; res[3] = ack;
    return out - res;
}

static uint32_t swd_sequence(const uint8_t *req, uint8_t *res) {
    uint32_t n = req[1];
    const uint8_t *p = req + 2, *end = req + DAP_PACKET_SIZE;
    uint8_t *out = res + 2, *room = res + DAP_PACKET_SIZE;
    res[1] = ERROR;
    if (dap.port != PORT_SWD) return 2;
    for (uint32_t s = 0; s < n; s++) {
        if (p >= end) { dio_out(); return 2; }
        uint8_t how = *p++;
        uint32_t bits = how & 0x3F ? how & 0x3F : 64, bytes = (bits + 7) / 8;
        if (how & 0x80) {
            if (room - out < (int)bytes) { dio_out(); return 2; }
            dio_in();
            memset(out, 0, bytes);
            for (uint32_t i = 0; i < bits; i++) out[i / 8] |= read_bit() << (i % 8);
            out += bytes;
        } else {
            if (end - p < (int)bytes) return 2;
            dio_out();
            write_bits(bits, p);
            p += bytes;
        }
    }
    dio_out();
    res[1] = OK;
    return out - res;
}

static uint32_t jtag_sequence(const uint8_t *req, uint8_t *res) {
    uint32_t n = req[1];
    const uint8_t *p = req + 2, *end = req + DAP_PACKET_SIZE;
    uint8_t *out = res + 2, *room = res + DAP_PACKET_SIZE;
    res[1] = ERROR;
    if (dap.port != PORT_JTAG) return 2;
    chain.ir = IR_UNKNOWN;
    for (uint32_t s = 0; s < n; s++) {
        if (p >= end) return 2;
        uint8_t how = *p++;
        uint32_t bits = how & 0x3F ? how & 0x3F : 64, bytes = (bits + 7) / 8;
        bool capture = how & 0x80;
        if (end - p < (int)bytes || (capture && room - out < (int)bytes)) return 2;
        if (capture) memset(out, 0, bytes);
        for (uint32_t i = 0; i < bits; i++) {
            clk_lo(); dio_set(how >> 6); tdi_set(p[i / 8] >> (i % 8)); delay();
            uint32_t b = tdo_get();
            clk_hi(); delay();
            if (capture) out[i / 8] |= b << (i % 8);
        }
        p += bytes;
        if (capture) out += bytes;
    }
    res[1] = OK;
    return out - res;
}

static uint32_t swo_status(uint8_t *out) {
    out[0] = (swo_running() ? 0x01 : 0) | (swo_overrun() ? 0x80 : 0);
    put32(out + 1, swo_count());
    return 5;
}

uint32_t dap_command(const uint8_t *req, uint8_t *res) {
    aborted = false;
    res[0] = req[0];
    res[1] = OK;
    switch (req[0]) {
    case ID_INFO: return 1 + info(req[1], res + 1);
    case ID_HOST_STATUS:
        if (req[1] == 0) dap_led(req[2]);
        return 2;
    case ID_CONNECT:
        if (req[1] > PORT_JTAG) { res[1] = 0; return 2; }
        if (dap.port) lines_release();
        dap.port = req[1] ? req[1] : PORT_SWD;
        if (dap.port == PORT_JTAG) swo_stop();                     // TDO and SWO are one pin
        chain.ir = IR_UNKNOWN;
        lines_connect(dap.port == PORT_JTAG);
        res[1] = dap.port;
        return 2;
    case ID_DISCONNECT:
        if (dap.port) lines_release();
        dap.port = PORT_NONE;
        swo_stop();
        lines_reset(true);
        dap_led(false);
        return 2;
    case ID_TRANSFER_CONFIGURE:
        dap.idle = req[1]; dap.wait_retry = get16(req + 2); dap.match_retry = get16(req + 4);
        return 2;
    case ID_TRANSFER: return transfer(req, res);
    case ID_TRANSFER_BLOCK: return transfer_block(req, res);
    case ID_TRANSFER_ABORT: return 0;                              // main.c takes it out of turn (dap_abort)
    case ID_WRITE_ABORT: {
        uint32_t v = get32(req + 2);
        if (!select_device(req[1])) res[1] = ERROR;
        else if (dap.port == PORT_JTAG) { jtag_ir(IR_ABORT); jtag_dr(3, 0, NULL, v); }
        else res[1] = swd_transfer(DP_ABORT, &v) == ACK_OK ? OK : ERROR;
        return 2;
    }
    case ID_DELAY: dap_wait_us(get16(req + 1)); return 2;
    case ID_RESET_TARGET: res[2] = 0; return 3;    // no chip-specific reset: the host uses nRESET or the core's own
    case ID_SWJ_PINS: {
        uint8_t value = req[1], select = req[2];
        uint32_t wait = get32(req + 3);
        if (dap.port) {
            if (select & 0x01) { if (value & 0x01) clk_hi(); else clk_lo(); }
            if (select & 0x02) dio_set(value >> 1);
            if ((select & 0x04) && dap.port == PORT_JTAG) tdi_set(value >> 2);
            if (select & 0x20) lines_trst(value & 0x20);
        }
        if (select & 0x80) lines_reset(value & 0x80);
        if (wait > 3000000) wait = 3000000;
        for (uint32_t start = dap_time_us(); wait && dap_time_us() - start < wait; dap_busy()) {
            if (!(select & 0x80) || ((value & 0x80) != 0) == lines_reset_get()) break;
        }
        res[1] = clk_get() | dio_get() << 1 | tdi_get() << 2 | tdo_get() << 3 | (lines_trst_get() ? 0x20 : 0) |
                 (lines_reset_get() ? 0x80 : 0);
        return 2;
    }
    case ID_SWJ_CLOCK: lines_set_clock(get32(req + 1)); return 2;
    case ID_SWJ_SEQUENCE: {
        uint32_t bits = req[1] ? req[1] : 256;
        if (!dap.port) { res[1] = ERROR; return 2; }
        chain.ir = IR_UNKNOWN;
        write_bits(bits, req + 2);
        return 2;
    }
    case ID_SWD_CONFIGURE:
        dap.turnaround = (req[1] & 3) + 1; dap.data_phase = (req[1] >> 2) & 1;
        return 2;
    case ID_SWD_SEQUENCE: return swd_sequence(req, res);
    case ID_JTAG_SEQUENCE: return jtag_sequence(req, res);
    case ID_JTAG_CONFIGURE: {
        uint32_t n = req[1];
        if (n < 1 || n > JTAG_DEVICES) { res[1] = ERROR; return 2; }
        for (uint32_t i = 0; i < n; i++) if (req[2 + i] < 2 || req[2 + i] > 32) { res[1] = ERROR; return 2; }
        chain.count = n; chain.index = 0; chain.ir = IR_UNKNOWN;
        memcpy(chain.length, req + 2, n);
        return 2;
    }
    case ID_JTAG_IDCODE:
        if (dap.port != PORT_JTAG || !select_device(req[1])) { res[1] = ERROR; return 2; }
        jtag_ir(IR_IDCODE);
        put32(res + 2, jtag_dr(0, 0, NULL, 0));
        return 6;
    case ID_SWO_TRANSPORT:                                         // 1: the host asks for it with SWO_Data
        if (req[1] > 1) res[1] = ERROR; else swo_transport = req[1];
        return 2;
    case ID_SWO_MODE:                                              // 1: UART
        if (req[1] > 1) res[1] = ERROR; else { swo_mode = req[1]; if (!swo_mode) swo_stop(); }
        return 2;
    case ID_SWO_BAUDRATE: {
        // The rate is tried at once so that the host learns what it gets; 0 tells that it cannot be had
        uint32_t want = get32(req + 1), got = 0;
        if (want && dap.port != PORT_JTAG) {
            bool was = swo_running();
            got = swo_start(want);
            if (got) swo_baud = want;
            if (!was) swo_stop();
        }
        put32(res + 1, got);
        return 5;
    }
    case ID_SWO_CONTROL:
        if (!req[1]) swo_stop();
        else if (!swo_mode || dap.port == PORT_JTAG || !swo_start(swo_baud)) res[1] = ERROR;
        return 2;
    case ID_SWO_STATUS: return 1 + swo_status(res + 1);
    case ID_SWO_DATA: {
        uint32_t want = get16(req + 1), n = 0;
        res[1] = (swo_running() ? 0x01 : 0) | (swo_overrun() ? 0x80 : 0);
        if (swo_transport == 1) n = swo_read(res + 4, want < DAP_PACKET_SIZE - 4 ? want : DAP_PACKET_SIZE - 4);
        res[2] = n; res[3] = n >> 8;
        return 4 + n;
    }
    case ID_VENDOR_PINS: lines_swap(req[1]); return 2;
    case ID_VENDOR_VREF: {
        uint32_t mv = lines_vref_mv();
        res[1] = mv; res[2] = mv >> 8;
        return 3;
    }
    case ID_VENDOR_BOOTSEL: dap_bootsel(); return 0;
    default: res[0] = ID_INVALID; return 1;
    }
}
