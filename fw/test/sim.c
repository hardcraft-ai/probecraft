// SPDX-License-Identifier: Apache-2.0
#include "sim.h"

#include <string.h>

#include "../src/lines.h"

sim_t sim;

// ---------------------------------------------------------------- the debug port, whichever way it is reached
#define IDCODE 0x2BA01477u
static uint32_t select_reg, ctrl, csw, tar, posted;

static uint32_t reg_read(bool ap, unsigned a) {
    if (!ap) switch (a) {
        case 0x0: return IDCODE;
        case 0x4: return ctrl | (ctrl & 0x50000000) << 1;       // the power-up requests are granted at once
        case 0xC: return posted;
        default: return 0;
    }
    if ((select_reg & 0xF0) == 0xF0) return a == 0xC ? 0x24770011 : 0;
    switch (a) {
        case 0x0: return csw;
        case 0x4: return tar;
        case 0xC: { uint32_t v = sim.ram[(tar >> 2) & 255]; if (csw & 0x10) tar += 4; return v; }
        default: return 0;
    }
}

static void reg_write(bool ap, unsigned a, uint32_t v) {
    if (!ap) { if (a == 0) sim.abort = v; if (a == 4) ctrl = v; if (a == 8) select_reg = v; return; }
    if (a == 0) csw = v;
    if (a == 4) tar = v;
    if (a == 0xC) { sim.ram[(tar >> 2) & 255] = v; if (csw & 0x10) tar += 4; }
}

static bool wait_now(void) {
    sim.accesses++;
    if (sim.wait_every && sim.accesses % sim.wait_every == 0) { sim.waits++; return true; }
    return false;
}

// ---------------------------------------------------------------- the wires
static int clk, dio_oe, dio, tdi, target_oe, target_dio;

static void check(void) { if (dio_oe && target_oe) sim.contention++; }
int sim_clk_get(void) { return clk; }
void sim_dio_oe(int on) { dio_oe = on; check(); }
void sim_dio(int v) { dio = v; }
int sim_dio_get(void) { return target_oe ? target_dio : dio_oe ? dio : 1; }
void sim_tdi(int v) { tdi = v; }

// ---------------------------------------------------------------- SWD, a step for each rising edge
static enum { S_RESET, S_IDLE, S_REQ, S_ACK, S_READ, S_WTURN, S_WRITE, S_TURN, S_DEAD } st;
static unsigned n, ones, req;
static uint32_t sh, ack;
static bool after_reset;

static void drive(int on, int v) { target_oe = on; target_dio = v; check(); }

static void swd_rise(void) {
    int in = dio_oe ? dio : 1;
    ones = in && !target_oe ? ones + 1 : 0;
    if (ones >= 50) { st = S_RESET; after_reset = true; return; }
    switch (st) {
    case S_DEAD: break;
    case S_TURN: st = S_IDLE; ones = 0; break;      // the clock in which the line changes hands
    case S_RESET: if (!in) st = S_IDLE; break;
    case S_IDLE: if (in) { st = S_REQ; n = 1; req = 1; } break;
    case S_REQ:
        req |= in << n;
        if (++n < 8) break;
        n = 0;
        if ((req & 0xC1) != 0x81 || (__builtin_popcount((req >> 1) & 0x1F) & 1)) { st = S_DEAD; break; }
        // After a line reset only the ID register may be read
        if (sim.absent || (after_reset && (req & 0x1E) != 0x04)) { st = S_DEAD; break; }
        after_reset = false;
        ack = wait_now() ? 2 : 1;
        st = S_ACK;
        break;
    case S_ACK:                                     // n counts the edges since the request
        if (n < 3) { drive(1, (ack >> n) & 1); n++; break; }
        n = 0;
        if (ack != 1) { drive(0, 0); st = S_TURN; break; }
        if (req & 4) {
            bool ap = req & 2; unsigned a = (req >> 1) & 0xC;
            uint32_t v = reg_read(ap, a);
            if (ap) { sh = posted; posted = v; } else sh = v;
            st = S_READ;
            drive(1, sh & 1); n = 1;
        } else { drive(0, 0); st = S_WTURN; }
        break;
    case S_READ:
        if (n < 32) { drive(1, (sh >> n) & 1); n++; }
        else if (n == 32) { drive(1, (__builtin_popcount(sh) & 1) ^ sim.bad_parity); sim.bad_parity = false; n++; }
        else { drive(0, 0); st = S_TURN; }
        break;
    case S_WTURN: st = S_WRITE; n = 0; sh = 0; break;
    case S_WRITE:
        if (n < 32) { sh |= (uint32_t)in << n; n++; break; }
        if ((__builtin_popcount(sh) & 1) == in) reg_write(req & 2, (req >> 1) & 0xC, sh);
        st = S_IDLE;
        break;
    }
}

