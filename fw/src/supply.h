// SPDX-License-Identifier: Apache-2.0
// The target's supply and its meter, the port expander and the lights. On a probe without them the calls do nothing.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool expander, converter;       // answered on the I2C bus
    bool on, fault, button, discharging;
    int boot0;                      // 0, 1, or -1: let go
} supply_state_t;

void supply_init(void);
void supply_poll(void);
supply_state_t supply_state(void);
const char *supply_on(uint32_t want_mv);        // NULL, or why not. The voltage is the one the user expects.
void supply_off(bool discharge);
const char *supply_cycle(uint32_t want_mv, uint32_t off_ms);
bool supply_cycling(void);
uint32_t supply_vtgt_mv(void);
bool supply_vsel_mv(uint32_t *mv);              // what the hand switch chooses
bool supply_current_ua(int32_t *ua);            // by the 16-bit converter, zero taken off
const char *supply_boot0(int level);            // 0, 1, or -1
void supply_lights(bool a, bool b);

// The current over a time, 50 000 times a second
#define RECORD_RATE    50000
#define RECORD_MAX_MS  2000
#define RECORD_BEFORE  5                        // ms before a supply that the record turns on
const char *supply_record(uint32_t ms, uint32_t want_mv);   // want_mv 0: the supply stays as it is
bool supply_recording(void);
bool supply_record_done(void);                  // true once, when a record is ready
uint32_t supply_record_count(void);
int32_t supply_record_ua(uint32_t i);
