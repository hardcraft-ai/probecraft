// SPDX-License-Identifier: Apache-2.0
// The slow side of the debug lines: who drives what, the reset, the clock rate and the target's level.
//
// On the ProbeCraft board a shifter whose direction pin is low drives the Pico's side. So a pin of the Pico becomes an
// output only after its shifter has turned to the target, and stops being one before the shifter turns back.
#include "lines.h"

#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "pico/stdlib.h"
#include "supply.h"

uint32_t lines_half = 67;
static bool connected, jtag_mode;

#if !WIRING_PROBECRAFT
uint32_t lines_swclk = PIN_SWCLK_A, lines_swdio = PIN_SWDIO_A;
#endif

static void input(uint32_t pin) { gpio_init(pin); gpio_disable_pulls(pin); gpio_pull_up(pin); }
static void fast(uint32_t pin) { gpio_set_slew_rate(pin, GPIO_SLEW_RATE_FAST); }

#if WIRING_PROBECRAFT
static void output_low(uint32_t pin) { gpio_init(pin); gpio_put(pin, 0); gpio_set_dir(pin, GPIO_OUT); }

void lines_outputs(unsigned who, bool on) {
    static unsigned users;
    // The levels at rest: the clock low, the rest high. All of them are driven while the shifters are on, so that no
    // shifter's input floats.
    static const uint32_t pins = 1u << PIN_SWCLK | 1u << PIN_TDI | 1u << PIN_NTRST | 1u << PIN_UART_TX | 1u << PIN_UART_RTS;
    unsigned next = on ? users | who : users & ~who;
    if (next && !users) {
        gpio_put_masked(pins, pins & ~(1u << PIN_SWCLK));
        gpio_put(PIN_OUT_EN, 1);
        busy_wait_us(1);
        gpio_set_dir_masked(pins, pins);
    } else if (!next && users) {
        gpio_set_dir_masked(pins, 0);
        gpio_put(PIN_OUT_EN, 0);
    }
    users = next;
}

void lines_init(void) {
    output_low(PIN_OUT_EN); output_low(PIN_SWDIO_DIR); output_low(PIN_NRST_DRV);
    static const uint8_t in[] = { PIN_SWCLK, PIN_SWDIO, PIN_TDI, PIN_TDO, PIN_NTRST, PIN_NRST_IN, PIN_RTCK };
    for (unsigned i = 0; i < sizeof in; i++) input(in[i]);
    fast(PIN_SWCLK); fast(PIN_SWDIO); fast(PIN_TDI);
    adc_gpio_init(PIN_VREF);
}

void lines_reset(bool high) { gpio_put(PIN_NRST_DRV, !high); }
bool lines_reset_get(void) { return gpio_get(PIN_NRST_IN); }
void lines_trst(bool high) { gpio_put(PIN_NTRST, high); }
bool lines_trst_get(void) { return gpio_get(PIN_NTRST); }
void lines_swap(bool swapped) { (void)swapped; }

#else

void lines_outputs(unsigned who, bool on) { (void)who; (void)on; }

void lines_init(void) {
    input(PIN_SWCLK_A); input(PIN_SWDIO_A); input(PIN_TDI); input(PIN_TDO); input(PIN_NRST);
    gpio_put(PIN_NRST, 0);
    fast(PIN_SWCLK_A); fast(PIN_SWDIO_A); fast(PIN_TDI);
    adc_gpio_init(PIN_VREF);
}

void lines_reset(bool high) { gpio_set_dir(PIN_NRST, high ? GPIO_IN : GPIO_OUT); }
bool lines_reset_get(void) { return gpio_get(PIN_NRST); }
void lines_trst(bool high) { (void)high; }
bool lines_trst_get(void) { return true; }

void lines_swap(bool swapped) {
    bool on = connected;
    if (on) lines_release();
    lines_swclk = swapped ? PIN_SWDIO_A : PIN_SWCLK_A;
    lines_swdio = swapped ? PIN_SWCLK_A : PIN_SWDIO_A;
    if (on) lines_connect(jtag_mode);
}
#endif

void lines_connect(bool jtag) {
    lines_outputs(OUT_DEBUG, true);
    gpio_put(SWCLK, 1); gpio_put(SWDIO, 1);
    gpio_set_dir(SWCLK, GPIO_OUT);
    dio_out();
    if (jtag) { gpio_put(PIN_TDI, 1); gpio_set_dir(PIN_TDI, GPIO_OUT); }
    connected = true; jtag_mode = jtag;
}

void lines_release(void) {
    dio_in();
#if WIRING_PROBECRAFT
    // The shifters may stay on for the UART: back to the levels at rest
    gpio_put(PIN_SWCLK, 0); gpio_put(PIN_TDI, 1); gpio_put(PIN_NTRST, 1);
#else
    gpio_set_dir(SWCLK, GPIO_IN); gpio_set_dir(PIN_TDI, GPIO_IN);
#endif
    lines_outputs(OUT_DEBUG, false);
    connected = false;
}

void lines_set_clock(uint32_t hz) {
    if (!hz) hz = 1000000;
    // Each half period also costs some cycles for the pin writes and the loop
    uint32_t half = clock_get_hz(clk_sys) / 2 / hz;
    lines_half = half > 10 ? half - 10 : 0;
}

uint32_t lines_vref_mv(void) {
    static uint32_t last;
    if (supply_recording()) return last;        // the converter is busy with the current
    adc_select_input(PIN_VREF - 26);
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++) sum += adc_read();
    return last = sum * 3300 * VREF_DIV / (16 * 4095);
}
