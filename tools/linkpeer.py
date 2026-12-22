#!/usr/bin/env python3
"""VIRTUAL_LINK peer: the device on the other end of the emulated link cable.

The emulator connects to this peer (`v200emu ... --link SOCKET`, or the server
command `link SOCKET`) and drives it in lockstep, see emulator/src/link.h.
Subclass LinkPeer and override the hooks to model a device
(esp32/mock/c3mock.py is one).

    python3 tools/linkpeer.py SOCKET          logging peer (prints traffic)

Time is in emulated CPU cycles (12 MHz). Hooks run when the calculator does
something; they change self.pulls (our wire pulls, bit 0 tip, bit 1 ring) or
queue bytes for the calculator's byte engine, now or later:
    self.at(t, fn)          run fn() at cycle t (fn may change pulls or send bytes)
    self.send_bytes(data)   deliver bytes to the byte engine with this reply
    self.send_at(t, data)   both of the above
"""
import heapq
import itertools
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
        self.now = 0
        self.received = bytearray()
        self.wire_log = []        # (t, calc_pulls)
        self.events = []          # heap of (t, seq, fn)
        self.seq = itertools.count()
        self.out = bytearray()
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
        """Calculator changed its pulls."""

    def on_tick(self, t):
        """A wake-up with no event due. Return bytes to send."""
        return b""

    # --- scheduling -----------------------------------------------------------
    def at(self, t, fn):
        with self.lock:
            heapq.heappush(self.events, (t, next(self.seq), fn))

    def send_bytes(self, data):
        self.out += data

    def send_at(self, t, data):
        data = bytes(data)
        self.at(t, lambda: self.send_bytes(data))

    def _run_due(self, t):
        while True:
            with self.lock:
                if not self.events or self.events[0][0] > t:
                    return
                _, _, fn = heapq.heappop(self.events)
            fn()

    def _next(self):
        with self.lock:
            return self.events[0][0] if self.events else -1

    # --- protocol -------------------------------------------------------------
    def _handle(self, line):
        parts = line.split()
        kind, t = parts[0], int(parts[1])
        self.now = t
        self.out = bytearray()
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
            self.out += self.on_byte(t, b)
        elif kind == "T":
            self.out += self.on_tick(t)
        self._run_due(t)
        if self.out and self.verbose:
            print(f"[{t / 12e6:9.4f} s] peer -> calc  {bytes(self.out).hex(' ').upper()}")
        return f"{self.pulls} {self._next()} {bytes(self.out).hex()}".rstrip() + "\n"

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
