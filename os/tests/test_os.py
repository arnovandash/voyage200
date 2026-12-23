#!/usr/bin/env python3
"""v200os tests in the emulator, through its control server.

    python3 os/tests/test_os.py        (after `make -C os` and the emulator build)

The console keeps its text in RAM (console_text, 16 rows x 40 columns); the
tests find it with m68k-elf-nm and read the screen as text.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from v200ctl import V200  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, "esp32/mock"))
from c3mock import C3Mock  # noqa: E402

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
check("boots to its banner", s[0].startswith("v200os ") and s[0].endswith("for the TI Voyage 200"), s[0])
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
check("console scrolls", s[-1] == ">" and s[-2] == "run NAME [ARG]", str(s[-3:]))

enter(emu, "about")
about = last_lines(emu, 5)
check("about fits in 40 columns (no wrap)", about[1].startswith("code $212088-$") and about[2].startswith("data $005C00-")
      and about[3].startswith("programs $") and about[3].endswith("-$03DFFF"), str(about))

enter(emu, "off")
emu.cmd("wait 1")
st = emu.cmd("status")
check("off: CPU asleep, screen off", st["sleeping"] and not st["lcd_on"], str(st))
emu.cmd("on")
emu.cmd("wait 0.3")
st = emu.cmd("status")
check("ON wakes it, screen back on", not st["sleeping"] and st["lcd_on"] and last_lines(emu, 2)[0] == "awake",
      str(last_lines(emu, 3)))

# --- link to the ESP32-C3 mock -----------------------------------------------------
SD = os.path.join(ROOT, "esp32/mock/sd")

enter(emu, "info")
check("no device: link times out cleanly", last_lines(emu, 2)[0] == "link: timeout (is the device connected?)",
      str(last_lines(emu, 2)))

tmp = tempfile.mkdtemp(prefix="v200c3")
mock = C3Mock(os.path.join(tmp, "c3"), SD).start()
emu.cmd(f"link {mock.path}")
enter(emu, "info")
check("wire mode: INFO", last_lines(emu, 2)[0] == "esp32-c3 mock 0.2 (emulator)", str(last_lines(emu, 2)))
enter(emu, "ls")
check("wire mode: LIST", last_lines(emu, 3)[:2] == ["hello.txt 70", "long.txt 2160"], str(last_lines(emu, 3)))
enter(emu, "cat hello.txt")
check("wire mode: READ", last_lines(emu, 3)[:2] == ["Hello from the ESP32-C3 mock!", "This file lives on its pretend SD card."],
      str(last_lines(emu, 3)))
n0 = len(mock.requests)
emu.cmd("type cat long.txt")
emu.cmd("press ENTER")
emu.cmd("wait 3")
reads = [c for c, _ in mock.requests[n0:] if c == 0x11]
check("long file comes in 1 KB chunks (3 READs)", len(reads) == 3 and last_lines(emu, 3)[0].startswith("Line 040 "),
      f"{len(reads)} reads, {last_lines(emu, 2)}")
enter(emu, "cat nothere.txt")
check("device errors are shown", last_lines(emu, 2)[0] == "device error 4: no such file", str(last_lines(emu, 2)))

def ping_rate(cmd):
    emu.cmd(f"type {cmd}")
    emu.cmd("press ENTER")
    emu.cmd("wait 1.5")
    line = last_lines(emu, 2)[0]
    ok = line.startswith("ping ") and " B ok" in line
    rate = int(line.split()[-2]) if ok and line.endswith("B/s") else 0
    return ok, rate, line

ok, wire_rate, line = ping_rate("ping 1024")
check("wire mode: 1 KB ping echoes", ok, line)
enter(emu, "link engine")
ok, engine_rate, line = ping_rate("ping 1024")
check("engine mode: 1 KB ping echoes", ok and mock.requests[-1] == (0x01, "engine"), line)
print(f"     throughput: wire {wire_rate} B/s, engine {engine_rate} B/s (engine speed is the emulator's assumption)")
enter(emu, "link wire")

slow = C3Mock(os.path.join(tmp, "c3slow"), SD, latency_us=(5, 300), seed=7).start()
emu.cmd(f"link {slow.path}")
ok, slow_rate, line = ping_rate("ping 256")
check("slow device (5-300 us per step) still works", ok, line)
print(f"     slow device: {slow_rate} B/s")

# --- files and programs on the C3 (O3) -----------------------------------------------
def wait_for(prefix, timeout=20.0, step=0.5):
    """Run emulated time until a line starting with prefix appears."""
    for _ in range(int(timeout / step)):
        emu.cmd(f"wait {step}")
        for line in last_lines(emu, 8):
            if line.startswith(prefix):
                return line
    return None


def life_model(gens, w=120, h=64):
    s, g = 1, [[0] * (w + 2) for _ in range(h + 2)]
    for y in range(1, h + 1):
        for x in range(1, w + 1):
            s = (s * 1103515245 + 12345) & 0xFFFFFFFF
            g[y][x] = 1 if (s >> 16) & 3 == 0 else 0
    pop = sum(map(sum, g))
    for _ in range(gens):
        n = [[0] * (w + 2) for _ in range(h + 2)]
        for y in range(1, h + 1):
            for x in range(1, w + 1):
                k = sum(g[y + dy][x + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1)) - g[y][x]
                n[y][x] = 1 if k == 3 or (k == 2 and g[y][x]) else 0
        g = n
        pop = sum(map(sum, g))
    return pop


card = tempfile.mkdtemp(prefix="v200sd")
for f in os.listdir(SD):
    shutil.copy(os.path.join(SD, f), card)
for f in ("hello.v2x", "life.v2x"):
    shutil.copy(os.path.join(ROOT, "build/apps", f), card)
c3 = C3Mock(os.path.join(tmp, "c3card"), card).start()
emu.cmd(f"link {c3.path}")

enter(emu, "clear")
emu.cmd("type run hello.v2x world")
emu.cmd("press ENTER")
out = wait_for("exit ", 5)
lines = last_lines(emu, 7)
check("run: hello.v2x loads, runs and returns 42",
      lines[:6] == ["> run hello.v2x world", "hello from a program!", "arg: world", "zero one two three",
                    "counter 6, api v1", "exit 42"], str(lines))
out_path = os.path.join(card, "hello.out")
check("a program can write a file to the C3",
      os.path.isfile(out_path) and open(out_path, "rb").read() == b"hello was here\n")

enter(emu, "clear")
emu.cmd("type run hello.v2x")
emu.cmd("press ENTER")
wait_for("exit ", 5)
lines = last_lines(emu, 7)
check("run again: bss cleared, no argument", lines[2:5] == ["arg: (none)", "zero one two three", "counter 6, api v1"],
      str(lines))

enter(emu, "run hello.txt")
check("run refuses a file that is not a program", last_lines(emu, 2)[0] == "run: not a V2X program",
      str(last_lines(emu, 2)))
enter(emu, "run nothere.v2x")
check("run of a missing file shows the device error", last_lines(emu, 2)[0] == "device error 4", str(last_lines(emu, 2)))

enter(emu, "put note.txt hello  world, 2 spaces")
note = os.path.join(card, "note.txt")
check("put writes the rest of the line", os.path.isfile(note) and open(note, "rb").read() == b"hello  world, 2 spaces\n",
      repr(open(note, "rb").read()) if os.path.isfile(note) else "missing")
enter(emu, "cat note.txt")
check("cat reads it back", last_lines(emu, 2)[0] == "hello  world, 2 spaces", str(last_lines(emu, 2)))

n0 = len(c3.requests)
emu.cmd("type save flash.bin 212088 1000")
emu.cmd("press ENTER")
line = wait_for("saved ", 10)
saved = os.path.join(card, "flash.bin")
writes = [c for c, _ in c3.requests[n0:] if c == 0x12]
check("save writes 4 KB of memory in 1 KB requests (append)",
      os.path.isfile(saved) and open(saved, "rb").read() == emu.read(0x212088, 0x1000) and len(writes) == 5,
      f"{line}, {len(writes)} writes")
print(f"     {line}")

enter(emu, "rm note.txt")
check("rm deletes a file", not os.path.exists(note) and last_lines(emu, 1)[0] == ">", str(last_lines(emu, 2)))
enter(emu, "rm note.txt")
check("rm of a missing file shows the device error", last_lines(emu, 2)[0] == "device error 4", str(last_lines(emu, 2)))
enter(emu, "put ../escape.txt x")
check("names with paths are refused by the device", last_lines(emu, 2)[0] == "device error 3"
      and not os.path.exists(os.path.join(card, "..", "escape.txt")), str(last_lines(emu, 2)))

enter(emu, "link engine")
enter(emu, "clear")
emu.cmd("type run hello.v2x")
emu.cmd("press ENTER")
wait_for("exit ", 5)
check("run works in engine mode too", last_lines(emu, 2)[0] == "exit 42" and c3.requests[-1] == (0x12, "engine"),
      str(last_lines(emu, 3)))
enter(emu, "link wire")

GENS = 5
emu.cmd(f"type run life.v2x {GENS}")
emu.cmd("press ENTER")
emu.cmd("wait 0.5")
lit = sum(1 for row in emu.screen() for v in row if v)
line = wait_for("life: ", 60)
want = life_model(GENS)
check(f"life: {GENS} generations match the model (population {want})",
      line is not None and line.startswith(f"life: {GENS} gens, population {want}, ") and line.endswith(" ms"), str(line))
check("life draws on the LCD while it runs", lit > 2000, f"{lit} black pixels")
print(f"     {line}")

# --- grayscale -----------------------------------------------------------------------
enter(emu, "gray")
emu.cmd("wait 0.5")
g = emu.screen(gray=True)
bands = [g[30][x] for x in (30, 90, 150, 210)]
check("gray: four bands at 0, 1/3, 2/3, 1 (0 4 8 12 of 12)", bands == [0, 4, 8, 12], str(bands))
check("gray: reversed middle stripe", [g[60][x] for x in (30, 210)] == [12, 0], str([g[60][x] for x in (30, 210)]))
emu.cmd("shot " + os.path.join(ROOT, "build/os/gray.png") + " gray")
emu.cmd("press SPACE")
emu.cmd("wait 0.3")
line = last_lines(emu, 2)[0]
frames = int(line.split()[1]) if line.startswith("gray: ") else 0
check("gray: one plane copy per LCD frame (about 90 per second)", 60 <= frames <= 120, line)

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
