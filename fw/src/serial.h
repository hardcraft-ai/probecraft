// SPDX-License-Identifier: Apache-2.0
// The target's UART as a USB serial port, and SWO received by the second UART
#pragma once
#include <stdbool.h>
#include <stdint.h>

void serial_init(void);
void serial_poll(void);
void serial_line_state(bool dtr, bool rts);             // from the host: the port is open while DTR is on
void serial_line_coding(uint32_t baud, uint8_t bits, uint8_t parity, uint8_t stop);
void serial_break(uint16_t ms);                         // 0xFFFF: until 0
void serial_set_flow(bool on);                          // RTS and CTS by the hardware's need instead of the host's
bool serial_flow(void);
void serial_set_loop(bool on);                          // what is sent comes back inside the chip, for tests
const char *serial_state(void);                         // closed, listening (nothing driven yet), open
uint32_t serial_baud(void);
uint32_t serial_lost(void);                             // bytes that came faster than the host took them
