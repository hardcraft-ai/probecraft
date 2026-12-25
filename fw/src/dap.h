// SPDX-License-Identifier: Apache-2.0
// The CMSIS-DAP commands, SWD and JTAG: one command in, one response out
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DAP_PACKET_SIZE   64
#define DAP_PACKET_COUNT  4
#define SWO_BUFFER        16384

// Runs one command; returns the length of the response, or 0 for a command that has none. `req` holds
// DAP_PACKET_SIZE bytes, zeros after the command's end.
uint32_t dap_command(const uint8_t *req, uint8_t *res);
// A request to give up the transfer that is running; called from dap_busy()
void dap_abort(void);
bool dap_connected(void);

// What dap.c asks of the rest of the firmware
const char *dap_serial(void);
void dap_busy(void);                        // called while a transfer waits for the target
void dap_wait_us(uint32_t us);
uint32_t dap_time_us(void);
void dap_led(bool on);
void dap_bootsel(void);
// SWO (serial.c). A rate of 0 stops it; the return value is the rate that was set
uint32_t swo_start(uint32_t baud);
void swo_stop(void);
bool swo_running(void);
bool swo_overrun(void);                     // since the last call
uint32_t swo_count(void);
uint32_t swo_read(uint8_t *out, uint32_t max);
