// SPDX-License-Identifier: Apache-2.0
#include "control.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "craft.h"
#include "dap.h"
#include "hardware/watchdog.h"
#include "id.h"
#include "line.h"
#include "lines.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "platform.h"
#include "serial.h"
#include "supply.h"
#include "tusb.h"

#define CDC_CONTROL  1
#define RECORD_ROWS  200

static bool reset_held;
static absolute_time_t reset_end;
static craft_link_t cycle_link, record_link;
static uint32_t record_row, record_rows;

// ---------------------------------------------------------------- craftcore's platform (common/platform.h)

size_t craft_platform_uid(uint8_t *out, size_t max) {
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    size_t n = PICO_UNIQUE_BOARD_ID_SIZE_BYTES < max ? PICO_UNIQUE_BOARD_ID_SIZE_BYTES : max;
    memcpy(out, id.id, n);
    return n;
}

const char *dap_serial(void) { return id_serial(); }
void craft_platform_reboot(void) { supply_off(false); watchdog_reboot(0, 0, 10); }
uint32_t craft_ms(void) { return to_ms_since_boot(get_absolute_time()); }
static bool led;
void craft_led(bool on) { led = on; }
bool craft_led_state(void) { return led; }
const char craft_platform_help[] = "++bootsel (USB bootloader, for a new firmware)  ";

bool craft_platform_command(const char *line, bool trusted) {
    const char *a;
    if (!craft_is_cmd(line, "bootsel", &a)) return false;
    if (trusted) dap_bootsel();
    return true;
}

void fw_command(const char *args, bool trusted, void (*reply)(const char *)) {
    (void)args; (void)trusted;
    reply("fw " CRAFT_VERSION " " CRAFT_TARGET ", updated with a UF2 file in the USB bootloader: ++bootsel\n");
}

// ---------------------------------------------------------------- the commands

static void say(const char *why) {
    if (!why) { craft_reply("ok\n"); return; }
    craft_reply("error: "); craft_reply(why); craft_reply("\n");
}

// "3.3" or "3300" and so on, as millivolts; 0 for something else. Only the two voltages of the board pass later on.
static uint32_t volts(const char *a) {
    if (!a) return 0;
    if (!strncmp(a, "3.3", 3) && (a[3] == 0 || a[3] == ' ')) return 3300;
    if (a[0] == '5' && (a[1] == 0 || a[1] == ' ' || !strcmp(a + 1, ".0"))) return 5000;
    return 0;
}

static const char *word(const char *a) {        // the next word of an argument, or NULL
    if (!a || !(a = strchr(a, ' '))) return NULL;
    while (*a == ' ') a++;
    return *a ? a : NULL;
}

static void milli(char *b, size_t n, const char *name, int32_t v, const char *unit) {
    unsigned u = v < 0 ? -v : v;
    snprintf(b, n, "%s %s%u.%03u %s\n", name, v < 0 ? "-" : "", u / 1000, u % 1000, unit);
}

static void state(void) {
    char b[160];
    supply_state_t s = supply_state();
    milli(b, sizeof b, "vtref", lines_vref_mv(), "V"); craft_reply(b);
    snprintf(b, sizeof b, "debugger %s\nreset %s\nuart %s, %u baud, flow %s, lost %u\n", dap_connected() ? "connected" : "none",
             lines_reset_get() ? "high" : "low", serial_state(), (unsigned)serial_baud(),
             serial_flow() ? "on" : "off", (unsigned)serial_lost());
    craft_reply(b);
#if HAS_SUPPLY
    uint32_t mv;
    int32_t ua;
    snprintf(b, sizeof b, "supply %s%s\n", supply_cycling() ? "cycling" : s.on ? "on" : "off", s.fault ? ", cut: overload" : "");
    craft_reply(b);
    milli(b, sizeof b, "vtgt", supply_vtgt_mv(), "V"); craft_reply(b);
    if (supply_vsel_mv(&mv)) { milli(b, sizeof b, "switch", mv, "V"); craft_reply(b); }
    if (supply_current_ua(&ua)) { milli(b, sizeof b, "current", ua, "mA"); craft_reply(b); }
    snprintf(b, sizeof b, "boot0 %s\nbutton %s\nexpander %s\nconverter %s\n", s.boot0 < 0 ? "released" : s.boot0 ? "1" : "0",
             s.button ? "down" : "up", s.expander ? "ok" : "no answer", s.converter ? "ok" : "no answer");
    craft_reply(b);
#else
    (void)s;
    craft_reply("supply none\n");
#endif
}

