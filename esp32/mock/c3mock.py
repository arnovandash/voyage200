#!/usr/bin/env python3
"""ESP32-C3 companion mock: the device at the other end of the emulated link.

Speaks V2L (docs/link-protocol.md) at the wire level (TI's 4-step bit
handshake on tip/ring) or at the byte level when the calculator uses its
link hardware. An "SD card" is a host directory.

    python3 esp32/mock/c3mock.py SOCKET [--sd DIR] [--latency MIN_US MAX_US] [-v]

then start the emulator with `--link SOCKET` (or the server command `link SOCKET`).

--latency makes every wire reaction of the mock wait a random time in that
range (seeded, so runs repeat), to model a C3 busy with Wi-Fi.
"""
import argparse
import os
import random
import re
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from linkpeer import LinkPeer  # noqa: E402

CPU_HZ = 12_000_000
MAX_PAYLOAD = 1024
TURNAROUND = 600            # 50 us: wait after the request before the first response bit
BIT_TIMEOUT = 600_000       # 50 ms: give up on an unacknowledged bit
TIP, RING = 1, 2
NAME_RE = re.compile(rb"[A-Za-z0-9_\-][A-Za-z0-9_.\-]{0,31}")   # no paths, no hidden files


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def response(status, payload=b""):
    body = bytes([status]) + struct.pack(">H", len(payload)) + payload
    return b"\x76" + body + struct.pack(">H", crc16(body))


