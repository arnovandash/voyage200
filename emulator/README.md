# v200emu

TI Voyage 200 (HW2) emulator on the [Moira](https://github.com/dirkwhoffmann/Moira) 68000 core (submodule in `third_party/Moira`, pinned to master `990e3d5`), built with precise timing (`sync()` before every bus access) and address-error emulation.

## Build and run

```sh
git submodule update --init
cmake -S emulator -B build/emu && cmake --build build/emu -j8
(cd resources/mame_rom && unzip -o v200.zip)        # ROMs are not in git
./build/emu/v200emu resources/mame_rom/voyage200v310.rom --seconds 30 --save-ram build/ram.bin
python3 tools/lcd2png.py build/ram.bin build/lcd.png
```

Options: `--seconds S` (emulated time, default 30), `--trace N` (disassemble the first N instructions), `--on-at S` (press ON at second S for 0.1 s), `--log-from S` (start the log at second S), `--dasm HEX N` (disassemble and exit), `--save-flash F` / `--save-ram F` (dump at exit), `--quiet`. The log shows I/O port accesses (first 4 per port), filtered flash writes, Protection changes, exceptions and interrupts (first 2 of each). The summary shows interrupt counts per level, idle share, and the power-related ports.

Screen: `python3 tools/lcd2png.py build/ram.bin build/lcd.png` renders the LCD buffer (`$4C00`, 240x128, 30 bytes per row) from a RAM dump.

## Status

- **M0 (done 2026-12-20):** memory map (256 KB RAM repeated over 2 MB, 4 MB flash at `$200000`, I/O at `$600000` and `$700000`), cold reset vector from flash `$200000`, ports as plain latches. AMS 3.10 runs about 4.5 M cycles of real init (protection, keyboard, link, LCD base `$4C00`, traps), then loops in its RAM flash routine at `$5B84` because flash commands are not emulated.
- **M1 (done 2026-12-20):** `src/flash.cpp`: LH28F320BF command interface at word level (read array/ID/status, clear status, word program, block erase, erase suspend/resume), status bit 7 busy for a cycle count (program ~12 us, erase ~0.5 s: typical values, not measured), byte writes replicated to both lanes like the 68000 bus. Boot sector writes always filtered. "The Protection" lock: stealth I/O at `$1C0000-$1FFFFF`, authorized by the documented HW2 instruction sequence from the authorized flash ranges; flash writes `$210000+` filtered while it is on. Disassembler reads have no side effects. **AMS 3.10 and 2.09 both boot to the Apps desktop** (about 30 emulated seconds, 0.9 s wall clock: about 35x real time with precise timing). AMS reformats 2 archive blocks on first boot.
- **M2 (done 2026-12-20):** `src/asic.cpp`: OSC2 (2^19 Hz nominal) timer domain that stops with `$600015:1`, AI1 (256 Hz), programmable timer `$600017` and AI5, always-on AI3 (1 Hz) and RTC `$700014`, `$70001F` inhibit/RTC rules, `$70001D:7` frame toggle (~90 Hz, unverified), ON key and AI6, keyboard matrix read `$60001B` with row mask and AI2 (no key map yet), `$600005` sleep with wake levels, vector table write protection with AI7, HW2 locked ports while the Protection is on. The run loop fast-forwards to the next ASIC event while asleep or in `STOP`. Verified with AMS 3.10 and 2.09: rates AI1 ~253/s, AI3 1/s, AI5 ~19.1/s (spec 19.3); the clock advances (12:02 at 150 s); auto power-down at about 310 s of idle, matching J89hw's formula 162,816,000 / OSC2; ON wakes it back to the desktop with the time kept. 360 emulated seconds take about 1 s (95% idle).
- **M3 (next):** V200 keyboard map (key names to matrix row/column, from TiEmu `keydefs.h`/`kbd.c`) and a scripted input API; LCD capture in the run loop (PNG at a given time, not only from RAM dumps).
- Then: remaining protection (`$700000-7` RAM exec pages, `$700012` flash exec limit, certificate read protection), wait states (`$600003`), link port, headless IPC.

Known approximations: every interrupt level clears when taken (TiEmu's rule; AMS's ON handler does not write the `$60001A` ack, so the real rule is open), OSC2 exactly 2^19 Hz and OSC1 exactly 12 MHz (both RC oscillators, unit-specific: calibrate on hardware), LCD frame rate, uniform 64 KB flash blocks (the BF has small parameter blocks somewhere; check datasheet), flash busy times, Protection authorization check (pattern match on the preceding instruction words; J89hw says the real rule is probably looser), Protection assumed on at reset.
