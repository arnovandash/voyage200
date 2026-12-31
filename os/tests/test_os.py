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
CON_ATTR = symbol("console_attr")
CON_COLS_SYM = symbol("con_cols")
CON_ROWS_SYM = symbol("con_rows")
CON_MAX_COLS = 60


def con_dims(emu):
    return emu.read(CON_COLS_SYM, 1)[0], emu.read(CON_ROWS_SYM, 1)[0]


def screen(emu):
    cols, rows = con_dims(emu)
    raw = emu.read(CON, rows * CON_MAX_COLS)
    return [raw[r * CON_MAX_COLS:r * CON_MAX_COLS + cols].decode("ascii", "replace").rstrip() for r in range(rows)]


def last_lines(emu, n):
    rows = [r for r in screen(emu) if r]
    return rows[-n:]


# Custom 2ND layer map from os/src/kbd.c for characters v200emu's `type` lacks.
SECOND_KEYS = {
    "?": "Q", "!": "W", "@": "R", "#": "T", "$": "S", "%": "D",
    "&": "H", "\\": "X", "_": "P", "|": "K", ";": "M", '"': "L",
    "'": "B", ":": ".", "[": ",", "]": "/", "{": "(", "}": ")",
    "<": "=", ">": "^", "~": "*", "`": "-", "\t": "SPACE",
}


def type_text(emu, text):
    buf = ""
    for ch in text:
        if ch == "\n":
            if buf: emu.cmd(f"type {buf}"); buf = ""
            emu.cmd("press ENTER")
        elif ch in SECOND_KEYS:
            if buf: emu.cmd(f"type {buf}"); buf = ""
            emu.cmd(f"press 2ND {SECOND_KEYS[ch]}")
        else:
            buf += ch
    if buf:
        emu.cmd(f"type {buf}")


def enter(emu, text):
    type_text(emu, text)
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
check("default console is 60x21", con_dims(emu) == (60, 21), str(con_dims(emu)))
st = emu.cmd("status")
check("screen on, not crashed, Protection locked again", st["lcd_on"] and not st["crashed"] and st["protection"], str(st))

enter(emu, "font 40")
check("font 40 switches to 40x16", con_dims(emu) == (40, 16), str(con_dims(emu)))
enter(emu, "font 60")
check("font 60 switches back to 60x21", con_dims(emu) == (60, 21), str(con_dims(emu)))

# Key repeat (hold 'a' for 0.7s -> initial delay ~375ms, then repeats every ~62ms)
enter(emu, "clear")
emu.cmd("hold a")
emu.cmd("wait 0.7")
emu.cmd("release a")
emu.cmd("wait 0.1")
rep_line = last_lines(emu, 1)[0]
check("key repeat produces multiple chars when held", rep_line.startswith("> aaa"), repr(rep_line))
emu.cmd("press DIAMOND C")
emu.cmd("wait 0.2")
ctrl_lines = last_lines(emu, 2)
check("DIAMOND+C (Ctrl-C) prints ^C and re-prompts", ctrl_lines[0].endswith("^C") and ctrl_lines[1] == ">", str(ctrl_lines))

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

for _ in range(25):
    enter(emu, "help")
s = screen(emu)
check("console scrolls", s[-1] == ">" and s[-2].startswith("cp mv rm"), str(s[-3:]))

enter(emu, "about")
about = last_lines(emu, 5)
check("about fits in 60 columns and RAM under 20 KB",
      about[1].startswith("code $212088-$") and about[2].startswith("data $005C00-$009")
      and about[3].startswith("programs $009") and about[3].endswith("-$03DFFF"), str(about))

# --- Milestone 2: RTC, /home Flash FS, /tmp RAMFS, offline V2X ----------------------
enter(emu, "pwd")
check("pwd defaults to /home", last_lines(emu, 2)[0] == "/home", str(last_lines(emu, 2)))
enter(emu, "cd /tmp")
enter(emu, "pwd")
check("cd /tmp works", last_lines(emu, 2)[0] == "/tmp", str(last_lines(emu, 2)))
enter(emu, "put a.txt temp data")
enter(emu, "cat a.txt")
check("/tmp RAMFS put/cat", last_lines(emu, 2)[0] == "temp data", str(last_lines(emu, 2)))
enter(emu, "rm a.txt")
enter(emu, "cat a.txt")
check("/tmp RAMFS rm", last_lines(emu, 2)[0] == "no such file", str(last_lines(emu, 2)))

