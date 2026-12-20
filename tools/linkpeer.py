#!/usr/bin/env python3
"""VIRTUAL_LINK peer: the device on the other end of the emulated link cable.

The emulator connects to this peer (`v200emu ... --link SOCKET`, or the server
command `link SOCKET`) and drives it in lockstep, see emulator/src/link.h.
Subclass LinkPeer and override the hooks to model a device (the ESP32
backpack mock will be one).

    python3 tools/linkpeer.py SOCKET          logging peer (prints traffic)

Library:
    peer = LinkPeer("build/link.sock"); peer.start()   # runs in a thread
    peer.send_at(t, b"\\x08\\x68\\x00\\x00")            # bytes at cycle t
"""
import os
import socket
import sys
import threading


class LinkPeer:
    def __init__(self, path, verbose=False):
        self.path = path
        self.verbose = verbose
        self.pulls = 0            # our wire pulls (bit 0 D0/tip, bit 1 D1/ring)
        self.calc_pulls = 0
        self.received = bytearray()
        self.wire_log = []        # (t, calc_pulls)
        self.scheduled = []       # [(t, bytes)]
        self.lock = threading.Lock()
        self.connected = threading.Event()
        if os.path.exists(path):
            os.unlink(path)
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(path)
        self.srv.listen(1)

    # --- hooks for subclasses -------------------------------------------------
    def on_byte(self, t, b):
        """Calculator's byte engine sent b. Return bytes to send back (or b"")."""
        return b""

    def on_wires(self, t, calc_pulls):
        """Calculator changed its pulls. Set self.pulls to answer."""

    def on_tick(self, t):
        """A wake-up we asked for. Return bytes to send."""
        return b""

    # --- scheduling -----------------------------------------------------------
    def send_at(self, t, data):
        with self.lock:
            self.scheduled.append((t, bytes(data)))
            self.scheduled.sort()

    def _next(self):
        with self.lock:
            return self.scheduled[0][0] if self.scheduled else -1

    def _due(self, t):
        out = b""
        with self.lock:
            while self.scheduled and self.scheduled[0][0] <= t:
                out += self.scheduled.pop(0)[1]
        return out

    # --- protocol -------------------------------------------------------------
    def _handle(self, line):
        parts = line.split()
        kind, t = parts[0], int(parts[1])
        out = b""
        if kind == "H":
            self.calc_pulls = int(parts[2])
        elif kind == "W":
            self.calc_pulls = int(parts[2])
            self.wire_log.append((t, self.calc_pulls))
            self.on_wires(t, self.calc_pulls)
        elif kind == "B":
            b = int(parts[2], 16)
            self.received.append(b)
            if self.verbose:
                print(f"[{t / 12e6:9.4f} s] calc -> peer  {b:02X}")
            out += self.on_byte(t, b)
        elif kind == "T":
            out += self.on_tick(t)
        out += self._due(t)
        if out and self.verbose:
            print(f"[{t / 12e6:9.4f} s] peer -> calc  {out.hex(' ').upper()}")
        return f"{self.pulls} {self._next()} {out.hex()}".rstrip() + "\n"

    def serve_one(self):
        conn, _ = self.srv.accept()
        self.connected.set()
        buf = b""
        with conn:
            while True:
                chunk = conn.recv(4096)
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    conn.sendall(self._handle(line.decode()).encode())

    def start(self):
        threading.Thread(target=self.serve_one, daemon=True).start()
        return self


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    peer = LinkPeer(argv[1], verbose=True)
    print(f"linkpeer: waiting on {argv[1]}")
    peer.serve_one()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
