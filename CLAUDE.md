# CLAUDE.md – context for AI-assisted work on this project

Claude Code reads this file automatically. It sums up the decisions and history
that aren't obvious from the code. For wiring, setup and the full command
protocol, read `README.md`. It is the reference, so don't repeat it here.

## Goal

Control an nRF24L01 from a ClockworkPi uConsole (Linux), with **each radio
setting adjustable separately**. An Arduino sits between them as a bridge:

```
uConsole --USB serial 115200--> Arduino --SPI--> nRF24L01
```

## Files

- `Arduino_side/Arduino_side.ino`: bridge sketch (moved here from
  `Arduino/Arduino.ino`). Uses the RF24 library by TMRh20 / nRF24 org,
  **v1.6.x**.
- `uconsole/nrf_bridge.py`: the `NRFBridge` Python class (pyserial) and an
  interactive console (`scan` bar chart, `rx` watch).
- `README.md`: wiring, setup, protocol tables, usage notes, two-node test.

## Design decisions (and why)

- **USB serial with a line-based text protocol**, not Firmata, I2C/SPI from the
  uConsole, or binary framing. USB is already there on the uConsole. Text can be
  tested by hand with `picocom`, and one command maps to one RF24 call, which
  makes "control each setting separately" straightforward. Consider a binary or
  bulk command only if throughput becomes a problem.
- **Protocol rules:** one command per line, one reply line per command (except
  `DUMP`). A setting without a value reads it back. Bad commands reply `ERR`.
  Payloads and addresses are hex. Received packets are pushed at any time as
  `RX <pipe> <hex>`, so the Python client runs a reader thread that sends `RX`
  lines to a queue or callback and other lines to the reply queue.
  `SEND` replies `OK <ackhex>` when an ack payload comes back, so every command
  stays a single reply line.
- **RF24 v1.6 API choices:**
  - `openWritingPipe()` is deprecated since v1.5. The sketch stores `txAddr`
    and calls `stopListening(txAddr)` instead.
  - `isListening()` could not be confirmed to exist, so the sketch tracks
    `listening` itself. It also tracks `dynamic` (to choose between
    `getDynamicPayloadSize` and `getPayloadSize`) and `ackPayloads`.
  - `#include <printf.h>` + `printf_begin()` are needed on AVR for `DUMP`
    (`printPrettyDetails`). This was confirmed to compile.
  - Command names are compared with `strcmp_P`/`PSTR` (the `IS()` macro) to
    save RAM on 2 KB AVR boards.
- **Left out on purpose** (see README "Usage notes"): `failureDetected` (only
  exists with `FAILURE_HANDLING`), the fast-write family (too timing-sensitive
  for one serial round trip per call), IRQ functions (IRQ pin not wired, the
  sketch polls), and `txDelay`/`csDelay`.

## Hardware facts

- The Arduino is a CH340-based board and shows up as **`/dev/ttyUSB0`** on the
  uConsole. The user needs to be in the `dialout` group.
- Pins: CE=D9, CSN=D10, SPI on D11/12/13 (Uno/Nano layout).
- An early `ERR radio not found` was caused by **miswiring**, now fixed. If it
  happens again, check wiring (MOSI/MISO swap, mirrored header) and 3.3 V
  power (CH340 clones can have a weak 3.3 V pin; add a 10–100 µF capacitor at
  the module).

## Status (as of 2026-12-31)

- Done: the basic v1.6 sketch compiled and worked. Serial link OK, Arduino
  talks to the radio (`radio.begin()` succeeds).
- Done: the extended sketch (ack payloads, SENDNA, CLOSE, ARC, POWER, RPD,
  SCAN, CARRIER, STATUS, FLUSH, FIFO, RAD) was saved, now at
  `Arduino_side/Arduino_side.ino`.
- Done: README gained "Usage notes" and "Testing by hand" (picocom) sections.
- Done: `nrf_bridge.py` was tested against a simulated Arduino on a
  pseudo-terminal (replies, interleaved `RX` lines, scan parsing).
- **Not yet confirmed:**
  - whether the extended sketch compiles; if not, check `setRadiation`,
    `isFifo(bool)` and `startConstCarrier` first;
  - the numeric values `isFifo` returns (expected 0=occupied, 1=empty, 2=full);
  - `nrf_bridge.py` against the real hardware;
  - an over-the-air test between two nodes.

## Next steps

1. Compile and flash the extended sketch. Run `STATUS`, `DUMP`, `SCAN 50`.
2. Run `python3 uconsole/nrf_bridge.py -p /dev/ttyUSB0` on the uConsole.
3. Two-node radio test (README "Quick radio test"), then try ack payloads.
4. Possible later: a TUI (curses or Textual) for the uConsole screen, a channel
   scanner view, logging of received packets.

## Answers already worked out (don't re-derive)

- **`startConstCarrier(RF24_PA_MAX, 45)`** (bridge: `CARRIER 3 45`, stop with
  `CARRIER 0`): a constant **unmodulated carrier** at 2400 + 45 = **2445 MHz**,
  carrying no data. About 0 dBm (1 mW) on a bare nRF24L01+, up to about
  +20 dBm on PA+LNA modules. It runs until `stopConstCarrier()`. It overlaps
  Wi-Fi channels 5–9, so keep tests short.
- **Its waveform:** ideally a pure, constant-amplitude sine. In practice it
  has a crystal offset of about ±50–150 kHz (±20–60 ppm), phase-noise skirts
  and weak harmonics (4890 MHz…). It's visible as one spike on a spectrum
  analyser or HackRF. A plain RTL-SDR (up to about 1.7 GHz) can't see it, and
  a scope would need more than 5 GHz of bandwidth. For comparison, normal
  data uses GFSK (±160 kHz deviation at 250k/1M, ±320 kHz at 2M), which shows
  as a hump about 1–2 MHz wide.
- **Is channel 45 busy?** On the listening node: `CH 45`, `LISTEN 1`, `RPD`.
  `RPD 1` means a signal above about −64 dBm (a single fixed threshold, no
  finer RSSI). Take many samples, for example
  `sum(nrf.rpd() for _ in range(100))`, or use `SCAN n` and read index 45.
- **Exiting picocom:** Ctrl+A then Ctrl+X (Ctrl+Q quits without resetting
  the port). Inside screen or tmux, press Ctrl+A twice.

## Working notes

- Git: this folder is now its own git repo, with commits already made by the
  user.
- When changing the protocol, update the sketch, `nrf_bridge.py` and the
  README tables together.
- RF24 docs: https://rf24.readthedocs.io/en/stable/classRF24.html