enter(emu, "cd /home")
enter(emu, "put note.txt hello flash")
enter(emu, "ls")
check("/home Flash FS put/ls", last_lines(emu, 2)[0].startswith("note.txt "), str(last_lines(emu, 2)))
enter(emu, "cat note.txt")
check("/home Flash FS cat", last_lines(emu, 2)[0] == "hello flash", str(last_lines(emu, 2)))
enter(emu, "put note.txt updated flash")
enter(emu, "cat note.txt")
check("/home Flash FS overwrite", last_lines(emu, 2)[0] == "updated flash", str(last_lines(emu, 2)))
enter(emu, "rm note.txt")
enter(emu, "cat note.txt")
check("/home Flash FS rm", last_lines(emu, 2)[0] == "no such file", str(last_lines(emu, 2)))

# RTC (1 Hz AI3)
enter(emu, "date 1700000000")
check("date sets RTC", last_lines(emu, 2)[0] == "1700000000", str(last_lines(emu, 2)))
emu.cmd("wait 2.1")
enter(emu, "date")
dval = int(last_lines(emu, 2)[0]) if last_lines(emu, 2)[0].isdigit() else 0
check("date increments with 1 Hz RTC", dval >= 1700000001, str(last_lines(emu, 2)))

# Offline V2X execution from /home (no link connected)
hello_bytes = open(os.path.join(ROOT, "build/apps/hello.v2x"), "rb").read()
emu.cmd(f"write 30000 {hello_bytes.hex()}")
enter(emu, f"save /home/hello.v2x 30000 {len(hello_bytes):X}")
emu.cmd("type run /home/hello.v2x offline")
emu.cmd("press ENTER")
emu.cmd("wait 0.4")
off_lines = last_lines(emu, 6)
check("offline run /home/hello.v2x loads and executes with no link",
      "arg: offline" in off_lines and "counter 6, api v2" in off_lines,
      str(off_lines))

# Flash persistence across reboot + Protection re-locked
enter(emu, "put persist.txt survives reboot")
st = emu.cmd("status")
check("Protection stays locked after Flash writes", st["protection"], str(st))
emu.cmd("reset")
emu.cmd("run 1")
enter(emu, "cat /home/persist.txt")
check("/home Flash FS persists across reset", last_lines(emu, 2)[0] == "survives reboot", str(last_lines(emu, 2)))

# --- Milestone 3: vsh shell & XIP coreutils ---------------------------------------
enter(emu, "uname")
check("uname reports v200os m68k", last_lines(emu, 2)[0].startswith("v200os 0.") and "m68k" in last_lines(emu, 2)[0], str(last_lines(emu, 2)))
enter(emu, "free")
check("free reports kernel/arena/stack", "arena" in last_lines(emu, 3)[0], str(last_lines(emu, 4)))
enter(emu, "df")
check("df reports /home and /tmp", last_lines(emu, 2)[0].startswith("/tmp"), str(last_lines(emu, 3)))

enter(emu, "echo line one > /home/sh.txt")
enter(emu, "echo line two >> /home/sh.txt")
enter(emu, "echo line three >> /home/sh.txt")
enter(emu, "cat < /home/sh.txt")
check("echo > >> and cat < redirection", last_lines(emu, 2)[0] == "line three", str(last_lines(emu, 4)))
enter(emu, "cat /home/sh.txt | grep two")
check("pipeline cat | grep", last_lines(emu, 2)[0] == "line two", str(last_lines(emu, 2)))
enter(emu, "cat /home/sh.txt | wc")
check("pipeline cat | wc", last_lines(emu, 2)[0] == "3 6 29", str(last_lines(emu, 2)))
enter(emu, "head -n 2 /home/sh.txt")
check("head -n 2", last_lines(emu, 2)[0] == "line two", str(last_lines(emu, 3)))
enter(emu, "tail -n 1 /home/sh.txt")
check("tail -n 1", last_lines(emu, 2)[0] == "line three", str(last_lines(emu, 2)))
enter(emu, "cp /home/sh.txt /home/sh2.txt")
enter(emu, "mv /home/sh2.txt /home/sh3.txt")
enter(emu, "ls /home | grep sh3")
check("cp + mv + ls | grep", last_lines(emu, 2)[0].startswith("sh3.txt"), str(last_lines(emu, 2)))
enter(emu, "hexdump /home/sh.txt 8")
check("hexdump shows hex and ASCII", "6C 69 6E 65" in last_lines(emu, 2)[0], str(last_lines(emu, 2)))
enter(emu, "rm /home/sh.txt")
enter(emu, "rm /home/sh3.txt")

