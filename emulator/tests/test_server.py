#!/usr/bin/env python3
"""Regression tests for v200emu through its control server.

    python3 emulator/tests/test_server.py [path/to/v200emu] [flash.rom]

Starts its own server on a temporary socket. Needs the AMS 3.10 image
(resources/mame_rom/voyage200v310.rom, not in git) and PedroM
(resources/pedrom/pedrom/PedroM-v2.9xu, extracted from pedrom.zip).
"""
import os
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from v200ctl import V200  # noqa: E402

EMU = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build/emu/v200emu")
ROM = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "resources/mame_rom/voyage200v310.rom")
PEDROM = os.path.join(ROOT, "resources/pedrom/pedrom/PedroM-v2.9xu")
FRAME_CYCLES = 12_000_000 // 90

failures = 0


def check(name, cond, detail=""):
    global failures
    print(("PASS " if cond else "FAIL ") + name + (f"  ({detail})" if detail and not cond else ""))
    if not cond:
        failures += 1


def start(image):
    sock = os.path.join(tempfile.mkdtemp(prefix="v200"), "s")
    proc = subprocess.Popen([EMU, image, "--serve", sock], stdout=subprocess.DEVNULL)
    for _ in range(100):
        if os.path.exists(sock):
            break
        time.sleep(0.02)
    return proc, V200(sock)


def stop(proc, emu):
    emu.cmd("quit")
    emu.sock.close()
    proc.wait(timeout=5)


# --- AMS: boot, Home screen arithmetic ----------------------------------------
proc, emu = start(ROM)
emu.cmd("run 30")
emu.cmd("press ENTER")
emu.cmd("type 6*7")
emu.cmd("press ENTER")
emu.cmd("wait 2")
px = emu.screen()
check("AMS boots and the Home screen has content", sum(map(sum, px)) > 500)
check("status reports LCD on", emu.cmd("status")["lcd_on"])

# --- LOAD_EXEC: hand-assembled program fills the display window ---------------
#   0000  41F9 0000 4C00   lea     $4C00,a0
#   0006  303C 03BF        move.w  #959,d0          ; 960 longs = 3840 bytes
#   000A  20FC F0F0 F0F0   loop: move.l #$F0F0F0F0,(a0)+
#   0010  51C8 FFF8        dbra    d0,loop
#   0014  60FE             bra     *
prog = bytes.fromhex("41F900004C00303C03BF20FCF0F0F0F051C8FFF860FE")
path = os.path.join(tempfile.mkdtemp(), "fill.bin")
open(path, "wb").write(prog)
emu.cmd(f"load 5E00 {path}")
emu.cmd("exec 5E00")
emu.cmd("run 0.05")
check("program ends in its bra * loop", emu.cmd("status")["pc"] == "005E14")
px = emu.screen()
row = px[64]
check("display shows the F0F0 stripes", row[:16] == [1, 1, 1, 1, 0, 0, 0, 0] * 2, str(row[:16]))
check("whole display filled", all(px[y][x] == (1 if x % 8 < 4 else 0) for y in range(128) for x in range(240)))

# --- Grayscale: flip planes per LCD frame, 2 of 3 frames black ------------------
full = "FF" * 3840
empty = "00" * 3840
for f in range(24):
    emu.cmd(f"write 4C00 {full if f % 3 != 2 else empty}")
    emu.cmd(f"cycles {FRAME_CYCLES}")
g = emu.screen(gray=True)
shades = {v for r in g for v in r}
check("2-of-3 plane flipping averages to shade 8/12", shades == {8}, str(sorted(shades)))
stop(proc, emu)

# --- PedroM from its .9xu OS file ----------------------------------------------
if os.path.exists(PEDROM):
    proc, emu = start(PEDROM)
    emu.cmd("run 20")
    top = emu.screen()[:8]
    check("PedroM boots and prints its banner", sum(map(sum, top)) > 100)
    emu.cmd("type 1+1")
    emu.cmd("press ENTER")
    emu.cmd("wait 2")
    check("PedroM accepts keyboard input", sum(map(sum, emu.screen())) > sum(map(sum, top)))
    stop(proc, emu)
else:
    print("SKIP PedroM (extract resources/pedrom/pedrom.zip)")

print(f"\n{failures} failure(s)")
sys.exit(1 if failures else 0)
