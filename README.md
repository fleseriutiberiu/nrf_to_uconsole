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
| `Arduino_side/Arduino_side.ino` | Bridge sketch (RF24 by TMRh20, v1.6.x) |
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

### Testing by hand

To test it before writing any uConsole code, open the serial port by hand. Use
whatever port the Arduino shows up as, usually `/dev/ttyACM0` or `/dev/ttyUSB0`:

```bash
picocom -b 115200 --omap crlf --echo /dev/ttyACM0
```

You should see `READY`. Then try `DUMP`, `CH 76` and `PA 1`. If `DUMP` shows
sensible values, the Arduino is talking to the radio.

## Protocol

One command per line, one reply line per command (`DUMP` prints several).
A setting command without a value reads it back. Unknown or malformed
commands reply `ERR`. Payloads and addresses are hex, 1–32 bytes / 3–5 bytes.

Packets received while listening are pushed at any time as `RX <pipe> <hex>`.

Settings marked **(both ends)** must be the same on the sender and the
receiver, or packets won't get through.

### Settings

| Command | What it does | RF24 call | Reply |
|---|---|---|---|
| `CH [n]` | Picks the radio channel, 0–125. The frequency is 2400 + n MHz, so `CH 76` is 2476 MHz. Channels above about 100 are clear of most Wi-Fi. **(both ends)** | `setChannel` / `getChannel` | `CH n` |
| `PA [lvl] [lna]` | Sets transmit power: 0=MIN (−18 dBm), 1=LOW (−12), 2=HIGH (−6), 3=MAX (0 dBm) on a bare nRF24L01+. Lower power saves current and works better at close range. `lna` (default 1) is the chip's LNA gain bit. | `setPALevel` / `getPALevel` | `PA n` |
| `RATE [n]` | Sets the over-the-air speed: 0=1 Mbps, 1=2 Mbps, 2=250 kbps. Slower gives longer range. 250 kbps needs a "+" chip; otherwise the reply is `ERR`. **(both ends)** | `setDataRate` / `getDataRate` | `RATE n` or `ERR` |
| `RAD lvl rate [lna]` | Sets power and data rate in one command, with the same values as `PA` and `RATE`. | `setRadiation` | `OK` |
| `CRC [n]` | Sets the error check added to every packet: 0=off, 1=8-bit, 2=16-bit. Corrupted packets are dropped. 16-bit catches the most errors. **(both ends)** | `setCRCLength` / `disableCRC` | `CRC n` |
| `RETRY d c` | Sets how a send retries when no ack comes back: wait (d+1)×250 µs between tries, up to `c` retries (0–15 each). `RETRY 5 15` waits 1.5 ms, up to 15 times. Only used when `ACK` is on. | `setRetries` | `OK` |
| `ACK 0/1` · `ACK p 0/1` | Turns auto-acknowledge on or off, for all pipes or for one pipe `p`. With it on, the receiver confirms each packet, so `SEND` knows whether it arrived and retries if not. **(both ends)** | `setAutoAck` | `OK` |
| `DYN 0/1` | Dynamic payloads: each packet carries its own length (1–32 bytes). With it off, every packet is exactly `SIZE` bytes. **(both ends)** | `enable/disableDynamicPayloads` | `OK` |
| `SIZE [n]` | Fixed packet length (1–32 bytes), used when `DYN` is off. Shorter data is padded. **(both ends)** | `setPayloadSize` / `getPayloadSize` | `SIZE n` |
| `AW n` | Address length in bytes (3–5). 5 gives the fewest false matches from noise. **(both ends)** | `setAddressWidth` | `OK` |

### Addresses and pipes

A receiver can listen on up to 6 addresses at once, called pipes 0–5. A sender
has one target address.

