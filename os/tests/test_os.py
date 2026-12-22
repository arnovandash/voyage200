#!/usr/bin/env python3
"""v200os tests in the emulator, through its control server.

    python3 os/tests/test_os.py        (after `make -C os` and the emulator build)

The console keeps its text in RAM (console_text, 16 rows x 40 columns); the
tests find it with m68k-elf-nm and read the screen as text.
"""
import os
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from v200ctl import V200  # noqa: E402

EMU = os.path.join(ROOT, "build/emu/v200emu")
ELF = os.path.join(ROOT, "build/os/v200os.elf")
V2U = os.path.join(ROOT, "build/os/v200os.v2u")

failures = 0


def check(name, cond, detail=""):
    global failures
    print(("PASS " if cond else "FAIL ") + name + (f"\n     {detail}" if detail and not cond else ""))
    if not cond:
        failures += 1


def symbol(name):
    out = subprocess.run(["m68k-elf-nm", ELF], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == name:
            return int(parts[0], 16)
    raise KeyError(name)


CON = symbol("console_text")


def screen(emu):
    raw = emu.read(CON, 16 * 40)
    return [raw[r * 40:(r + 1) * 40].decode("ascii", "replace").rstrip() for r in range(16)]


def last_lines(emu, n):
    rows = [r for r in screen(emu) if r]
    return rows[-n:]


def enter(emu, text):
    emu.cmd(f"type {text}")
    emu.cmd("press ENTER")
    emu.cmd("wait 0.2")


sock = os.path.join(tempfile.mkdtemp(prefix="v200os"), "s")
proc = subprocess.Popen([EMU, V2U, "--serve", sock], stdout=subprocess.DEVNULL)
for _ in range(100):
    if os.path.exists(sock):
        break
    time.sleep(0.02)
emu = V200(sock)

emu.cmd("run 1")
s = screen(emu)
check("boots to its banner", s[0].startswith("v200os 0.1 for the TI Voyage 200"), s[0])
check("shows a prompt", s[2] == ">", s[2])
st = emu.cmd("status")
check("screen on, not crashed, Protection locked again", st["lcd_on"] and not st["crashed"] and st["protection"], str(st))

enter(emu, "mem 212088 8")
check("mem dumps the vector table (SSP $40000, PC $212188)",
      last_lines(emu, 2)[0] == "212088: 00 04 00 00 00 21 21 88", str(last_lines(emu, 3)))

enter(emu, "Hi")
check("SHIFT gives capitals", last_lines(emu, 2)[0] == "Hi: unknown (try help)", str(last_lines(emu, 2)))

emu.cmd("type abc")
emu.cmd("press BACKSPACE")
enter(emu, "d")
check("BACKSPACE edits the line", last_lines(emu, 2)[0] == "abd: unknown (try help)", str(last_lines(emu, 2)))

emu.cmd("press 2ND Q")
emu.cmd("press ENTER")
emu.cmd("wait 0.2")
check("2ND layer (2ND+Q = ?)", last_lines(emu, 2)[0] == "?: unknown (try help)", str(last_lines(emu, 2)))

emu.cmd("type uptime")
t0 = emu.cmd("status")["seconds"]
emu.cmd("press ENTER")
emu.cmd("wait 0.2")
up = last_lines(emu, 2)[0]
try:
    secs = float(up.split()[1])
except (IndexError, ValueError):
    secs = -1
check("uptime follows emulated time (256 Hz tick)", abs(secs - t0) < 0.3, f"{up} vs {t0:.2f} s")

for _ in range(20):
    enter(emu, "help")
s = screen(emu)
check("console scrolls", s[-1] == ">" and s[-2].startswith("mem ADDR"), str(s[-3:]))

enter(emu, "about")
about = last_lines(emu, 4)
check("about fits in 40 columns (no wrap)", about[1].startswith("code $212088-$") and about[2].startswith("data $005C00-"), str(about))

enter(emu, "off")
emu.cmd("wait 1")
st = emu.cmd("status")
check("off: CPU asleep, screen off", st["sleeping"] and not st["lcd_on"], str(st))
emu.cmd("on")
emu.cmd("wait 0.3")
st = emu.cmd("status")
check("ON wakes it, screen back on", not st["sleeping"] and st["lcd_on"] and last_lines(emu, 2)[0] == "awake",
      str(last_lines(emu, 3)))

emu.cmd("write 6000 4AFC")      # ILLEGAL instruction in RAM
emu.cmd("exec 6000")
emu.cmd("run 0.1")
s = screen(emu)
check("exceptions show the crash screen", s[0] == "*** CRASH: illegal instruction" and "PC $006000" in s[1], str(s[:3]))

emu.cmd("shot " + os.path.join(ROOT, "build/os/test-last.png"))
emu.cmd("quit")
proc.wait(timeout=5)
print(f"\n{failures} failure(s)")
sys.exit(1 if failures else 0)
