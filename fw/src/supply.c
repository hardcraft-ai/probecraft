// SPDX-License-Identifier: Apache-2.0
// Everything here follows from the schematic of revision A; nothing of it has been tried on a board.
//
// The target gets power only when the host asks for it and says which voltage it expects: a hand switch on the board
// chooses 3.3 or 5 V, and firmware can only read which.
#include "supply.h"

#include "board.h"

#if HAS_SUPPLY

#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/i2c.h"
#include "pico/stdlib.h"

#define EXPANDER    0x20
#define CONVERTER   0x48
// The expander's pins
#define P_LED_A     0x01
#define P_LED_B     0x02
#define P_BTN_N     0x04
#define P_DISCHARGE 0x08
#define P_FAULT_N   0x10
#define P_BOOT0_DIR 0x20
#define P_BOOT0     0x40
#define P_OPEN      0x80            // joined to nothing: an output, so that it does not float

#define DISCHARGE_MS  200           // 100 uF from 5 V takes about 35 ms through 150 ohms
#define FAULT_MS      100           // a limiter that is still limiting after this has more than a capacitor to charge
#define PRESENT_MV    400           // with our switch off: somebody else feeds the target

static supply_state_t st = { .boot0 = -1 };
static uint8_t out, dir = 0xFF, in = 0xFF;      // the expander's registers as last written and read
static absolute_time_t discharge_end, fault_since, cycle_at, next_poll;
static uint32_t cycle_mv;
static int32_t zero_ua;

static uint16_t samples[RECORD_RATE / 1000 * RECORD_MAX_MS];
static int record_dma = -1;
static uint32_t record_n, record_mv;
static enum { REC_NONE, REC_WAIT, REC_RUN, REC_DONE } record;
static absolute_time_t record_on_at;
static uint32_t fast_zero;                      // counts at zero current

static bool reg_write(uint8_t a, uint8_t reg, uint8_t v) {
    uint8_t b[2] = { reg, v };
    return i2c_write_timeout_us(i2c0, a, b, 2, false, 1000) == 2;
}

static bool reg_read(uint8_t a, uint8_t reg, uint8_t *v, size_t n) {
    return i2c_write_timeout_us(i2c0, a, &reg, 1, true, 1000) == 1 && i2c_read_timeout_us(i2c0, a, v, n, false, 1000) == (int)n;
}

static bool exp_out(uint8_t v) { if (!st.expander) return false; if (v != out && !reg_write(EXPANDER, 1, v)) return false; out = v; return true; }
static bool exp_dir(uint8_t v) { if (!st.expander) return false; if (v != dir && !reg_write(EXPANDER, 3, v)) return false; dir = v; return true; }

static uint32_t adc_avg(uint32_t pin, uint32_t n) {
    adc_select_input(pin - 26);
    uint32_t sum = 0;
    for (uint32_t i = 0; i < n; i++) sum += adc_read();
    return (sum + n / 2) / n;
}

// One conversion of the 16-bit converter, in 62.5 uV steps. mux 0: input 0 against input 1; 7: input 3 to ground
static bool convert(uint8_t mux, int32_t *steps) {
    uint8_t b[3] = { 1, 0x80 | mux << 4 | 2 << 1 | 1, 0xE3 };       // start, +-2.048 V, once, 860 a second
    if (!st.converter || i2c_write_timeout_us(i2c0, CONVERTER, b, 3, false, 1000) != 3) return false;
    sleep_us(1400);                                                 // 1 / 860 s and the converter's 10 %
    uint8_t v[2];
    if (!reg_read(CONVERTER, 0, v, 2)) return false;
    *steps = (int16_t)(v[0] << 8 | v[1]);
    return true;
}

static bool current_raw(int32_t *ua) {
    int32_t s;
    if (!convert(0, &s)) return false;
    *ua = s * 25 / 2;                           // 62.5 uV over 5 V/A
    return true;
}

bool supply_current_ua(int32_t *ua) {
    if (!current_raw(ua)) return false;
    *ua -= zero_ua;
    return true;
}

bool supply_vsel_mv(uint32_t *mv) {
    int32_t s;
    // 5 V halved is above the +-2.048 V range: a wider one, 187.5 uV a step
    uint8_t b[3] = { 1, 0x80 | 7 << 4 | 0 << 1 | 1, 0xE3 }, v[2];
    if (!st.converter || i2c_write_timeout_us(i2c0, CONVERTER, b, 3, false, 1000) != 3) return false;
    sleep_us(1400);
    if (!reg_read(CONVERTER, 0, v, 2)) return false;
    s = (int16_t)(v[0] << 8 | v[1]);
    *mv = s < 0 ? 0 : s * 3 / 8;                // times 0.1875 mV, times 2
    return true;
}