# History (Up arrow)
enter(emu, "echo HIST_OK")
emu.cmd("press UP")
emu.cmd("press ENTER")
emu.cmd("wait 0.2")
check("Up arrow recalls previous command", last_lines(emu, 2)[0] == "HIST_OK", str(last_lines(emu, 3)))

# Tab completion (2ND+SPACE)
emu.cmd("type hexd")
emu.cmd("press 2ND SPACE")
emu.cmd("wait 0.1")
tab_line = last_lines(emu, 1)[0]
check("Tab completion completes applet name", tab_line == "> hexdump", repr(tab_line))
emu.cmd("press DIAMOND C")
emu.cmd("wait 0.1")

# Direct V2X execution (./hello.v2x)
emu.cmd("type ./hello.v2x direct")
emu.cmd("press ENTER")
emu.cmd("wait 0.4")
check("direct ./hello.v2x execution works", "arg: direct" in last_lines(emu, 6), str(last_lines(emu, 6)))

# --- Milestone 4: mini-vim (vi) ---------------------------------------------------
enter(emu, "vi /home/ed.txt")
emu.cmd("type ihello")
emu.cmd("press ENTER")
emu.cmd("type world")
emu.cmd("press ENTER")
emu.cmd("press ESC")
emu.cmd("wait 0.1")
type_text(emu, ":wq")
emu.cmd("press ENTER")
emu.cmd("wait 0.3")
enter(emu, "cat /home/ed.txt")
check("vi create, insert, :wq saves file",
      last_lines(emu, 3)[:2] == ["hello", "world"], str(last_lines(emu, 4)))

# Re-open, test dd + p + x + u (undo) + /search + :q!
enter(emu, "vi /home/ed.txt")
emu.cmd("type dd")
emu.cmd("wait 0.1")
emu.cmd("type u")
emu.cmd("wait 0.1")
emu.cmd("type x")
emu.cmd("wait 0.1")
type_text(emu, ":q!")
emu.cmd("press ENTER")
emu.cmd("wait 0.2")
enter(emu, "cat /home/ed.txt")
check("vi :q! discards edits", last_lines(emu, 3)[:2] == ["hello", "world"], str(last_lines(emu, 4)))

enter(emu, "vi /home/ed.txt")
emu.cmd("type dd")
emu.cmd("type p")
emu.cmd("wait 0.1")
type_text(emu, ":wq")
emu.cmd("press ENTER")
emu.cmd("wait 0.3")
enter(emu, "cat /home/ed.txt")
check("vi dd + p swaps lines and saves", last_lines(emu, 3)[:2] == ["world", "hello"], str(last_lines(emu, 4)))
enter(emu, "rm /home/ed.txt")

# --- Milestone 5: on-device as68k + cc --------------------------------------------
# Standalone 68000 assembly -> V2X -> run offline
asm_src = (
    ".text\n"
    "  moveq #42,d0\n"
    "  rts\n"
)
emu.cmd(f"write 30000 {asm_src.encode('ascii').hex()}")
enter(emu, f"save /home/t.s 30000 {len(asm_src):X}")
enter(emu, "as /home/t.s -o /home/t.v2x")
check("as68k assembles /home/t.s to /home/t.v2x", last_lines(emu, 2)[0].startswith("ok "), str(last_lines(emu, 2)))
emu.cmd("type ./t.v2x")
emu.cmd("press ENTER")
emu.cmd("wait 0.3")
check("assembled t.v2x runs offline and returns 42", last_lines(emu, 2)[0] == "exit 42", str(last_lines(emu, 3)))

