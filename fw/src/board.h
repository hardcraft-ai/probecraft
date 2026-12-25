// SPDX-License-Identifier: Apache-2.0
// The Pico's pins, for the two wirings the firmware is built for (PROBE_WIRING in CMake):
//   probecraft   the ProbeCraft board, revision A: level shifters, a supply for the target, a meter
//   pico         a bare Pico 2 or Pico 2 W with wires, as craftcore's probe-pico has them. No supply, no shifters.
#pragma once

#if WIRING_PROBECRAFT

#define PIN_SWCLK       4       // TCK
#define PIN_SWDIO       5       // TMS
#define PIN_SWDIO_DIR   6       // high: the shifter drives the target; low: it drives the Pico
#define PIN_TDI         7
#define PIN_TDO         9       // SWO as well (UART1 RX)
#define PIN_OUT_EN      8       // direction of the output shifters: low, they drive the Pico's pins (see lines.c)
#define PIN_NRST_DRV    10      // high pulls the target's nRESET low through a transistor
#define PIN_NRST_IN     11
#define PIN_NTRST       12
#define PIN_RTCK        13
#define PIN_UART_TX     0
#define PIN_UART_RX     1
#define PIN_UART_CTS    2
#define PIN_UART_RTS    3
#define PIN_VTGT_EN     14
#define PIN_SDA         16
#define PIN_SCL         17
#define PIN_EXP_INT     20
#define PIN_ISENSE      26
#define PIN_VTGT        27      // 1:2
#define PIN_VREF        28      // 1:2
#define VREF_DIV        2
#define HAS_SUPPLY      1

#else

#define PIN_SWCLK_A     2       // these two may be swapped by a vendor command
#define PIN_SWDIO_A     3
#define PIN_NRST        1       // open drain
#define PIN_TDI         7
#define PIN_TDO         9
#define PIN_UART_TX     12
#define PIN_UART_RX     13
#define PIN_VREF        26      // through 20 kOhm to the target's supply and 10 kOhm to ground
#define VREF_DIV        3
#define HAS_SUPPLY      0

#endif
