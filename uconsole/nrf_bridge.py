#!/usr/bin/env python3
"""uConsole side of the Arduino <-> nRF24L01 serial bridge.

Use it as a library:

    from nrf_bridge import NRFBridge
    with NRFBridge("/dev/ttyUSB0") as nrf:
        nrf.channel(76)
        print(nrf.send(b"Hello"))

or run it as an interactive console:

    python3 nrf_bridge.py [-p /dev/ttyUSB0]

Received packets ("RX <pipe> <hex>") arrive at any time, so a reader thread
keeps them apart from command replies.
"""

import argparse
import queue
import sys
import threading
import time

import serial  # pyserial: sudo apt install python3-serial

# Values for the numeric settings, as the sketch / RF24 use them.
PA_LEVELS = {"min": 0, "low": 1, "high": 2, "max": 3}
DATA_RATES = {"1m": 0, "2m": 1, "250k": 2}
CRC_LENGTHS = {"off": 0, "8": 1, "16": 2}


class BridgeError(RuntimeError):
    pass


class NRFBridge:
    def __init__(self, port="/dev/ttyUSB0", baud=115200, timeout=2.0, on_rx=None):
        self.timeout = timeout
        self.on_rx = on_rx            # optional callback(pipe:int, data:bytes)
        self.rx = queue.Queue()       # received packets, if no callback is set
        self._replies = queue.Queue()
        self._lock = threading.Lock()
        self._ser = serial.Serial(port, baud, timeout=0.1)
        self._running = True
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()
        self._wait_ready()

    # ---- plumbing -------------------------------------------------------

    def _read_loop(self):
        buf = b""
        while self._running:
            try:
                buf += self._ser.read(256)
            except serial.SerialException:
                break
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                line = raw.decode(errors="replace").strip()
                if not line:
                    continue
                if line.startswith("RX "):
                    self._handle_rx(line)
                else:
                    self._replies.put(line)

    def _handle_rx(self, line):
        parts = line.split()
        if len(parts) < 3:
            return
        pipe, data = int(parts[1]), bytes.fromhex(parts[2])
        if self.on_rx:
            self.on_rx(pipe, data)
        else:
            self.rx.put((pipe, data))

    def _wait_ready(self):
        # Opening the port resets most Arduinos; wait for READY.
        deadline = time.time() + 5
        while time.time() < deadline:
            try:
                line = self._replies.get(timeout=0.5)
            except queue.Empty:
                continue
            if line == "READY":
                return
            if line.startswith("ERR"):
                raise BridgeError(line)
        # No READY seen (board didn't reset); check it answers anyway.
        self.command("STATUS")

    def close(self):
        self._running = False
        self._reader.join(timeout=1)
        self._ser.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def command(self, cmd, timeout=None):
        """Send one command line and return its one-line reply."""
        with self._lock:
            while not self._replies.empty():          # drop stale lines
                self._replies.get_nowait()
            self._ser.write((cmd.strip() + "\n").encode())
            try:
                reply = self._replies.get(timeout=timeout or self.timeout)
            except queue.Empty:
                raise BridgeError(f"no reply to {cmd!r}")
        if reply == "ERR" or reply.startswith("ERR "):
            raise BridgeError(f"{cmd!r} -> {reply}")
        return reply

    def _value(self, cmd):
        return int(self.command(cmd).split()[1])

    def _ok(self, cmd):
        reply = self.command(cmd)
        if reply != "OK":
            raise BridgeError(f"{cmd!r} -> {reply}")

    @staticmethod
    def _hex(data):
        if isinstance(data, str):
            data = data.encode()
        if not 0 < len(data) <= 32:
            raise ValueError("payload must be 1-32 bytes")
        return bytes(data).hex().upper()

    @staticmethod
    def _lookup(table, value):
        return table[value.lower()] if isinstance(value, str) else int(value)

    # ---- settings (pass None to just read) ------------------------------

    def channel(self, ch=None):
        return self._value("CH" if ch is None else f"CH {int(ch)}")

    def pa_level(self, level=None, lna=True):
        if level is None:
            return self._value("PA")
        return self._value(f"PA {self._lookup(PA_LEVELS, level)} {int(lna)}")

    def data_rate(self, rate=None):
        if rate is None:
            return self._value("RATE")
        return self._value(f"RATE {self._lookup(DATA_RATES, rate)}")

    def radiation(self, level, rate, lna=True):
        self._ok(f"RAD {self._lookup(PA_LEVELS, level)} {self._lookup(DATA_RATES, rate)} {int(lna)}")

    def crc(self, length=None):
        if length is None:
            return self._value("CRC")
        # accepts "off"/"8"/"16" or the bit counts 0/8/16
        return self._value(f"CRC {CRC_LENGTHS[str(length).lower()] if str(length) != '0' else 0}")

    def retries(self, delay, count):
        self._ok(f"RETRY {int(delay)} {int(count)}")

    def auto_ack(self, enable, pipe=None):
        self._ok(f"ACK {int(enable)}" if pipe is None else f"ACK {int(pipe)} {int(enable)}")

    def dynamic_payloads(self, enable):
        self._ok(f"DYN {int(enable)}")

    def payload_size(self, size=None):
        return self._value("SIZE" if size is None else f"SIZE {int(size)}")

    def address_width(self, width):
        self._ok(f"AW {int(width)}")

    # ---- addresses / pipes ----------------------------------------------

    def tx_address(self, addr):
        self._ok(f"TXADDR {self._addr(addr)}")

    def rx_address(self, pipe, addr):
        self._ok(f"RXADDR {int(pipe)} {self._addr(addr)}")

    def close_pipe(self, pipe):
        self._ok(f"CLOSE {int(pipe)}")

    def listen(self, enable=True):
        self._ok(f"LISTEN {int(enable)}")

    @staticmethod
    def _addr(addr):
        if isinstance(addr, (bytes, bytearray)):
            return bytes(addr).hex().upper()
        return str(addr).upper()

    # ---- ack payloads / no-ack --------------------------------------------

    def ack_payloads(self, enable):
        self._ok(f"ACKPL {int(enable)}")

    def write_ack_payload(self, pipe, data):
        return self.command(f"WACK {int(pipe)} {self._hex(data)}") == "OK"

    def enable_dynamic_ack(self):
        self._ok("DYNACK")

    # ---- sending --------------------------------------------------------

    def send(self, data, no_ack=False):
        """Send a packet. Returns (ok, ack_payload_or_None)."""
        reply = self.command(f"{'SENDNA' if no_ack else 'SEND'} {self._hex(data)}")
        if reply == "FAIL":
            return False, None
        parts = reply.split()
        return True, bytes.fromhex(parts[1]) if len(parts) > 1 else None

    def arc(self):
        return self._value("ARC")

    # ---- power / diagnostics ----------------------------------------------

    def power(self, on):
        self._ok(f"POWER {int(on)}")

    def rpd(self):
        return bool(self._value("RPD"))

    def scan(self, passes=10):
        """Return 126 per-channel hit counts."""
        reply = self.command(f"SCAN {int(passes)}", timeout=5 + passes * 0.05)
        return [int(x) for x in reply.split()[1:]]

    def carrier(self, level=None, channel=None):
        """carrier("max", 40) starts a constant carrier; carrier() stops it."""
        if level is None:
            self._ok("CARRIER 0")
        else:
            self._ok(f"CARRIER {self._lookup(PA_LEVELS, level)} {int(channel)}")

    def status(self):
        _, conn, pvar = self.command("STATUS").split()
        return {"connected": conn == "1", "p_variant": pvar == "1"}

    def flush(self, which="rx"):
        self._ok(f"FLUSH {which.upper()}")

    def fifo(self):
        _, tx, rx, full = self.command("FIFO").split()
        return {"tx": int(tx), "rx": int(rx), "rx_full": full == "1"}

    def dump(self):
        """Print the radio's register summary (multi-line, read until quiet)."""
        with self._lock:
            while not self._replies.empty():
                self._replies.get_nowait()
            self._ser.write(b"DUMP\n")
            lines = []
            while True:
                try:
                    lines.append(self._replies.get(timeout=0.5))
                except queue.Empty:
                    return "\n".join(lines)


