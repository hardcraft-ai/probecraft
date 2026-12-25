// SPDX-License-Identifier: Apache-2.0
// The CMSIS-DAP commands against the simulated target, on the computer: sh test/run.sh
#include <stdio.h>
#include <string.h>

#include "../src/dap.h"
#include "sim.h"

const char *dap_serial(void) { return "TEST"; }
static unsigned busy;
static int abort_at;
void dap_busy(void) { busy++; if (abort_at && busy >= (unsigned)abort_at) dap_abort(); }
void dap_wait_us(uint32_t us) { (void)us; }
uint32_t dap_time_us(void) { static uint32_t t; return t += 10; }
void dap_led(bool on) { (void)on; }
void dap_bootsel(void) { }
uint32_t swo_start(uint32_t b) { return b; }
void swo_stop(void) { }
bool swo_running(void) { return false; }
bool swo_overrun(void) { return false; }
uint32_t swo_count(void) { return 0; }
uint32_t swo_read(uint8_t *o, uint32_t m) { (void)o; (void)m; return 0; }

static int bad, checks;
#define EQ(a, b) do { long long x_ = (a), y_ = (b); checks++; if (x_ != y_) { bad++; printf("%s:%d %s = %llx, not %llx\n", __func__, __LINE__, #a, x_, y_); } } while (0)

static uint8_t rq[64], rs[64 + 16];
static uint32_t len;
static void run(const void *b, size_t n) {
    memset(rq, 0, sizeof rq); memcpy(rq, b, n);
    memset(rs, 0xA5, sizeof rs);
    len = dap_command(rq, rs);
    EQ(len <= 64, 1);
    for (int i = 64; i < 80; i++) EQ(rs[i], 0xA5);          // nothing written past the packet
}
#define CMD(...) do { const uint8_t c_[] = { __VA_ARGS__ }; run(c_, sizeof c_); } while (0)
static uint32_t u32(int at) { return rs[at] | rs[at + 1] << 8 | rs[at + 2] << 16 | (uint32_t)rs[at + 3] << 24; }
#define W32(v) (uint8_t)(v), (uint8_t)((v) >> 8), (uint8_t)((v) >> 16), (uint8_t)((uint32_t)(v) >> 24)

enum { DP_R = 0x02, DP_W = 0, AP_R = 0x03, AP_W = 0x01 };

static uint8_t index_;
static void open_port(bool jtag) {
    sim_reset(jtag);
    CMD(0x02, jtag ? 2 : 1); EQ(rs[1], jtag ? 2 : 1);
    CMD(0x04, 2, 64, 0, 0, 0); EQ(rs[1], 0);
    CMD(0x13, 0);
    CMD(0x12, 56, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF);
    index_ = 0;
    if (jtag) {
        CMD(0x12, 8, 0x00);                                 // Run-Test/Idle
        CMD(0x15, 3, 5, 4, 3); EQ(rs[1], 0);
        index_ = 1;
        CMD(0x16, 1); EQ(rs[1], 0); EQ(u32(2), 0x4BA00477);
    } else {
        CMD(0x12, 8, 0x00);
        CMD(0x05, 0, 1, DP_R); EQ(rs[1], 1); EQ(rs[2], 1); EQ(u32(3), 0x2BA01477);
    }
}

static void memory(bool jtag) {
    open_port(jtag);
    // Power up, and wait for it by a value match
    CMD(0x05, index_, 3, DP_W | 0x4, W32(0x50000000), DP_W | 0x20, W32(0xA0000000), DP_R | 0x4 | 0x10, W32(0xA0000000));
    EQ(rs[1], 3); EQ(rs[2], 1); EQ(len, 3);
    CMD(0x05, index_, 3, AP_W | 0x0, W32(0x23000012), AP_W | 0x4, W32(0x20000000), AP_R | 0x4);
    EQ(rs[1], 3); EQ(rs[2], 1); EQ(u32(3), 0x20000000); EQ(len, 7);
    uint8_t w[64] = { 0x06, index_, 14, 0, AP_W | 0xC };
    for (int i = 0; i < 14; i++) for (int k = 0; k < 4; k++) w[5 + 4 * i + k] = (0x12345678u * (i + 1)) >> (8 * k);
    run(w, sizeof w); EQ(rs[1], 14); EQ(rs[3], 1);
    for (int i = 0; i < 14; i++) EQ(sim.ram[i], 0x12345678u * (i + 1));
    CMD(0x05, index_, 1, AP_W | 0x4, W32(0x20000000)); EQ(rs[2], 1);
    CMD(0x06, index_, 14, 0, AP_R | 0xC); EQ(rs[1], 14); EQ(rs[3], 1); EQ(len, 60);
    for (int i = 0; i < 14; i++) EQ(u32(4 + 4 * i), 0x12345678u * (i + 1));
    // Posted reads, DP reads and writes mixed: every value in its own place
    CMD(0x05, index_, 8, AP_W | 0x4, W32(0x20000000), AP_R | 0xC, AP_R | 0xC, DP_R | 0x0, AP_R | 0x4, AP_W | 0x4, W32(0x20000010),
        DP_R | 0x4, AP_R | 0xC);
    EQ(rs[1], 8); EQ(rs[2], 1); EQ(len, 3 + 6 * 4);
    EQ(u32(3), 0x12345678u); EQ(u32(7), 0x12345678u * 2); EQ(u32(11), 0x2BA01477);
    EQ(u32(15), 0x20000008); EQ(u32(19), 0xF0000000); EQ(u32(23), 0x12345678u * 5);
    CMD(0x08, index_, W32(0x1E)); EQ(rs[1], 0); EQ(sim.abort, 0x1E);
    // A match that never comes ends
    CMD(0x04, 0, 64, 0, 5, 0);
    CMD(0x05, index_, 2, DP_W | 0x20, W32(0xFFFFFFFF), AP_R | 0x4 | 0x10, W32(1)); EQ(rs[1], 1); EQ(rs[2], 0x11);
    EQ(sim.contention, 0);
}

