# ProbeCraft firmware

Version 0.1.0, a first one. One USB cable carries a CMSIS-DAP v2 debug probe and two serial ports: the target's UART, and the
probe's own commands. It needs an RP2350 (Pico 2 W or Pico 2) and is built for one of two wirings:

- **`probecraft`**: the ProbeCraft board, revision A. **Never run on a board, because none has been made.**
- **`pico`**: a bare Pico 2 or Pico 2 W with wires, no board needed. This one is tested, see below.

## Build

```sh
cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk            # the board; -DPROBE_WIRING=pico for a bare Pico
ninja -C build                                                            # build/probecraft.uf2
```

Hold BOOTSEL, plug the Pico in and copy the UF2 file to its drive. Later `++bootsel` on the command port does without the
button. Do not put the `probecraft` build on a bare Pico wired to a target, or the other way round: the pins differ.

## Wiring a bare Pico 2 (`PROBE_WIRING=pico`)

| Pico | Target | Pico | Target |
|---|---|---|---|
| GP2 | SWCLK / TCK | GP9 | SWO / TDO |
| GP3 | SWDIO / TMS | GP7 | TDI |
| GP1 | nRESET | GP12, GP13 | UART: the Pico's TX, RX |
| GND | GND | GP26 | target's supply through 20 kΩ, with 10 kΩ from GP26 to ground |

3.3 V targets only: a bare Pico has no level shifters. The target has a supply of its own.

## Use

Any debugger that speaks CMSIS-DAP finds the probe by itself:

```sh
openocd -c "adapter driver cmsis-dap; transport select swd" -f target/stm32f1x.cfg      # GDB: target extended-remote :3333
probe-rs run --chip STM32F103C8 firmware.elf
```

The first serial port is the target's UART. The second takes lines (`++help` lists them):

| Command | What it does |
|---|---|
| `++state` | Everything at once: level, debugger, reset, UART, supply |
| `++vtref` | The target's level |
| `++reset [ms]` | Pulls nRESET low for a while (100 ms) |
| `++flow 0\|1` | RTS and CTS by need, not by the host's wish (board only) |
| `++supply on 3.3\|5` | Feeds the target. The voltage is the one it takes: refused if the hand switch is at the other one, or if the target has a supply already (board only) |
| `++supply off`, `++supply cycle 3.3\|5 [ms]` | Off, and the capacitors emptied; off for a while and on again (board only) |
| `++current` | What the target draws now (board only) |
| `++record ms [3.3\|5]` | The current 50 000 times a second for up to 2 s, 200 rows of mean and highest. With a voltage it starts the supply 5 ms into the record (board only) |
| `++boot0 0\|1\|off` | Drives BOOT0, or lets go of it (board only) |
| `++bootsel`, `++rst`, `++id`, `++ver` | Bootloader, restart, name, version |

## How it behaves

- **Quiet until asked.** Nothing is driven or fed after a start. The debug lines are driven while a debugger is connected,
  the UART's from the first byte the host sends until its port is closed: an open port only listens. When the host goes away, everything lets go, and the supply goes off.
- **On the board, sending on the UART turns all output shifters on**, since they share one enable pin: SWCLK then rests low
  and TDI and nTRST high, also with no debugger.
- **The watchdog** restarts a hung probe within about a second, and resistors on the board hold the supply and the outputs off
  meanwhile.
- **An overload** that lasts 100 ms turns the supply off.

## Tested, and not

On 25 December 2026, version 0.1.0:

| What | How |
|---|---|
| CMSIS-DAP commands for SWD and JTAG, with WAIT, parity errors, oversized counts, and both ends never driving SWDIO at once | On a computer against a simulated target: `sh test/run.sh` |
| SWD to 16 MHz (the rate asked, not measured on the wire), RAM write and read back, 100 connections in a row, the UART to 3 Mbaud looped inside the chip while the debugger reads flash, the watchdog | Pico 2 W, `pico` wiring, against an STM32WLE5: `python3 test/hil.py --help` |
| OpenOCD 0.12 with GDB (stop, registers, memory, step); probe-rs 0.32 (memory read) | The same |
| Flash programming: 256 kB erased, written and verified, once with OpenOCD (11.4 s without the verification) and once with probe-rs (10 s with it); the target's program ran afterwards | The same, 8 MHz asked |

Flash of the same target read at 146 to 163 kB/s, RAM written at 111 to 186 kB/s.

**Not tested:** JTAG on a real target, SWO, the UART through its pins, flash programming of other targets, Windows and Linux,
and everything only the board has: shifters, supply, meter, record, BOOT0, lights, flow control.

**Not there yet:** RTCK, SWO in Manchester form or as a stream, the OLED, Wi-Fi, Bluetooth, updates without the USB bootloader.
The debug lines are driven by the processor, not by PIO, so faster is possible. The USB product ID is the one of Raspberry Pi's
own probe firmware, which debuggers know; the probe is to get its own.