static bool command(const char *line) {
    const char *a;
    char b[64];
    if (craft_is_cmd(line, "state", &a)) state();
    else if (craft_is_cmd(line, "vtref", &a)) { milli(b, sizeof b, "vtref", lines_vref_mv(), "V"); craft_reply(b); }
    else if (craft_is_cmd(line, "reset", &a)) {
        int ms = a ? atoi(a) : 100;
        if (ms < 1 || ms > 10000) say("1 to 10000 ms");
        else { lines_reset(false); reset_held = true; reset_end = make_timeout_time_ms(ms); say(NULL); }
    } else if (craft_is_cmd(line, "supply", &a)) {
        if (a && !strncmp(a, "on", 2) && (a[2] == ' ' || !a[2])) say(supply_on(volts(word(a))));
        else if (a && !strcmp(a, "off")) { supply_off(true); say(HAS_SUPPLY ? NULL : "this probe has no supply"); }
        else if (a && !strncmp(a, "cycle", 5) && (a[5] == ' ' || !a[5])) {
            const char *v = word(a), *t = word(v);
            const char *why = supply_cycle(volts(v), t ? strtoul(t, NULL, 10) : 500);
            if (why) say(why); else cycle_link = craft_link();      // "ok" when the supply is on again
        } else say("++supply on 3.3|5, off, or cycle 3.3|5 [ms off]");
    } else if (craft_is_cmd(line, "current", &a)) {
        int32_t ua;
        if (supply_current_ua(&ua)) { milli(b, sizeof b, "current", ua, "mA"); craft_reply(b); }
        else say(HAS_SUPPLY ? "the converter does not answer" : "this probe has no meter");
    } else if (craft_is_cmd(line, "record", &a)) {
        const char *v = word(a);
        const char *why = v && !volts(v) ? "say the voltage the target takes: 3.3 or 5" : supply_record(a ? strtoul(a, NULL, 10) : 500, volts(v));
        if (why) say(why); else record_link = craft_link();
    } else if (craft_is_cmd(line, "boot0", &a)) {
        if (a && !strcmp(a, "off")) say(supply_boot0(-1));
        else if (a && (a[0] == '0' || a[0] == '1') && !a[1]) say(supply_boot0(a[0] - '0'));
        else say("++boot0 0|1|off");
    } else if (craft_is_cmd(line, "flow", &a)) { if (a) serial_set_flow(atoi(a)); craft_reply_int(serial_flow()); }
    else if (craft_is_cmd(line, "loop", &a)) { serial_set_loop(a && atoi(a)); say(NULL); }
    else if (craft_is_cmd(line, "hang", &a)) { for (;;) tight_loop_contents(); }    // the watchdog's test
    else return false;
    return true;
}

static const craft_device_t device = {
    .name = "probecraft", .title = "ProbeCft", .what = "ProbeCraft debug probe", .command = command,
    .help = "++state  ++vtref  ++reset [ms]  ++supply on 3.3|5 / off / cycle 3.3|5 [ms]  ++current  ++record ms [3.3|5]\n"
            "++boot0 0|1|off  ++flow 0|1 (RTS and CTS)  ++loop 0|1 (UART back to itself)  ++hang (watchdog test)\n",
};

// ---------------------------------------------------------------- the link

static void sink(const void *data, size_t n) {
    const uint8_t *p = data;
    absolute_time_t give_up = make_timeout_time_ms(100);
    while (n && tud_cdc_n_connected(CDC_CONTROL) && !time_reached(give_up)) {
        uint32_t k = tud_cdc_n_write(CDC_CONTROL, p, n);
        p += k; n -= k;
        tud_cdc_n_write_flush(CDC_CONTROL);
        if (n) { tud_task(); dap_busy(); }
    }
}

// A record goes out a row at a time as the link has room: the mean and the highest of each stretch
static void record_poll(void) {
    char b[80];
    if (supply_record_done()) {
        record_row = 0;
        record_rows = supply_record_count() < RECORD_ROWS ? supply_record_count() : RECORD_ROWS;
        craft_send(record_link, "ms,mean_mA,max_mA\n");
    }
    if (record_row >= record_rows || tud_cdc_n_write_available(CDC_CONTROL) < sizeof b) return;
    uint32_t n = supply_record_count(), from = (uint64_t)n * record_row / record_rows, to = (uint64_t)n * (record_row + 1) / record_rows;
    int64_t sum = 0;
    int32_t max = INT32_MIN;
    for (uint32_t i = from; i < to; i++) { int32_t v = supply_record_ua(i); sum += v; if (v > max) max = v; }
    int32_t mean = sum / (int32_t)(to - from), t = (int32_t)(from * 1000 / (RECORD_RATE / 1000)) - RECORD_BEFORE * 1000;
    snprintf(b, sizeof b, "%.2f,%.2f,%.2f\n", t / 1000.0, mean / 1000.0, max / 1000.0);
    craft_send(record_link, b);
    if (++record_row == record_rows) craft_send(record_link, "end\n");
}

void control_init(void) { craft_set_device(&device); }

void control_poll(void) {
    static craft_input_t in = { .sink = sink, .trusted = true };
    if (reset_held && time_reached(reset_end)) { lines_reset(true); reset_held = false; }
    if (cycle_link && !supply_cycling()) { craft_send(cycle_link, supply_state().on ? "ok\n" : "error: the supply stayed off\n"); cycle_link = NULL; }
    record_poll();
    // Some characters a round, so that the debugger's packets do not wait for a long line
    uint8_t c[64];
    uint32_t n = tud_cdc_n_read(CDC_CONTROL, c, sizeof c);
    for (uint32_t i = 0; i < n; i++) craft_feed(&in, c[i]);
}