// ---------------------------------------------------------------- JTAG: three devices, device 0 nearest TDO
typedef enum { TLR, RTI, SDR, CDR, SHDR, E1D, PDR, E2D, UDR, SIR, CIR, SHIR, E1I, PIR, E2I, UIR } tap_t;
static const uint8_t next[16][2] = {
    { RTI, TLR }, { RTI, SDR }, { CDR, SIR }, { SHDR, E1D }, { SHDR, E1D }, { PDR, UDR }, { PDR, E2D }, { SHDR, UDR },
    { RTI, SDR }, { CIR, TLR }, { SHIR, E1I }, { SHIR, E1I }, { PIR, UIR }, { PIR, E2I }, { SHIR, UIR }, { RTI, SDR },
};
static const int irlen[3] = { 5, 4, 3 };
static struct { uint64_t sr; int len; uint32_t ir; } dev[3];
static tap_t tap;
static int tdo = 1;
static bool scan_wait;
static uint32_t result;

static void jtag_rise(void) {
    int tms = dio_oe ? dio : 1, in = tdi;
    switch (tap) {                                  // what the state does on the edge that leaves it
    case CIR: for (int i = 0; i < 3; i++) { dev[i].sr = 1; dev[i].len = irlen[i]; } break;
    case CDR:
        for (int i = 0; i < 3; i++) { dev[i].sr = 0; dev[i].len = 1; }
        if (dev[1].ir == 0xE) { dev[1].sr = 0x4BA00477; dev[1].len = 32; }
        if (dev[1].ir == 0xA || dev[1].ir == 0xB) {
            scan_wait = wait_now();
            dev[1].sr = (uint64_t)result << 3 | (scan_wait ? 1 : 2); dev[1].len = 35;
        }
        if (dev[1].ir == 0x8) { dev[1].sr = 0; dev[1].len = 35; }
        break;
    case SHIR: case SHDR:
        for (int i = 2; i >= 0; i--) {              // TDI goes into device 2, TDO comes out of device 0
            int o = dev[i].sr & 1;
            dev[i].sr = dev[i].sr >> 1 | (uint64_t)in << (dev[i].len - 1);
            in = o;
        }
        break;
    default: break;
    }
    tap = next[tap][tms];
    if (tap == TLR) for (int i = 0; i < 3; i++) dev[i].ir = i == 1 ? 0xE : 0xFF;
    if (tap == UIR) for (int i = 0; i < 3; i++) dev[i].ir = dev[i].sr;
    if (tap == UDR) {
        uint32_t v = dev[1].sr >> 3; unsigned a = (dev[1].sr << 1) & 0xC; bool rd = dev[1].sr & 1;
        if (dev[1].ir == 0x8) sim.abort = v;
        else if ((dev[1].ir == 0xA || dev[1].ir == 0xB) && !scan_wait) {
            bool ap = dev[1].ir == 0xB;
            if (rd) { if (ap || a != 0xC) result = reg_read(ap, a); }
            else reg_write(ap, a, v);
        }
    }
}

void sim_clk(int v) {
    if (v == clk) return;
    clk = v;
    if (sim.jtag) { if (v) jtag_rise(); else tdo = tap == SHIR || tap == SHDR ? dev[0].sr & 1 : 1; }
    else if (v) swd_rise();
}
int sim_tdo(void) { return tdo; }

void sim_reset(bool jtag) {
    memset(&sim, 0, sizeof sim);
    sim.jtag = jtag;
    select_reg = ctrl = csw = tar = posted = result = 0;
    st = S_DEAD; ones = 0; target_oe = 0; tap = SHDR; after_reset = false;
    for (int i = 0; i < 3; i++) { dev[i].sr = 0; dev[i].len = 1; dev[i].ir = 0; }
}

// ---------------------------------------------------------------- the slow side of the lines
static bool nrst = true;
void lines_connect(bool jtag) { (void)jtag; clk = 1; dio = 1; tdi = 1; sim_dio_oe(1); }
void lines_release(void) { sim_dio_oe(0); }
void lines_swap(bool s) { (void)s; }
void lines_set_clock(uint32_t hz) { (void)hz; }
void lines_reset(bool high) { nrst = high; }
bool lines_reset_get(void) { return nrst; }
void lines_trst(bool high) { (void)high; }
bool lines_trst_get(void) { return true; }
uint32_t lines_vref_mv(void) { return 3300; }