# ---- interactive console ----------------------------------------------------

def print_scan(counts):
    peak = max(counts) or 1
    for ch, n in enumerate(counts):
        bar = "#" * round(n * 40 / peak)
        print(f"{ch:3d} {2400 + ch} MHz |{bar:<40}| {n}")


HELP = """Type raw bridge commands (CH 76, SEND 48656C6C6F, DUMP, ...) or:
  scan [passes]   bar chart of busy channels
  rx              show received packets as they arrive (Ctrl+C to stop)
  help, quit"""


def console(port):
    with NRFBridge(port) as nrf:
        print(f"Connected to {port}. {nrf.status()}")
        print(HELP)
        while True:
            try:
                line = input("nrf> ").strip()
            except (EOFError, KeyboardInterrupt):
                print()
                break
            if not line:
                continue
            word = line.split()[0].lower()
            try:
                if word in ("quit", "exit"):
                    break
                elif word == "help":
                    print(HELP)
                elif word == "scan":
                    parts = line.split()
                    print_scan(nrf.scan(int(parts[1]) if len(parts) > 1 else 10))
                elif word == "rx":
                    print("Waiting for packets, Ctrl+C to stop.")
                    try:
                        while True:
                            pipe, data = nrf.rx.get()
                            text = data.decode(errors="replace")
                            print(f"pipe {pipe}: {data.hex().upper()}  {text!r}")
                    except KeyboardInterrupt:
                        print()
                elif word == "dump":
                    print(nrf.dump())
                else:
                    print(nrf.command(line))
            except (BridgeError, ValueError) as e:
                print(e)
            # Show packets that arrived while doing something else.
            while not nrf.rx.empty():
                pipe, data = nrf.rx.get_nowait()
                print(f"RX pipe {pipe}: {data.hex().upper()}")


def main():
    ap = argparse.ArgumentParser(description="nRF24 bridge console")
    ap.add_argument("-p", "--port", default="/dev/ttyUSB0")
    args = ap.parse_args()
    try:
        console(args.port)
    except (serial.SerialException, BridgeError) as e:
        sys.exit(f"error: {e}")


if __name__ == "__main__":
    main()