static uint32_t last_vtgt;
uint32_t supply_vtgt_mv(void) {
    if (!supply_recording()) last_vtgt = adc_avg(PIN_VTGT, 16) * 2 * 3300 / 4095;
    return last_vtgt;
}

supply_state_t supply_state(void) { return st; }

void supply_init(void) {
    gpio_init(PIN_VTGT_EN); gpio_put(PIN_VTGT_EN, 0); gpio_set_dir(PIN_VTGT_EN, GPIO_OUT);
    adc_gpio_init(PIN_ISENSE); adc_gpio_init(PIN_VTGT);
    i2c_init(i2c0, 400000);
    gpio_set_function(PIN_SDA, GPIO_FUNC_I2C); gpio_set_function(PIN_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_SDA); gpio_pull_up(PIN_SCL);
    gpio_init(PIN_EXP_INT); gpio_pull_up(PIN_EXP_INT);
    uint8_t v[2];
    // The expander keeps its registers when only the Pico restarts: back to the start, levels before directions
    st.expander = reg_write(EXPANDER, 1, 0) && reg_write(EXPANDER, 3, 0xFF);
    st.converter = reg_read(CONVERTER, 1, v, 2);
    out = 0; dir = 0xFF;
    exp_dir((uint8_t)~(P_LED_A | P_LED_B | P_DISCHARGE | P_BOOT0_DIR | P_OPEN));
    if (st.expander) reg_read(EXPANDER, 0, &in, 1);
    record_dma = dma_claim_unused_channel(true);
}

static void turn_on(void) {
    exp_out(out & ~P_DISCHARGE);
    st.discharging = false;
    st.fault = false;
    fault_since = nil_time;
    gpio_put(PIN_VTGT_EN, 1);
    st.on = true;
}

static const char *may_turn_on(uint32_t want) {
    uint32_t mv;
    if (!st.expander || !st.converter) return "the board's expander or converter does not answer";
    if (want != 3300 && want != 5000) return "say the voltage the target takes: 3.3 or 5";
    if (!supply_vsel_mv(&mv)) return "the switch's voltage cannot be read";
    if (mv < want * 9 / 10 || mv > want * 11 / 10) return "the board's voltage switch is not at that voltage";
    if (!st.on) {
        if (supply_vtgt_mv() > PRESENT_MV) return "there is a voltage on the target already";
        int32_t z;
        if (current_raw(&z)) zero_ua = z;
        fast_zero = adc_avg(PIN_ISENSE, 256);
    }
    return NULL;
}

const char *supply_on(uint32_t want) {
    if (record == REC_WAIT || record == REC_RUN) return "a record is running";
    cycle_mv = 0;
    const char *why = may_turn_on(want);
    if (!why && !st.on) turn_on();
    return why;
}

void supply_off(bool discharge) {
    gpio_put(PIN_VTGT_EN, 0);
    st.on = false;
    cycle_mv = 0;
    if (record == REC_WAIT) record_mv = 0;
    if (discharge && exp_out(out | P_DISCHARGE)) {
        st.discharging = true;
        discharge_end = make_timeout_time_ms(DISCHARGE_MS);
    }
}

const char *supply_cycle(uint32_t want, uint32_t off_ms) {
    if (record == REC_WAIT || record == REC_RUN) return "a record is running";
    const char *why = may_turn_on(want);
    if (why) return why;
    supply_off(true);
    cycle_mv = want;
    cycle_at = make_timeout_time_ms(off_ms < DISCHARGE_MS + 10 ? DISCHARGE_MS + 10 : off_ms);
    return NULL;
}

bool supply_cycling(void) { return cycle_mv != 0; }

const char *supply_boot0(int level) {
    bool ok;
    // The shifter drives the expander's pin while it is turned that way: one of them lets go before the other drives
    if (level < 0) ok = exp_dir(dir | P_BOOT0) && exp_out(out & ~(P_BOOT0_DIR | P_BOOT0));
    else ok = exp_out((level ? out | P_BOOT0 : out & ~P_BOOT0) | P_BOOT0_DIR) && exp_dir(dir & ~P_BOOT0);
    if (!ok) return "the board's expander does not answer";
    st.boot0 = level < 0 ? -1 : level != 0;
    return NULL;
}

