# nrf_to_uconsole

Control an nRF24L01 radio from a ClockworkPi uConsole, using an Arduino as a
USB-serial bridge. The uConsole sends text commands; the Arduino turns each one
into an RF24 library call.

```
uConsole  --USB serial 115200-->  Arduino  --SPI-->  nRF24L01
```

## Layout

| Path | What |
|---|---|
| `Arduino/Arduino.ino` | Bridge sketch (RF24 by TMRh20, v1.6.x) |
| `uconsole/nrf_bridge.py` | Python library + interactive console for the uConsole |

## Wiring (Uno / Nano)

| nRF24 | Arduino |
|---|---|
| VCC | 3.3 V (not 5 V), 10–100 µF capacitor across VCC/GND at the module |
| GND | GND |
| CE | D9 |
| CSN | D10 |
| SCK | D13 |
| MOSI | D11 |
| MISO | D12 |
| IRQ | not connected |

On clone Nanos (CH340, shows up as `/dev/ttyUSB0`) the 3.3 V pin may be too weak;
use a separate 3.3 V regulator if the radio is unreliable.

## Setup on the uConsole

```bash
sudo apt install python3-serial
sudo usermod -aG dialout $USER      # then log out and back in
python3 uconsole/nrf_bridge.py -p /dev/ttyUSB0
```

The console accepts raw commands (below) plus `scan [passes]` for a bar chart,
`rx` to watch received packets, `help` and `quit`.

As a library:

```python
from nrf_bridge import NRFBridge

with NRFBridge("/dev/ttyUSB0") as nrf:
    nrf.channel(76)
    nrf.data_rate("250k")
    nrf.tx_address("E7E7E7E7E7")
    ok, ack = nrf.send(b"Hello")
```

## Protocol

One command per line, one reply line per command (`DUMP` prints several).
A setting command without a value reads it back. Unknown or malformed
commands reply `ERR`. Payloads and addresses are hex, 1–32 bytes / 3–5 bytes.

Packets received while listening are pushed at any time as `RX <pipe> <hex>`.

### Settings

| Command | RF24 call | Reply |
|---|---|---|
| `CH [n]` | `setChannel` / `getChannel` (0–125) | `CH n` |
| `PA [lvl] [lna]` | `setPALevel` / `getPALevel` (0=MIN 1=LOW 2=HIGH 3=MAX) | `PA n` |
| `RATE [n]` | `setDataRate` / `getDataRate` (0=1M 1=2M 2=250K) | `RATE n` or `ERR` |
| `RAD lvl rate [lna]` | `setRadiation` | `OK` |
| `CRC [n]` | `setCRCLength` / `disableCRC` (0=off 1=8-bit 2=16-bit) | `CRC n` |
| `RETRY d c` | `setRetries` (0–15 each) | `OK` |
| `ACK 0/1` · `ACK p 0/1` | `setAutoAck` (all pipes / one pipe) | `OK` |
| `DYN 0/1` | `enable/disableDynamicPayloads` | `OK` |
| `SIZE [n]` | `setPayloadSize` / `getPayloadSize` (1–32) | `SIZE n` |
| `AW n` | `setAddressWidth` (3–5) | `OK` |

### Addresses and pipes

| Command | RF24 call | Reply |
|---|---|---|
| `TXADDR hex` | `stopListening(txAddress)` | `OK` |
| `RXADDR p hex` | `openReadingPipe` (pipe 0–5) | `OK` |
| `CLOSE p` | `closeReadingPipe` | `OK` |
| `LISTEN 0/1` | `startListening` / `stopListening` | `OK` |

Address bytes go out least significant first; use the same hex on both ends.

### Sending, acks

| Command | RF24 call | Reply |
|---|---|---|
| `SEND hex` | `write` | `OK`, `OK <ackhex>` or `FAIL` |
| `SENDNA hex` | `write(buf, len, true)`, no ack requested (needs `DYNACK`) | `OK` / `FAIL` |
| `DYNACK` | `enableDynamicAck` | `OK` |
| `ACKPL 0/1` | `enableAckPayload` (also turns on dynamic payloads) / `disableAckPayload` | `OK` |
| `WACK p hex` | `writeAckPayload` (receiver side, one per incoming packet) | `OK` / `FAIL` |
| `ARC` | `getARC`, retries used by the last send | `ARC n` |

### Power and diagnostics

| Command | RF24 call | Reply |
|---|---|---|
| `POWER 0/1` | `powerDown` / `powerUp` | `OK` |
| `RPD` | `testRPD` | `RPD 0/1` |
| `SCAN n` | `testRPD` on channels 0–125, `n` passes (~30 ms each) | `SCAN c0 … c125` |
| `CARRIER lvl ch` · `CARRIER 0` | `startConstCarrier` / `stopConstCarrier` | `OK` |
| `STATUS` | `isChipConnected`, `isPVariant` | `STATUS conn pvar` |
| `FLUSH TX` · `FLUSH RX` | `flush_tx` / `flush_rx` | `OK` |
| `FIFO` | `isFifo(true)`, `isFifo(false)`, `rxFifoFull` | `FIFO tx rx full` |
| `DUMP` | `printPrettyDetails` | several lines |

## Usage notes

- **Ack payloads:** both sides need `ACKPL 1`. On the receiver run `ACKPL 1`,
  `RXADDR 1 …`, `LISTEN 1`, then `WACK 1 414243`. On the sender run `ACKPL 1`,
  then `SEND …`; it replies `OK 414243`. Each `WACK` answers one incoming
  packet, so load the next one after every packet.
- **Constant carrier:** `startConstCarrier` changes auto-ack, retries and CRC
  internally. After `CARRIER 0`, send your settings again or reset the Arduino.
- **Scanning:** `SCAN` takes about 30 ms per pass, so `SCAN 100` takes roughly
  3 seconds. The counts show how often each channel was busy; `scan` in the
  Python console draws them as a bar chart. `RPD` on its own only means
  something after the radio has been listening for a while.
- **FIFO codes:** expected to be 0 = has data, 1 = empty, 2 = full (3 =
  invalid), following `rf24_fifo_state_e`. Not yet checked against the docs.
- **`STATUS`:** `STATUS 1 1` means a genuine nRF24L01+; `STATUS 1 0` an older
  non-plus chip; `STATUS 0 …` means the Arduino can't talk to the radio
  (check wiring and power).
- **Left out on purpose:** `failureDetected` (only exists when RF24 is built
  with `FAILURE_HANDLING`), the fast-write functions (`writeFast`,
  `startFastWrite`, `txStandBy`, …, too timing-sensitive for one serial round
  trip per call), interrupt handling (`maskIRQ`, `whatHappened`; IRQ pin not
  wired, the sketch polls) and timing tweaks (`txDelay`, `csDelay`).

## Quick radio test (two nodes)

Same channel, data rate and CRC on both.

- Receiver: `RXADDR 1 E7E7E7E7E7`, `LISTEN 1`
- Sender: `TXADDR E7E7E7E7E7`, `SEND 48656C6C6F`

The sender replies `OK`, the receiver prints `RX 1 48656C6C6F` ("Hello").
