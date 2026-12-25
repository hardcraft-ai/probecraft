# ProbeCraft

An open debug probe for microcontroller boards: SWD and JTAG, a serial port, a supply for the target and a meter for its
current, on one USB cable. Built on a Raspberry Pi Pico 2 W. Part of [hardcraft.ai](https://hardcraft.ai/probecraft/).

> **Status:** board revision A is designed (December 2026). No board has been ordered or made. A first firmware runs
> on a bare Pico 2 W wired by hand; on the board it has never run. The table below says exactly what exists.

![Revision A, a rendering from the design files](docs/img/board-rev-a.png)

*A rendering from the design files, not a photograph. The Pico 2 W is on the back.*

## Why

Bringing up a board takes a debug probe, a serial adapter, a bench supply and a meter, and each has its own cable and
software. With one device a script, or an AI assistant, can flash a board, cut its power, start it, read its console and
see what the start cost in current.

## The board in short

```
USB ──► Pico 2 W ──► 12 level shifters ──► 100 Ω, ESD ──► JTAG 20 (2.54 and 1.27 mm), SWD 10, UART, AUX
          │                  ▲
          │                  └── VTREF: the target sets the level, 1.65 to 5.5 V
          └── on/off ──► current limit ~0.3 A ──► 0.1 Ω shunt ──► target supply, 3.3 V or USB's 5 V
```

- **The target sets the level.** Each line has a level shifter of its own, fed from the target's reference pin.
  Without a reference the shifters let go, so an unpowered target is not fed through its signals.
- **SWD and JTAG**, with SWO, nTRST and RTCK, on the usual 20-pin and 10-pin connectors. A second 20-pin plug has the
  same order at a 1.27 mm pitch; it is *not* the Cortex Debug + ETM connector.
- **A UART** with RTS and CTS, and BOOT0 and reset on a header of their own.
- **A supply with a meter.** A hand switch chooses 3.3 V or 5 V, so that a script cannot put 5 V on a 3.3 V board.
  Firmware turns the supply on and off, empties the target's capacitors and reads the current.

Every figure, with where it comes from: the [datasheet](docs/datasheet/ProbeCraft-rev-A-datasheet.pdf).

## What exists

| Part | State |
|---|---|
| Plan ([docs/plan.md](docs/plan.md)) | Written: what the firmware is to do, in which order, and what is still open. |
| Schematic and board, revision A | Complete and routed: 108 × 52 mm, six layers. KiCad's electrical check finds no errors; its board check leaves three remarks about the areas round the Pico's antenna, told in the datasheet. No second person has reviewed them yet. The design files are not in this repository: they are to be published when a board has been built and tested. |
| Datasheet ([PDF](docs/datasheet/ProbeCraft-rev-A-datasheet.pdf)) | Issue 0.2, preliminary: design values only, each marked with where it comes from, and what the firmware has done so far. |
| Firmware ([fw/](fw/README.md)) | Version 0.1.0. SWD, OpenOCD with GDB, probe-rs and the UART bridge tried on a bare Pico 2 W. JTAG tested only against a simulated target. The board's supply, meter and shifters: written from the schematic, not tested. |
| Host tools | Not started. Debugging needs none of our own: OpenOCD and probe-rs speak CMSIS-DAP. The supply and the meter are lines on a serial port. |
| AI skill ([skill/probecraft/SKILL.md](skill/probecraft/SKILL.md)) | A first page: what is here, what is not, the connectors, the Pico's pins and the rules. |

## Limits of revision A

Full Speed USB only (12 Mbit/s), no logic under 1.65 V, about 0.25 A for the target with certainty, one current range
(sleep currents of a few microamperes are out of reach), no trace port, and no isolation: the target's ground is the
computer's ground.

## Principles

- **Original work only.** No vendor code, no copied documents, facts in our own words:
  [CONTRIBUTING.md](CONTRIBUTING.md).
- **Say what was tested.** Every claim in this repository is either tested, and says on what, or marked as not tested.
- **Quiet until asked.** The probe is to drive nothing and feed nothing until the host asks.

## Licences

Code: Apache-2.0 ([LICENSE](LICENSE)). Documentation and drawings: CC BY 4.0 ([docs/LICENSE](docs/LICENSE)). Hardware
design files, when published: CERN-OHL-S-2.0 ([hw/LICENSE](hw/LICENSE)).