void supply_lights(bool a, bool b) { exp_out((out & ~(P_LED_A | P_LED_B)) | (a ? P_LED_A : 0) | (b ? P_LED_B : 0)); }

void supply_poll(void) {
    if (st.discharging && time_reached(discharge_end)) { if (exp_out(out & ~P_DISCHARGE)) st.discharging = false; }
    if (cycle_mv && time_reached(cycle_at)) { cycle_mv = 0; turn_on(); }
    if (record == REC_WAIT && time_reached(record_on_at)) { if (record_mv) turn_on(); record = REC_RUN; }
    if (record == REC_RUN && !dma_channel_is_busy(record_dma)) {
        adc_run(false); adc_fifo_drain(); adc_fifo_setup(false, false, 0, false, false); adc_set_clkdiv(0);
        record = REC_DONE;
    }
    // The expander's interrupt line is low from a change until the inputs are read; every 50 ms in any case
    if (st.expander && (time_reached(next_poll) || !gpio_get(PIN_EXP_INT))) {
        next_poll = make_timeout_time_ms(50);
        if (reg_read(EXPANDER, 0, &in, 1)) {
            st.button = !(in & P_BTN_N);
            if (st.on && !(in & P_FAULT_N)) {
                if (is_nil_time(fault_since)) fault_since = get_absolute_time();
                else if (absolute_time_diff_us(fault_since, get_absolute_time()) > FAULT_MS * 1000) {
                    supply_off(true);
                    st.fault = true;
                }
            } else fault_since = nil_time;
        }
    }
}

const char *supply_record(uint32_t ms, uint32_t want) {
    if (record == REC_WAIT || record == REC_RUN) return "a record is running";
    if (cycle_mv) return "the supply is being cycled";
    if (ms < 1 || ms > RECORD_MAX_MS) return "1 to 2000 ms";
    if (want) {
        if (st.on) return "the supply is on already";
        const char *why = may_turn_on(want);
        if (why) return why;
    } else if (!st.on) return "the supply is off: say a voltage to start it in the record";
    supply_vtgt_mv();
    record_n = ms * (RECORD_RATE / 1000);
    record_mv = want;
    adc_select_input(PIN_ISENSE - 26);
    adc_fifo_setup(true, true, 1, false, false);
    adc_fifo_drain();
    adc_set_clkdiv(48000000 / RECORD_RATE - 1);
    dma_channel_config c = dma_channel_get_default_config(record_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_dreq(&c, DREQ_ADC);
    dma_channel_configure(record_dma, &c, samples, &adc_hw->fifo, record_n, true);
    record_on_at = make_timeout_time_ms(RECORD_BEFORE);
    record = REC_WAIT;
    adc_run(true);
    return NULL;
}

bool supply_recording(void) { return record == REC_WAIT || record == REC_RUN; }
bool supply_record_done(void) { if (record != REC_DONE) return false; record = REC_NONE; return true; }
uint32_t supply_record_count(void) { return record_n; }
int32_t supply_record_ua(uint32_t i) { return ((int32_t)(samples[i] & 0xFFF) - (int32_t)fast_zero) * 161172 / 1000; }

#else

static const char none[] = "this probe has no supply";
void supply_init(void) { }
void supply_poll(void) { }
supply_state_t supply_state(void) { return (supply_state_t){ .boot0 = -1 }; }
const char *supply_on(uint32_t mv) { (void)mv; return none; }
void supply_off(bool d) { (void)d; }
const char *supply_cycle(uint32_t mv, uint32_t ms) { (void)mv; (void)ms; return none; }
bool supply_cycling(void) { return false; }
uint32_t supply_vtgt_mv(void) { return 0; }
bool supply_vsel_mv(uint32_t *mv) { (void)mv; return false; }
bool supply_current_ua(int32_t *ua) { (void)ua; return false; }
const char *supply_boot0(int l) { (void)l; return "this probe has no BOOT0 line"; }
void supply_lights(bool a, bool b) { (void)a; (void)b; }
const char *supply_record(uint32_t ms, uint32_t mv) { (void)ms; (void)mv; return none; }
bool supply_recording(void) { return false; }
bool supply_record_done(void) { return false; }
uint32_t supply_record_count(void) { return 0; }
int32_t supply_record_ua(uint32_t i) { (void)i; return 0; }

#endif
