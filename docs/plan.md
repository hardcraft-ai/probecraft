# ProbeCraft: the plan

No board has been built. The order may change once the first one is on the bench. What the firmware does already:
[fw/README.md](../fw/README.md).

## 1. The first board, before any target

1. Find which end of the voltage switch SW2 is 3.3 V and which is 5 V, and print it on the next revision.
2. Measure the supply: its voltage under load, its limit, and what it does into a short circuit.
3. Compare the current reading with a bench meter from 1 mA to 250 mA, and at zero.
4. Check that an unpowered target stays unpowered with every cable joined.

## 2. Firmware

On [craftcore](https://github.com/hardcraft-ai/craftcore), the common base of the Hardcraft adapters.

1. **A safe start**: outputs off, supply off, reset released, until the host asks; a watchdog brings the
   probe back to this state if the firmware hangs.
2. **CMSIS-DAP over USB**, first SWD, then JTAG. Debuggers that speak it (OpenOCD, pyOCD, probe-rs) should then work
   without software of our own, and GDB through them.
3. **The UART** as a USB serial port beside the debug port, with RTS and CTS.
4. **Supply and meter** as line commands: on, off, discharge, current now, and a record of the current over a start.
5. **SWO**, received by the Pico and passed to the host.

   Steps 1 to 5 are written (0.1.0). Only the debug port over SWD, the UART bridge and the watchdog have run on hardware.

6. Later: the same over Wi-Fi and Bluetooth LE. How fast that can be is to be measured.

## 3. Tests

- The highest SWD and JTAG clock at 1.8, 3.3 and 5 V, with the cable lengths used.
- Flash, verify and reset repeated a thousand times on boards of a few makers.
- Keywords for [TestCraft](https://github.com/hardcraft-ai/testcraft), so that a suite can flash a board, cut its power
  and keep the current of the start as a measurement.

## Still open

- The use of the button and the two lights.
- Whether a second current range, for sleep currents, belongs in revision B.
- Whether the unfitted logic header beside the Pico's antenna costs radio range.
- A box.
