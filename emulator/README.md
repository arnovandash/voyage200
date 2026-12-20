# v200emu

TI Voyage 200 (HW2) emulator on the [Moira](https://github.com/dirkwhoffmann/Moira) 68000 core (submodule in `third_party/Moira`, pinned to master `990e3d5`), built with precise timing (`sync()` before every bus access) and address-error emulation.

## Build and run

```sh
git submodule update --init
cmake -S emulator -B build/emu && cmake --build build/emu -j8
(cd resources/mame_rom && unzip -o v200.zip)        # ROMs are not in git
./build/emu/v200emu resources/mame_rom/voyage200v310.rom --seconds 30 --shot build/lcd.png
./build/emu/v200emu resources/mame_rom/voyage200v310.rom --quiet --script emulator/scripts/home-solve.txt
./build/emu/v200emu resources/mame_rom/voyage200v310.rom --quiet --do "wait 30; press ENTER; type 1+2; press ENTER; wait 2; shot build/calc.png"
```

Boot PedroM straight from its OS file: `./build/emu/v200emu resources/pedrom/pedrom/PedroM-v2.9xu --seconds 20 --shot build/pedrom.png` (any `.9xu`/`.v2u`/`.89u` is turned into a bootable flash image the TiEmu way, `src/osfile.cpp`).

Headless control server (`src/server.h`): `./build/emu/v200emu <image> --serve build/v200.sock`, then `python3 tools/v200ctl.py build/v200.sock "run 30" "press ENTER" "regs"` or `--ascii`. One command per line, one JSON reply per line; time only advances when a command asks. Commands: `status`, `regs`, `run S`, `cycles N`, `until PC [S]`, `step [N]`, input (`press`, `hold`, `release`, `type`, `on`, `wait`, `set`), `screen [gray]` (base64), `shot F [gray]`, `read ADDR LEN`, `write ADDR HEX`, `load ADDR FILE`, `exec ADDR`, `dasm ADDR [N]`, `load_os FILE`, `load_flash FILE`, `save_flash FILE`, `reset`, `log on|off`, `quit`. `tools/v200ctl.py` is also a Python library (`V200(path).cmd(...)`, `.screen()`, `.ascii()`, `.read()`).

Tests: `python3 emulator/tests/test_server.py` (AMS boot and arithmetic, LOAD_EXEC of a hand-assembled program, grayscale averaging, PedroM boot and input).

Input scripts (`src/script.h`): `wait S`, `press K [K...]` (chord), `hold K` / `release K`, `type TEXT`, `on`, `shot F.png`, `ram F`, `set hold|gap S`, `log on|off`, `echo`. Key names in `src/keymap.h` (ENTER, ESC, F1-F8, 2ND, DIAMOND, SHIFT, APPS, MODE, CLEAR, arrows, letters, digits, symbols). `--script FILE` runs a file, `--do "a; b"` runs inline commands; `--seconds` then runs extra time after the script.

Options: `--shot F.png` (LCD at exit), `--seconds S` (emulated time, default 30), `--trace N` (disassemble the first N instructions), `--on-at S` (press ON at second S for 0.1 s), `--log-from S` (start the log at second S), `--dasm HEX N` (disassemble and exit), `--save-flash F` / `--save-ram F` (dump at exit), `--quiet`. The log shows I/O port accesses (first 4 per port), filtered flash writes, Protection changes, exceptions and interrupts (first 2 of each). The summary shows interrupt counts per level, idle share, and the power-related ports.

Screen: screenshots come from the emulated HW2 display memory (see M3). `tools/lcd2png.py` still renders `$4C00` from a RAM dump.

## Status

- **M0 (done 2026-12-20):** memory map (256 KB RAM repeated over 2 MB, 4 MB flash at `$200000`, I/O at `$600000` and `$700000`), cold reset vector from flash `$200000`, ports as plain latches. AMS 3.10 runs about 4.5 M cycles of real init (protection, keyboard, link, LCD base `$4C00`, traps), then loops in its RAM flash routine at `$5B84` because flash commands are not emulated.
- **M1 (done 2026-12-20):** `src/flash.cpp`: LH28F320BF command interface at word level (read array/ID/status, clear status, word program, block erase, erase suspend/resume), status bit 7 busy for a cycle count (program ~12 us, erase ~0.5 s: typical values, not measured), byte writes replicated to both lanes like the 68000 bus. Boot sector writes always filtered. "The Protection" lock: stealth I/O at `$1C0000-$1FFFFF`, authorized by the documented HW2 instruction sequence from the authorized flash ranges; flash writes `$210000+` filtered while it is on. Disassembler reads have no side effects. **AMS 3.10 and 2.09 both boot to the Apps desktop** (about 30 emulated seconds, 0.9 s wall clock: about 35x real time with precise timing). AMS reformats 2 archive blocks on first boot.
- **M2 (done 2026-12-20):** `src/asic.cpp`: OSC2 (2^19 Hz nominal) timer domain that stops with `$600015:1`, AI1 (256 Hz), programmable timer `$600017` and AI5, always-on AI3 (1 Hz) and RTC `$700014`, `$70001F` inhibit/RTC rules, `$70001D:7` frame toggle (~90 Hz, unverified), ON key and AI6, keyboard matrix read `$60001B` with row mask and AI2 (no key map yet), `$600005` sleep with wake levels, vector table write protection with AI7, HW2 locked ports while the Protection is on. The run loop fast-forwards to the next ASIC event while asleep or in `STOP`. Verified with AMS 3.10 and 2.09: rates AI1 ~253/s, AI3 1/s, AI5 ~19.1/s (spec 19.3); the clock advances (12:02 at 150 s); auto power-down at about 310 s of idle, matching J89hw's formula 162,816,000 / OSC2; ON wakes it back to the desktop with the time kept. 360 emulated seconds take about 1 s (95% idle).
- **M3 (done 2026-12-20):** V200 key map (`src/keymap.h`, from TiEmu `keyRowV200`, column i = bit 7-i), AI2 on the first press of an unmasked key, re-armed when all keys are up. HW2 LCD controller model (`src/lcd.cpp`): its own 4 KB memory filled by snooping CPU writes to the `$700017` window, blank when LCD DMA or the screen is off, logical width from `$600012`; PNG writer (zlib). Input scripts (`src/script.cpp`). Verified: Home screen `1+2` = 3, `12345*6789` = 83810205, `solve(x^2=4,x)` = `x=-2 or x=2`, `factor(x^3-1)` = `(x-1)(x^2+x+1)`, 2ND+ESC quits, F3 opens a category dialog; one AI2 per key press.
- **M4 (done 2026-12-20):** control server on a Unix socket (`src/server.cpp`) covering the plan's `LOAD_EXEC`, `INPUT`, `FRAMEBUFFER` and `INSPECT` primitives; Python client/library `tools/v200ctl.py`; OS upgrade files boot directly (`src/osfile.cpp`, **PedroM 0.83 boots to its shell**); grayscale capture: display memory sampled at every LCD frame into a 12-frame history, `grayshot` / `screen gray` average it (verified: 2-of-3 plane flipping gives shade 8/12). Regression tests in `emulator/tests/test_server.py`, all passing.
- **M5 (next):** link port (`$60000C-$60000F`, AI4): TI D-Bus byte layer and direct line access (`$60000E`), with a `VIRTUAL_LINK` socket so a host-side mock of the ESP32 can talk to the emulated calculator.
- Later: remaining protection (`$700000-7` RAM exec pages, `$700012` flash exec limit, certificate read protection), wait states (`$600003`), link port, headless IPC.

Known approximations: every interrupt level clears when taken (TiEmu's rule; AMS's ON handler does not write the `$60001A` ack, so the real rule is open), OSC2 exactly 2^19 Hz and OSC1 exactly 12 MHz (both RC oscillators, unit-specific: calibrate on hardware), LCD frame rate, uniform 64 KB flash blocks (the BF has small parameter blocks somewhere; check datasheet), flash busy times, Protection authorization check (pattern match on the preceding instruction words; J89hw says the real rule is probably looser), Protection assumed on at reset.