| Command | What it does | RF24 call | Reply |
|---|---|---|---|
| `TXADDR hex` | Sets the address that `SEND` sends to. It must match an `RXADDR` on the receiver. Example: `TXADDR E7E7E7E7E7`. | `stopListening(txAddress)` | `OK` |
| `RXADDR p hex` | Opens pipe `p` (0–5) to receive packets sent to this address. Use pipe 1 and up: pipe 0 is used for acks when this node sends. Pipes 2–5 share all but the first byte with pipe 1, so only the first byte of their address can differ. | `openReadingPipe` | `OK` |
| `CLOSE p` | Stops receiving on pipe `p`. | `closeReadingPipe` | `OK` |
| `LISTEN 0/1` | `1` puts the radio in receive mode. Packets then appear as `RX <pipe> <hex>` lines. `0` returns it to transmit standby. `SEND` works in either mode, because it switches over by itself and back. | `startListening` / `stopListening` | `OK` |

Address bytes go out least significant first; use the same hex on both ends.

### Sending, acks

| Command | What it does | RF24 call | Reply |
|---|---|---|---|
| `SEND hex` | Sends a packet of up to 32 bytes, given in hex. `SEND 48656C6C6F` sends "Hello". With `ACK` on, `OK` means the receiver confirmed it, `FAIL` means no confirmation after all retries, and `OK <ackhex>` also returns data the receiver attached to its ack. With `ACK` off, `OK` only means it was transmitted. | `write` | `OK`, `OK <ackhex>` or `FAIL` |
| `SENDNA hex` | Like `SEND`, but asks the receiver not to ack this one packet, even with `ACK` on. It's faster, but there's no delivery check. Needs `DYNACK` first. | `write(buf, len, true)` | `OK` / `FAIL` |
| `DYNACK` | Allows `SENDNA` to skip acks packet by packet. Run it once on the sender. | `enableDynamicAck` | `OK` |
| `ACKPL 0/1` | Ack payloads: lets the receiver attach up to 32 bytes of its own data to each ack, a cheap way to reply. It also turns on dynamic payloads. **(both ends)** | `enableAckPayload` / `disableAckPayload` | `OK` |
| `WACK p hex` | On the receiver: queues data to attach to the next ack on pipe `p`. Each queued payload answers one incoming packet, so queue the next one after every packet. | `writeAckPayload` | `OK` / `FAIL` |
| `ARC` | How many retries the last `SEND` needed. 0 means it worked first time. Often high means a weak or busy link. | `getARC` | `ARC n` |

### Power and diagnostics

| Command | What it does | RF24 call | Reply |
|---|---|---|---|
| `POWER 0/1` | `0` puts the radio to sleep, using almost no current, with settings kept. `1` wakes it. | `powerDown` / `powerUp` | `OK` |
| `RPD` | Checks whether a signal stronger than about −64 dBm is on the current channel right now. Use it while listening: `CH 45`, `LISTEN 1`, `RPD`. Take several readings, since Wi-Fi and Bluetooth come in bursts. | `testRPD` | `RPD 0/1` |
| `SCAN n` | Checks all 126 channels `n` times each (about 30 ms per pass) and replies with how many times each channel was busy. It shows where Wi-Fi and other traffic are, so you can pick a quiet channel. The channel and mode are restored afterwards. | `testRPD` on every channel | `SCAN c0 … c125` |
| `CARRIER lvl ch` · `CARRIER 0` | Transmits a constant, unmodulated test tone at power `lvl` (0–3) on channel `ch`, for example `CARRIER 3 45` for 2445 MHz at full power. Use it to measure range or check an antenna. `CARRIER 0` stops it; send your settings again afterwards (see Usage notes). | `startConstCarrier` / `stopConstCarrier` | `OK` |
| `STATUS` | Health check. `conn` = 1 if the Arduino can talk to the radio over SPI. `pvar` = 1 if it is an nRF24L01**+**, which is needed for 250 kbps. | `isChipConnected`, `isPVariant` | `STATUS conn pvar` |
| `FLUSH TX` · `FLUSH RX` | Throws away packets waiting in the radio's send or receive buffer. Useful after errors or when switching tests. | `flush_tx` / `flush_rx` | `OK` |
| `FIFO` | Shows the radio's buffers, which hold 3 packets each way: `tx` and `rx` states (0 = has data, 1 = empty, 2 = full) and whether the receive buffer is full. | `isFifo(true)`, `isFifo(false)`, `rxFifoFull` | `FIFO tx rx full` |
| `DUMP` | Prints every radio setting in readable form. It's the quickest way to check that a command took effect. | `printPrettyDetails` | several lines |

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