# Standalone C-subset -> as68k -> V2X -> run offline
c_src = (
    "int fib(int n) {\n"
    "  int a = 0;\n"
    "  int b = 1;\n"
    "  int i = 0;\n"
    "  int t = 0;\n"
    "  while (i < n) {\n"
    "    t = a + b;\n"
    "    a = b;\n"
    "    b = t;\n"
    "    i++;\n"
    "  }\n"
    "  return a;\n"
    "}\n"
    "int main(char *arg) {\n"
    "  int r = fib(10);\n"
    "  puts(\"fib=\");\n"
    "  print_dec(r);\n"
    "  putc('\\n');\n"
    "  return r;\n"
    "}\n"
)
emu.cmd(f"write 30000 {c_src.encode('ascii').hex()}")
enter(emu, f"save /home/fib.c 30000 {len(c_src):X}")
emu.cmd("type cc /home/fib.c -o /home/fib.v2x")
emu.cmd("press ENTER")
emu.cmd("wait 1.0")
check("cc compiles /home/fib.c to /home/fib.v2x", last_lines(emu, 2)[0].startswith("ok "), str(last_lines(emu, 2)))
emu.cmd("type ./fib.v2x")
emu.cmd("press ENTER")
emu.cmd("wait 0.5")
fib_lines = last_lines(emu, 3)
check("compiled fib.v2x prints fib=55 and exits 55",
      "fib=55" in fib_lines and "exit 55" in fib_lines, str(fib_lines))

# Compiler error reporting
bad_c = "int main() { return @; }\n"
emu.cmd(f"write 30000 {bad_c.encode('ascii').hex()}")
enter(emu, f"save /home/bad.c 30000 {len(bad_c):X}")
enter(emu, "cc /home/bad.c -o /home/bad.v2x")
check("cc reports line error cleanly", last_lines(emu, 2)[0].startswith("cc: line 1:"), str(last_lines(emu, 2)))
enter(emu, "rm /home/t.s")
enter(emu, "rm /home/t.v2x")
enter(emu, "rm /home/fib.c")
enter(emu, "rm /home/fib.v2x")
enter(emu, "rm /home/bad.c")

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

enter(emu, "cd /mnt/pi")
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
check("long file comes in 1 KB chunks (3 READs)", len(reads) == 3 and last_lines(emu, 2)[0].startswith("Line 040 "),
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
for f in ("hello.v2x", "life.v2x", "hang.v2x"):
    shutil.copy(os.path.join(ROOT, "build/apps", f), card)
with open(os.path.join(card, "vt.txt"), "wb") as vf:
    vf.write(b"\x1b[2J\x1b[2;5H\x1b[7mHI\x1b[0m\n")
c3 = C3Mock(os.path.join(tmp, "c3card"), card).start()
emu.cmd(f"link {c3.path}")

enter(emu, "cat vt.txt")
vt_s = screen(emu)
vt_attr = emu.read(CON_ATTR + 1 * CON_MAX_COLS + 4, 3)
check("VT100: ESC[2J, ESC[2;5H, ESC[7m inverse, ESC[0m",
      vt_s[1][4:6] == "HI" and vt_attr[0] == 1 and vt_attr[1] == 1 and vt_attr[2] == 0,
      f"row1={vt_s[1]!r} attr={list(vt_attr)}")

emu.cmd("type run hang.v2x")
emu.cmd("press ENTER")
emu.cmd("wait 0.3")
emu.cmd("on")
emu.cmd("wait 0.3")
hang_lines = last_lines(emu, 3)
check("ON key interrupts a hung program cleanly",
      "interrupted" in hang_lines and hang_lines[-1] == ">", str(hang_lines))
enter(emu, "uptime")
check("shell responds after ON unwind", last_lines(emu, 2)[0].startswith("up "), str(last_lines(emu, 2)))

enter(emu, "clear")
emu.cmd("type run hello.v2x world")
emu.cmd("press ENTER")
out = wait_for("exit ", 5)
lines = last_lines(emu, 7)
check("run: hello.v2x loads, runs and returns 42",
      lines[:6] == ["> run hello.v2x world", "hello from a program!", "arg: world", "zero one two three",
                    "counter 6, api v2", "exit 42"], str(lines))
out_path = os.path.join(card, "hello.out")
check("a program can write a file to the C3",
      os.path.isfile(out_path) and open(out_path, "rb").read() == b"hello was here\n")

enter(emu, "clear")
emu.cmd("type run hello.v2x")
emu.cmd("press ENTER")
wait_for("exit ", 5)
lines = last_lines(emu, 7)
check("run again: bss cleared, no argument", lines[2:5] == ["arg: (none)", "zero one two three", "counter 6, api v2"],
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
check("names with paths are refused", last_lines(emu, 2)[0] in ("device error 3", "no such file", "invalid path")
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