class C3Mock(LinkPeer):
    def __init__(self, path, sd_dir, latency_us=(0, 0), seed=1, verbose=False):
        super().__init__(path, verbose)
        self.sd = sd_dir
        self.lat = (int(latency_us[0] * CPU_HZ / 1e6), int(latency_us[1] * CPU_HZ / 1e6))
        self.rng = random.Random(seed)
        self.inbuf = bytearray()
        self.requests = []          # (cmd, mode) log
        # wire level state
        self.state = "rx_idle"
        self.bits = 0
        self.nbits = 0
        self.tx_bits = []
        self.tx_expect = 0

    # --- timing ---------------------------------------------------------------
    def later(self, fn):
        lo, hi = self.lat
        d = self.rng.randint(lo, hi) if hi else 0
        if d == 0:
            fn()
        else:
            self.at(self.now + d, fn)

    def set_pulls(self, p):
        self.later(lambda: setattr(self, "pulls", p))

    # --- packet layer -----------------------------------------------------------
    def feed(self, b, mode):
        """One byte from the calculator. Returns a response when a request is complete."""
        self.inbuf.append(b)
        while self.inbuf and self.inbuf[0] != 0x56:
            del self.inbuf[0]                       # resynchronise on the magic byte
        if len(self.inbuf) < 4:
            return None
        n = struct.unpack(">H", self.inbuf[2:4])[0]
        if n > MAX_PAYLOAD:
            self.inbuf.clear()
            return response(3, b"payload too long")
        if len(self.inbuf) < 4 + n + 2:
            return None
        body = bytes(self.inbuf[1:4 + n])
        crc = struct.unpack(">H", self.inbuf[4 + n:6 + n])[0]
        self.inbuf.clear()
        if crc16(body) != crc:
            return response(2, b"bad crc")
        cmd, payload = body[0], body[3:]
        self.requests.append((cmd, mode))
        return self.handle(cmd, payload)

    def handle(self, cmd, p):
        if cmd == 0x01:
            return response(0, p)
        if cmd == 0x02:
            return response(0, b"esp32-c3 mock 0.2 (emulator)")
        if cmd == 0x10:
            lines = []
            for name in sorted(os.listdir(self.sd)):
                path = os.path.join(self.sd, name)
                if os.path.isfile(path) and not name.startswith("."):
                    lines.append(f"{name} {os.path.getsize(path)}\n")
            return response(0, "".join(lines).encode()[:MAX_PAYLOAD])
        if cmd == 0x11:
            if len(p) < 7:
                return response(3, b"READ needs offset, length, name")
            off, n = struct.unpack(">IH", p[:6])
            path = self.file(p[6:])
            if path is None:
                return response(3, b"bad file name")
            if not os.path.isfile(path):
                return response(4, b"no such file")
            with open(path, "rb") as f:
                f.seek(off)
                return response(0, f.read(min(n, MAX_PAYLOAD)))
        if cmd == 0x12:
            if len(p) < 6 or len(p) < 5 + p[4]:
                return response(3, b"WRITE needs offset, name length, name")
            off, nl = struct.unpack(">IB", p[:5])
            path = self.file(p[5:5 + nl])
            if path is None:
                return response(3, b"bad file name")
            data = p[5 + nl:]
            size = os.path.getsize(path) if os.path.isfile(path) else 0
            if off not in (0, size):
                return response(3, b"WRITE offset must be 0 or the file size")
            with open(path, "wb" if off == 0 else "ab") as f:
                f.write(data)
            return response(0, struct.pack(">I", off + len(data)))
        if cmd == 0x13:
            path = self.file(p)
            if path is None:
                return response(3, b"bad file name")
            if not os.path.isfile(path):
                return response(4, b"no such file")
            os.remove(path)
            return response(0)
        return response(1, b"unknown command")

    def file(self, name):
        """Path of a file on the card, or None if the name is not allowed."""
        if not NAME_RE.fullmatch(name):
            return None
        return os.path.join(self.sd, name.decode("ascii"))

    # --- byte engine mode -------------------------------------------------------
    def on_byte(self, t, b):
        r = self.feed(b, "engine")
        return r or b""

    # --- wire mode: TI 4-step handshake ---------------------------------------
    def on_wires(self, t, calc):
        if self.state == "rx_idle":
            if calc in (TIP, RING):
                bit = 1 if calc == RING else 0
                self.bits |= bit << self.nbits
                self.nbits += 1
                self.set_pulls(RING if calc == TIP else TIP)     # acknowledge on the other line
                self.state = "rx_acked"
        elif self.state == "rx_acked":
            if calc == 0:                                        # sender released
                self.set_pulls(0)
                self.state = "rx_idle"
                if self.nbits == 8:
                    b, self.bits, self.nbits = self.bits, 0, 0
                    r = self.feed(b, "wire")
                    if r:
                        self.tx_bits = [(byte >> i) & 1 for byte in r for i in range(8)]
                        self.state = "tx_wait"
                        self.at(self.now + TURNAROUND, lambda: self.later(self.tx_next))
        elif self.state == "tx_sent":
            if calc == self.tx_expect:                          # receiver acknowledged
                self.set_pulls(0)
                self.state = "tx_released"
        elif self.state == "tx_released":
            if calc == 0:                                        # receiver released
                self.state = "tx_wait"
                self.later(self.tx_next)

    def tx_next(self):
        if not self.tx_bits:
            self.state = "rx_idle"
            return
        bit = self.tx_bits.pop(0)
        self.pulls = RING if bit else TIP
        self.tx_expect = TIP if bit else RING
        self.state = "tx_sent"
        self.tx_gen = getattr(self, "tx_gen", 0) + 1
        gen = self.tx_gen
        self.at(self.now + BIT_TIMEOUT, lambda: self.tx_timeout(gen))

    def tx_timeout(self, gen):
        if self.state == "tx_sent" and gen == self.tx_gen:     # never acknowledged
            self.pulls = 0
            self.tx_bits = []
            self.state = "rx_idle"
            self.timeouts = getattr(self, "timeouts", 0) + 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("socket")
    ap.add_argument("--sd", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "sd"))
    ap.add_argument("--latency", nargs=2, type=float, default=(0, 0), metavar=("MIN_US", "MAX_US"))
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args(argv[1:])
    mock = C3Mock(a.socket, a.sd, tuple(a.latency), verbose=a.verbose)
    print(f"c3mock: SD card {a.sd}, waiting on {a.socket}")
    mock.serve_one()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
