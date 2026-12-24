---
name: probecraft
description: Work on ProbeCraft, an open debug probe on a Raspberry Pi Pico 2 W with SWD, JTAG, a UART, a switchable supply for the target and a current meter - what the board is designed to do, its connectors and limits, the firmware plan. Use when the user has this repository, wants to write the probe's firmware, asks which pin of its connectors carries what, or asks what the probe can and cannot do.
---

# ProbeCraft

A debug probe for microcontroller boards: SWD and JTAG with SWO, a UART with flow control, and a supply for the target
with a current meter, on one USB cable.

**Status: board revision A is designed, not built, and there is no firmware.** Read the table in
[README.md](../../README.md#what-exists) before you promise the user anything. Do not describe a missing part as
working, and do not give the user commands to type at a probe that does not exist.

## Rules

- **Original work only.** Do not copy text, tables, schematics or code from datasheets, reference designs or other
  probes into this repository. Learn the fact, write it in your own words, name the source.
  [CONTRIBUTING.md](../../CONTRIBUTING.md) has the details.
- **Say what was tested.** A figure in the datasheet is a design value, not a measurement: say so when you quote it.
- **Do not feed a target the user did not ask you to feed.** Ask which voltage the board takes and whether it has a
  supply of its own. A person sets the voltage switch by hand; never assume its position.
- **Jumper J8 stays open** when the target has its own supply.
- **Not for circuits joined to the mains.** Nothing in the probe is isolated.

## The connectors

J4 (2.54 mm) and J9 (1.27 mm) have the same 20 pins:

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | VTREF, the target's level | 11 | RTCK |
| 3 | nTRST | 13 | SWO / TDO |
| 5 | TDI | 15 | nRESET |
| 7 | SWDIO / TMS | 17 | open |
| 9 | SWCLK / TCK | 19 | target supply, out |

Pin 2 is open, the even pins from 4 to 20 are ground. J9 is not the Cortex Debug + ETM connector: that one has another
order.

- J5 (Cortex Debug, 10 pins, 1.27 mm): 1 VTREF, 2 SWDIO, 4 SWCLK, 6 SWO, 8 TDI, 10 nRESET, 3, 5 and 9 ground, 7 key.
- J6 (UART): 1 ground, 2 CTS in, 3 target supply, 4 TXD out, 5 RXD in, 6 RTS out. Directions are the probe's.
- J7 (AUX): 1 target supply, 2 ground, 3 BOOT0, 4 nRESET.

VTREF must be joined, or the level shifters stay off.

## For the firmware

GPIO of the Pico 2 W:

| GPIO | Signal | GPIO | Signal |
|---|---|---|---|
| 0, 1 | UART TX, RX | 11 | nRESET read back |
| 2, 3 | UART CTS, RTS | 12, 13 | nTRST, RTCK |
| 4, 5, 6 | SWCLK, SWDIO, SWDIO direction | 14 | target supply on |
| 7 | TDI | 16, 17 | I²C SDA, SCL |
| 8 | outputs on | 20, 21 | port expander interrupt, converter ready |
| 9 | SWO / TDO | 26 | target current |
| 10 | pull nRESET low | 27, 28 | target supply and VTREF, divided |

On the I²C bus: a TCA9534 port expander (0x20: lights, button, discharge, supply fault, BOOT0 and its direction), an
ADS1115 converter and the OLED. The expander starts with every pin an input. Keep the supply, the outputs and the reset
on the Pico's own pins: pull-down resistors hold them off while the Pico is in reset, and a watchdog has to reset a
firmware that hangs.

The order of work: [docs/plan.md](../../docs/plan.md).