static void waits(bool jtag) {
    open_port(jtag);
    CMD(0x05, index_, 2, AP_W | 0x0, W32(0x23000012), AP_W | 0x4, W32(0x20000000));
    sim.wait_every = 3;
    uint8_t w[64] = { 0x06, index_, 14, 0, AP_W | 0xC };
    for (int i = 0; i < 14; i++) w[5 + 4 * i] = i + 1;
    run(w, sizeof w); EQ(rs[1], 14); EQ(rs[3], 1);
    CMD(0x05, index_, 1, AP_W | 0x4, W32(0x20000000));
    CMD(0x06, index_, 14, 0, AP_R | 0xC); EQ(rs[1], 14); EQ(rs[3], 1);
    for (int i = 0; i < 14; i++) EQ(u32(4 + 4 * i), i + 1);
    EQ(sim.waits > 5, 1);
    sim.wait_every = 1;                                     // WAIT for ever: it gives up after its retries
    unsigned before = sim.accesses;
    CMD(0x05, index_, 1, DP_R | 0x4); EQ(rs[1], 0); EQ(rs[2], 2); EQ(sim.accesses - before, 65);
    CMD(0x04, 0, 0xFF, 0xFF, 0, 0);
    busy = 0; abort_at = 10;                                // or when the host says so
    CMD(0x05, index_, 1, DP_R | 0x4); EQ(rs[1], 0); EQ(rs[2], 2); EQ(busy, 10);
    abort_at = 0;
    EQ(sim.contention, 0);
}

static void faults(void) {
    open_port(false);
    sim.bad_parity = true;
    CMD(0x05, 0, 1, DP_R); EQ(rs[1], 0); EQ(rs[2] & 8, 8);
    CMD(0x05, 0, 1, DP_R); EQ(rs[1], 1); EQ(rs[2], 1);
    sim.absent = true;
    CMD(0x05, 0, 1, DP_R); EQ(rs[1], 0); EQ(rs[2] & 8, 8);
    EQ(sim.contention, 0);
    // Counts that no packet has room for
    CMD(0x02, 1); sim.absent = false;
    CMD(0x12, 56, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF); CMD(0x12, 8, 0);
    CMD(0x05, 0, 1, DP_R);
    uint8_t r[64]; memset(r, DP_R, sizeof r); r[0] = 0x05; r[1] = 0; r[2] = 255;
    run(r, sizeof r); EQ(rs[1], 15); EQ(rs[2] & 8, 8);
    CMD(0x06, 0, 0xFF, 0xFF, AP_R); EQ(rs[1], 0); EQ(rs[3] & 8, 8);
    CMD(0x1D, 255, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80); EQ(rs[1], 0xFF);
    CMD(0x15, 9, 4); EQ(rs[1], 0xFF);
    CMD(0x14, 1, 0x88, 0); EQ(rs[1], 0xFF);                 // JTAG sequence on an SWD port
    CMD(0x55); EQ(len, 1); EQ(rs[0], 0xFF);
    CMD(0x03); CMD(0x05, 0, 1, DP_R); EQ(rs[1], 0); EQ(rs[2], 0);   // not connected
    CMD(0x12, 8, 0); EQ(rs[1], 0xFF);
}

static void sequences(void) {
    open_port(false);
    // The ID register read by SWD_Sequence: request, turnaround and ACK with data, turnaround
    CMD(0x1D, 4, 8, 0xA5, 0x80 | 1, 0x80 | 36, 1, 0); EQ(rs[1], 0);
    uint64_t v = 0; for (int i = 0; i < 5; i++) v |= (uint64_t)rs[3 + i] << (8 * i);
    EQ(v & 7, 1); EQ((uint32_t)(v >> 3), 0x2BA01477);
    open_port(true);
    // The three ID or bypass registers after a TAP reset, by JTAG_Sequence as OpenOCD does it
    CMD(0x14, 4, 0x40 | 6, 0, 1, 0, 0x40 | 1, 0, 2, 0); EQ(rs[1], 0);   // reset, idle, Select-DR, Capture, Shift
    CMD(0x14, 1, 0x80 | 34, 0, 0, 0, 0, 0); EQ(rs[1], 0);
    v = 0; for (int i = 0; i < 5; i++) v |= (uint64_t)rs[2 + i] << (8 * i);
    EQ((uint32_t)(v >> 1), 0x4BA00477);
}

static void information(void) {
    CMD(0x00, 0xF0); EQ(rs[1], 1); EQ(rs[2], 7);
    CMD(0x00, 0xFE); EQ(rs[1], 1); EQ(rs[2], 4);
    CMD(0x00, 0xFF); EQ(rs[1], 2); EQ(rs[2] | rs[3] << 8, 64);
    CMD(0x00, 0x04); EQ(rs[1], 6); EQ(strcmp((char *)rs + 2, "2.1.0"), 0);
    CMD(0x00, 0x03); EQ(strcmp((char *)rs + 2, "TEST"), 0);
    CMD(0x02, 7); EQ(rs[1], 0);
    CMD(0x82); EQ(rs[1] | rs[2] << 8, 3300);
}

int main(void) {
    information();
    memory(false); waits(false); faults();
    memory(true); waits(true);
    sequences();
    printf("%d checks, %d wrong\n", checks, bad);
    return bad != 0;
}
