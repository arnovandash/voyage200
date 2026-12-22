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
from linkpeer import LinkPeer  # noqa: E402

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


def run_program(emu, hexcode, addr=0x5E00):
    path = os.path.join(tempfile.mkdtemp(), "prog.bin")
    open(path, "wb").write(bytes.fromhex(hexcode))
    emu.cmd(f"load {addr:X} {path}")
    emu.cmd(f"exec {addr:X}")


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

# --- Link byte engine without a cable: the byte times out with an error ------
#   13FC 008D 0060 000C   move.b #$8D,$60000C      ; engine on
#   13FC 00AA 0060 000F   move.b #$AA,$60000F      ; send a byte
#   1039 0060 000D        move.b $60000D,d0        ; status right after
#   13C0 0000 5F00        move.b d0,$5F00
#   1039 0060 000D  loop: move.b $60000D,d0
#   0800 0007             btst   #7,d0             ; error yet?
#   67F4                  beq    loop
#   13C0 0000 5F01        move.b d0,$5F01
#   60FE                  bra    *
run_program(emu, "13FC008D0060000C" "13FC00AA0060000F" "1039" "0060000D" "13C000005F00"
                 "10390060000D" "08000007" "67F4" "13C000005F01" "60FE")
emu.cmd("run 1")
st = emu.read(0x5F00, 2)
check("unconnected link: TX buffer busy right after the write", not (st[0] & 0x40), f"{st[0]:02X}")
check("unconnected link: byte times out with an error", st[1] & 0x80 and emu.cmd("status")["pc"] == "005E2E",
      f"{st[1]:02X} pc {emu.cmd('status')['pc']}")

# --- Wait states: a NOP from RAM costs 4 clocks, plus 7-n per bus cycle ------
#   13FC 00FF 0060 0003   move.b #$FF,$600003      ; no wait states
#   4E71 4E71             nop; nop
#   13FC 0000 0060 0003   move.b #$00,$600003      ; 7 wait states everywhere
#   4E71 4E71             nop; nop
#   13FC 00FF 0060 0003   move.b #$FF,$600003
#   60FE                  bra *
run_program(emu, "13FC00FF00600003" "4E714E71" "13FC000000600003" "4E714E71" "13FC00FF00600003" "60FE")
clocks = []
for _ in range(7):
    clocks.append(emu.cmd("step")["clock"])
d = [b - a for a, b in zip(clocks, clocks[1:])]
check("NOP takes 4 clocks without wait states", d[1] == 4, str(d))
check("NOP takes 11 clocks with 7 RAM wait states", d[4] == 11, str(d))

# --- Execution protection: AMS leaves only RAM page $5xxx executable -----------
emu.cmd("reset")
emu.cmd("run 30")
run_program(emu, "4EF900006000")          # jmp $6000
emu.cmd("run 0.01")
st = emu.cmd("status")
check("jump to RAM page 6 crashes the calculator", st["crashed"] and st["crash"]["addr"] == "006000", str(st.get("crash")))
check("frozen calculator: time still passes, CPU does not", st["seconds"] > 30 and emu.cmd("run 0.1")["pc"] == st["pc"])
emu.cmd("reset")
emu.cmd("run 30")
run_program(emu, "4EF900590000")          # jmp $590000 (AMS sets the limit to $38 -> $590000)
emu.cmd("run 0.01")
st = emu.cmd("status")
check("jump above the flash execution limit crashes", st["crashed"] and st["crash"]["addr"] == "590000", str(st.get("crash")))
emu.cmd("reset")
check("reset clears the crash", not emu.cmd("status")["crashed"])
emu.cmd("run 30")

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

# --- VIRTUAL_LINK: AMS answers a computer's ready check -------------------------
class AckPeer(LinkPeer):
    def on_wires(self, t, calc_pulls):
        self.pulls = 2 if calc_pulls == 1 else 0     # answer a D0 pull on D1


peer = AckPeer(os.path.join(tempfile.mkdtemp(prefix="v200l"), "l")).start()
proc, emu = start(ROM)
emu.cmd(f"link {peer.path}")
emu.cmd("run 30")
emu.cmd("press ENTER")
emu.cmd("wait 1")
peer.send_at(emu.cmd("status")["clock"] + 120000, bytes.fromhex("08680000"))   # RDY from a computer
emu.cmd("run 1")
r = bytes(peer.received)
check("AMS answers RDY with an ACK from a V200", r[:2] == bytes.fromhex("8856") and len(r) == 4, r.hex())
check("ACK status says ready (even)", len(r) == 4 and not (r[2] & 1), r.hex())

# --- VIRTUAL_LINK: direct wire access, peer acknowledges on the other line -----
#   13FC 00E0 0060 000C   move.b #$E0,$60000C      ; byte engine off
#   13FC 0001 0060 000E   move.b #$01,$60000E      ; pull D0 (tip)
#   1039 0060 000E        move.b $60000E,d0
#   13C0 0000 5F00        move.b d0,$5F00
#   13FC 0000 0060 000E   move.b #$00,$60000E      ; release
#   1039 0060 000E        move.b $60000E,d0
#   13C0 0000 5F01        move.b d0,$5F01
#   60FE                  bra    *
run_program(emu, "13FC00E00060000C" "13FC00010060000E" "10390060000E" "13C000005F00"
                 "13FC00000060000E" "10390060000E" "13C000005F01" "60FE")
emu.cmd("run 0.01")
w = emu.read(0x5F00, 2)
check("wire read sees our D0 pull and the peer's D1 answer ($0D)", w[0] == 0x0D, f"{w[0]:02X}")
check("both wires high again after release", w[1] == 0x00, f"{w[1]:02X}")
check("peer saw pull then release", [p for _, p in peer.wire_log][-2:] == [1, 0], str(peer.wire_log))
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
