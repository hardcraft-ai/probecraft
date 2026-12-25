// SPDX-License-Identifier: Apache-2.0
// A simulated target behind the lines: an Arm debug port over SWD, or the second of three devices in a JTAG chain
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool jtag;
    int wait_every;             // every so many accesses are answered WAIT
    bool bad_parity;            // of the next read
    bool absent;                // nobody answers
    unsigned contention;        // times that both ends drove SWDIO
    unsigned accesses, waits;
    uint32_t ram[256];          // at 0x20000000
    uint32_t abort;             // the last value written to ABORT
} sim_t;
extern sim_t sim;
void sim_reset(bool jtag);
