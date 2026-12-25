// SPDX-License-Identifier: Apache-2.0
// The debug lines, one level at a time. dap.c knows only these. PROBE_HOST_TEST puts a simulated target here instead
// (test/sim.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

void lines_init(void);                      // everything released
void lines_connect(bool jtag);              // the probe drives SWCLK and SWDIO (and TDI)
void lines_release(void);
void lines_swap(bool swapped);              // SWCLK and SWDIO the other way round (wired by hand; else nothing)
void lines_set_clock(uint32_t hz);
void lines_reset(bool high);                // nRESET: low, or released
bool lines_reset_get(void);
void lines_trst(bool high);
bool lines_trst_get(void);
uint32_t lines_vref_mv(void);
// The output shifters are shared with the UART: they are on while either the debugger or the UART wants them
enum { OUT_DEBUG = 1, OUT_UART = 2 };
void lines_outputs(unsigned who, bool on);

#if PROBE_HOST_TEST

void sim_clk(int level);
void sim_dio_oe(int on);
void sim_dio(int level);
int sim_dio_get(void);
void sim_tdi(int level);
int sim_tdo(void);
int sim_clk_get(void);
static inline void delay(void) { }
static inline void clk_lo(void) { sim_clk(0); }
static inline void clk_hi(void) { sim_clk(1); }
static inline uint32_t clk_get(void) { return sim_clk_get(); }
static inline void dio_out(void) { sim_dio_oe(1); }
static inline void dio_in(void) { sim_dio_oe(0); }
static inline void dio_set(uint32_t b) { sim_dio(b & 1); }
static inline uint32_t dio_get(void) { return sim_dio_get(); }
static inline void tdi_set(uint32_t b) { sim_tdi(b & 1); }
static inline uint32_t tdi_get(void) { return 0; }
static inline uint32_t tdo_get(void) { return sim_tdo(); }

#else

#include "board.h"
#include "hardware/structs/sio.h"
#include "pico/platform.h"

extern uint32_t lines_half;                 // cycles of half a clock period, less what the code itself takes
#if WIRING_PROBECRAFT
#define SWCLK PIN_SWCLK
#define SWDIO PIN_SWDIO
#else
extern uint32_t lines_swclk, lines_swdio;
#define SWCLK lines_swclk
#define SWDIO lines_swdio
#endif

static inline void delay(void) { if (lines_half) busy_wait_at_least_cycles(lines_half); }
static inline void clk_lo(void) { sio_hw->gpio_clr = 1u << SWCLK; }
static inline void clk_hi(void) { sio_hw->gpio_set = 1u << SWCLK; }
static inline uint32_t clk_get(void) { return (sio_hw->gpio_in >> SWCLK) & 1; }
// Whoever drives lets go before the other starts: the shifter needs some 20 ns to release the Pico's side
static inline void dio_out(void) {
#if WIRING_PROBECRAFT
    sio_hw->gpio_set = 1u << PIN_SWDIO_DIR;
    busy_wait_at_least_cycles(4);
#endif
    sio_hw->gpio_oe_set = 1u << SWDIO;
}
static inline void dio_in(void) {
    sio_hw->gpio_oe_clr = 1u << SWDIO;
#if WIRING_PROBECRAFT
    sio_hw->gpio_clr = 1u << PIN_SWDIO_DIR;
#endif
}
static inline void dio_set(uint32_t b) { if (b & 1) sio_hw->gpio_set = 1u << SWDIO; else sio_hw->gpio_clr = 1u << SWDIO; }
static inline uint32_t dio_get(void) { return (sio_hw->gpio_in >> SWDIO) & 1; }
static inline void tdi_set(uint32_t b) { if (b & 1) sio_hw->gpio_set = 1u << PIN_TDI; else sio_hw->gpio_clr = 1u << PIN_TDI; }
static inline uint32_t tdi_get(void) { return (sio_hw->gpio_in >> PIN_TDI) & 1; }
static inline uint32_t tdo_get(void) { return (sio_hw->gpio_in >> PIN_TDO) & 1; }

#endif
