// SPDX-License-Identifier: Apache-2.0
// Both receivers write into rings by DMA, so that nothing is lost while the processor clocks a debug transfer.
#include "serial.h"

#include <string.h>

#include "board.h"
#include "dap.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/uart.h"
#include "lines.h"
#include "pico/stdlib.h"
#include "tusb.h"

#define CDC_UART     0
#define RING_BITS    14
#define RING         (1u << RING_BITS)
_Static_assert(RING == SWO_BUFFER, "the size told to the host");

typedef struct {
    uint8_t *data;
    int dma;
    uart_inst_t *uart;
    uint32_t seen, tail;            // bytes received and taken, counted from the start
    bool overrun;
} ring_t;

static uint8_t uart_data[RING] __attribute__((aligned(RING)));
static uint8_t swo_data[RING] __attribute__((aligned(RING)));
static ring_t rx = { .data = uart_data, .dma = -1, .uart = uart0 }, swo = { .data = swo_data, .dma = -1, .uart = uart1 };

static void ring_start(ring_t *r) {
    if (r->dma < 0) r->dma = dma_claim_unused_channel(true);
    else dma_channel_abort(r->dma);
    r->seen = r->tail = 0;
    r->overrun = false;
    dma_channel_config c = dma_channel_get_default_config(r->dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_ring(&c, true, RING_BITS);
    channel_config_set_dreq(&c, uart_get_dreq(r->uart, false));
    dma_channel_configure(r->dma, &c, r->data, &uart_get_hw(r->uart)->dr, dma_encode_endless_transfer_count(), true);
}

// How many bytes wait. Must be called at least once for every ring's worth of data.
static uint32_t ring_update(ring_t *r) {
    if (r->dma < 0) return 0;
    uint32_t at = (dma_channel_hw_addr(r->dma)->write_addr - (uint32_t)(uintptr_t)r->data) & (RING - 1);
    r->seen += (at - r->seen) & (RING - 1);
    return r->seen - r->tail;
}

static uint32_t ring_read(ring_t *r, uint8_t *out, uint32_t max) {
    uint32_t n = ring_update(r);
    if (n > max) n = max;
    for (uint32_t i = 0; i < n; i++) out[i] = r->data[(r->tail + i) & (RING - 1)];
    r->tail += n;
    return n;
}

// Bytes about to be written over are given up, and counted, before the DMA reaches them
static uint32_t ring_trim(ring_t *r) {
    uint32_t n = ring_update(r), most = RING - RING / 8;
    if (n <= most) return 0;
    r->tail += n - most;
    r->overrun = true;
    return n - most;
}

// ---------------------------------------------------------------- the UART

static struct { uint32_t baud; uint8_t bits, parity, stop; } coding = { 115200, 8, 0, 0 };
static bool is_open, driving, host_rts, flow, breaking;
static uint32_t lost;
static absolute_time_t break_end;

static void coding_apply(void) {
    uart_set_baudrate(uart0, coding.baud ? coding.baud : 115200);
    uart_set_format(uart0, coding.bits >= 5 && coding.bits <= 8 ? coding.bits : 8, coding.stop ? 2 : 1,
                    coding.parity == 1 ? UART_PARITY_ODD : coding.parity == 2 ? UART_PARITY_EVEN : UART_PARITY_NONE);
}

static void pins_apply(void) {
    // Until the UART drives them the pins are plain GPIO, whose levels lines.c rules
    gpio_set_function(PIN_UART_TX, driving ? GPIO_FUNC_UART : GPIO_FUNC_SIO);
#ifdef PIN_UART_CTS
    uart_set_hw_flow(uart0, flow, false);
#endif
}

static void rts_apply(void) {
#ifdef PIN_UART_RTS
    // Low says "send". With flow control the host's wish is joined by the room left in the ring
    bool ready = host_rts && (!flow || ring_update(&rx) < RING / 2);
    gpio_put(PIN_UART_RTS, !(driving && ready));
#endif
}

void serial_init(void) {
    uart_init(uart0, 115200);
    gpio_init(PIN_UART_TX);
#if WIRING_PROBECRAFT
    gpio_put(PIN_UART_TX, 1);
    gpio_init(PIN_UART_RTS); gpio_put(PIN_UART_RTS, 1);
    gpio_set_function(PIN_UART_CTS, GPIO_FUNC_UART);
#else
    gpio_disable_pulls(PIN_UART_TX);
#endif
    gpio_set_function(PIN_UART_RX, GPIO_FUNC_UART);
    gpio_pull_up(PIN_UART_RX);
    ring_start(&rx);
    pins_apply();
}

// An open port only listens until the host sends something: a program that opens every port to see what is there does
// not make the probe drive the target.
static void drive(bool on) {
    if (on == driving) return;
    if (on) lines_outputs(OUT_UART, true);      // the shifter turns to the target before the UART drives the pin
    driving = on;
    pins_apply();
    rts_apply();
    if (!on) lines_outputs(OUT_UART, false);
}

void serial_line_state(bool dtr, bool rts) {
    host_rts = rts;
    if (dtr && !is_open) {
        is_open = true;
        ring_start(&rx);
        if (flow) drive(true);
    } else if (!dtr && is_open) {
        is_open = false;
        drive(false);
        tud_cdc_n_read_flush(CDC_UART);
    }
    rts_apply();
}

void serial_line_coding(uint32_t baud, uint8_t bits, uint8_t parity, uint8_t stop) {
    coding.baud = baud; coding.bits = bits; coding.parity = parity; coding.stop = stop;
    coding_apply();
}

void serial_break(uint16_t ms) {
    if (ms && is_open) drive(true);
    breaking = ms != 0;
    break_end = ms == 0xFFFF ? at_the_end_of_time : make_timeout_time_ms(ms);
    uart_set_break(uart0, breaking);
}

void serial_set_flow(bool on) { flow = on; if (on && is_open) drive(true); pins_apply(); rts_apply(); }
bool serial_flow(void) { return flow; }
void serial_set_loop(bool on) { hw_write_masked(&uart_get_hw(uart0)->cr, on ? UART_UARTCR_LBE_BITS : 0, UART_UARTCR_LBE_BITS); }
const char *serial_state(void) { return !is_open ? "closed" : driving ? "open" : "listening"; }
uint32_t serial_baud(void) { return coding.baud; }
uint32_t serial_lost(void) { return lost; }

void serial_poll(void) {
    if (breaking && time_reached(break_end)) serial_break(0);
    if (!is_open) { rx.tail += ring_update(&rx); }
    else {
        lost += ring_trim(&rx);
        uint8_t b[64];
        uint32_t room = tud_cdc_n_write_available(CDC_UART), n;
        if (room > sizeof b) room = sizeof b;
        if (room && (n = ring_read(&rx, b, room))) tud_cdc_n_write(CDC_UART, b, n);
        tud_cdc_n_write_flush(CDC_UART);
        if (!driving && tud_cdc_n_available(CDC_UART)) drive(true);
        while (uart_is_writable(uart0) && tud_cdc_n_available(CDC_UART)) {
            uint8_t c;
            tud_cdc_n_read(CDC_UART, &c, 1);
            uart_get_hw(uart0)->dr = c;
        }
        if (flow) rts_apply();
    }
    ring_trim(&swo);
}

// ---------------------------------------------------------------- SWO

static bool swo_on;

uint32_t swo_start(uint32_t baud) {
    // The UART divides its clock by 16 at the least
    if (baud < 1200 || baud > clock_get_hz(clk_peri) / 16) { swo_stop(); return 0; }
    uint32_t got = swo_on ? uart_set_baudrate(uart1, baud) : uart_init(uart1, baud);
    if (!swo_on) { gpio_set_function(PIN_TDO, GPIO_FUNC_UART); gpio_pull_up(PIN_TDO); }
    ring_start(&swo);
    swo_on = true;
    return got;
}

void swo_stop(void) {
    if (!swo_on) return;
    dma_channel_abort(swo.dma);
    uart_deinit(uart1);
    gpio_init(PIN_TDO); gpio_pull_up(PIN_TDO);
    swo_on = false;                             // what came stays to be read
}

bool swo_running(void) { return swo_on; }
bool swo_overrun(void) { bool o = swo.overrun; swo.overrun = false; return o; }
uint32_t swo_count(void) { return ring_update(&swo); }
uint32_t swo_read(uint8_t *out, uint32_t max) { return ring_read(&swo, out, max); }
