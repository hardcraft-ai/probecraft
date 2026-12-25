// SPDX-License-Identifier: Apache-2.0
// ProbeCraft: the main loop. Each USB packet of the debugger is one command; the reply goes back in one packet.
#include <string.h>

#include "control.h"
#include "craft.h"
#include "dap.h"
#include "hardware/adc.h"
#include "hardware/watchdog.h"
#include "lines.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"
#include "serial.h"
#include "supply.h"
#include "tusb.h"

// Commands as they arrive (the host may queue DAP_PACKET_COUNT of them)
static uint8_t queue[DAP_PACKET_COUNT][DAP_PACKET_SIZE];
static uint32_t head, tail;
static bool debugger_led;

void tud_vendor_rx_cb(uint8_t itf, uint8_t const *buffer, uint16_t n) {
    if (n && buffer[0] == 0x07) dap_abort();                // DAP_TransferAbort overtakes the queue and has no reply
    else if (n && head - tail < DAP_PACKET_COUNT) {
        uint8_t *q = queue[head % DAP_PACKET_COUNT];
        memset(q, 0, DAP_PACKET_SIZE);
        memcpy(q, buffer, n > DAP_PACKET_SIZE ? DAP_PACKET_SIZE : n);
        head++;
    }
    // The copy in the class's own buffer is not used
    uint8_t drop[64];
    while (tud_vendor_n_available(itf)) tud_vendor_n_read(itf, drop, sizeof drop);
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) { if (itf == 0) serial_line_state(dtr, rts); }
void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *c) {
    if (itf == 0) serial_line_coding(c->bit_rate, c->data_bits, c->parity, c->stop_bits);
}
void tud_cdc_send_break_cb(uint8_t itf, uint16_t ms) { if (itf == 0) serial_break(ms); }

// The host has gone: everything lets go, the supply too, or a script that died would leave the target fed. Done in the
// main loop, since this may come in the middle of a transfer.
static volatile bool gone;
void tud_umount_cb(void) { gone = true; dap_abort(); }

static void let_go(void) {
    static const uint8_t disconnect[DAP_PACKET_SIZE] = { 0x03 };
    uint8_t res[DAP_PACKET_SIZE];
    head = tail = 0;
    dap_command(disconnect, res);
    serial_line_state(false, false);
    supply_off(false);
}

void dap_busy(void) { watchdog_update(); tud_task(); }
uint32_t dap_time_us(void) { return time_us_32(); }
void dap_wait_us(uint32_t us) { busy_wait_us(us); }
void dap_led(bool on) { debugger_led = on; }
void dap_bootsel(void) { supply_off(false); rom_reset_usb_boot(0, 0); }

int main(void) {
    adc_init();
    lines_init();                                           // before anything else: the target is let alone
    supply_init();
    serial_init();
    control_init();
    lines_set_clock(1000000);
    tusb_init();
    watchdog_enable(1000, true);
    static uint8_t res[DAP_PACKET_SIZE];
    for (;;) {
        watchdog_update();
        tud_task();
        if (gone) { gone = false; let_go(); }
        // One reply at a time in the send buffer: replies queued together would go out as one transfer, and the
        // host would no longer see where each one ends
        if (head != tail && tud_vendor_write_available() == CFG_TUD_VENDOR_TX_BUFSIZE) {
            uint32_t n = dap_command(queue[tail % DAP_PACKET_COUNT], res);
            tail++;
            if (n) { tud_vendor_write(res, n); tud_vendor_write_flush(); }
        }
        serial_poll();
        supply_poll();
        control_poll();
        supply_lights(debugger_led || craft_led_state(), supply_state().on);
    }
}
