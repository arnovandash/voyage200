#!/usr/bin/env python3
"""Client for the v200emu control server (emulator/src/server.h).

Command line:
    v200ctl.py SOCKET "cmd" ["cmd" ...]     send commands, print JSON replies
    v200ctl.py SOCKET --ascii [gray]         print the LCD as text
    v200ctl.py SOCKET -                      read commands from stdin

Library:
    from v200ctl import V200
    with V200("build/v200.sock") as emu:
        emu.cmd("run 30")
        emu.cmd("press ENTER")
        print(emu.ascii())
"""
import base64
import json
import socket
import sys


class V200:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(path)
        self.buf = b""

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.sock.close()

    def cmd(self, line, check=True):
        self.sock.sendall(line.encode() + b"\n")
        while b"\n" not in self.buf:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("server closed the connection")
            self.buf += chunk
        reply, self.buf = self.buf.split(b"\n", 1)
        r = json.loads(reply)
        if check and not r.get("ok"):
            raise RuntimeError(f"{line!r}: {r.get('error')}")
        return r

    def screen(self, gray=False):
        """Return rows of pixel values: 0/1, or 0..max for gray."""
        r = self.cmd("screen gray" if gray else "screen")
        data = base64.b64decode(r["data"])
        w, h = r["w"], r["h"]
        if gray:
            return [list(data[y * w:(y + 1) * w]) for y in range(h)]
        return [[(data[y * 30 + x // 8] >> (7 - x % 8)) & 1 for x in range(w)] for y in range(h)]

    def ascii(self, gray=False, step=2):
        """Text rendering, 2x2 pixels per character (shades: ' .:#')."""
        px = self.screen(gray)
        top = 12 if gray else 1
        out = []
        for y in range(0, len(px), step * 2):
            row = ""
            for x in range(0, len(px[0]), step):
                cells = [px[yy][xx] for yy in range(y, min(y + step * 2, len(px)))
                         for xx in range(x, min(x + step, len(px[0])))]
                v = sum(cells) / (len(cells) * top)
                row += " .:#"[min(3, int(v * 4))]
            out.append(row.rstrip())
        return "\n".join(out)

    def read(self, addr, length):
        return bytes.fromhex(self.cmd(f"read {addr:X} {length}")["data"])

    def regs(self):
        return self.cmd("regs")


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    with V200(argv[1]) as emu:
        if argv[2] == "--ascii":
            print(emu.ascii(gray=len(argv) > 3 and argv[3] == "gray"))
            return 0
        lines = sys.stdin.read().splitlines() if argv[2] == "-" else argv[2:]
        for line in lines:
            if line.strip():
                print(json.dumps(emu.cmd(line, check=False)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
