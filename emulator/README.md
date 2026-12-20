# v200emu

TI Voyage 200 (HW2) emulator on the [Moira](https://github.com/dirkwhoffmann/Moira) 68000 core (submodule in `third_party/Moira`, pinned to master `990e3d5`), built with precise timing (`sync()` before every bus access) and address-error emulation.

## Build and run

```sh
git submodule update --init
cmake -S emulator -B build/emu && cmake --build build/emu -j8
(cd resources/mame_rom && unzip -o v200.zip)        # ROMs are not in git
./build/emu/v200emu resources/mame_rom/voyage200v310.rom 3000000 --trace 40
```

Arguments: flash image (raw 4 MB), instruction count, `--trace N` (disassemble the first N instructions), `--save-flash F` / `--save-ram F` (dump at exit), `--quiet` (no log). By default every I/O port access (first 4 per port), filtered flash write, Protection change, exception and interrupt is logged.

Screen: `python3 tools/lcd2png.py build/ram.bin build/lcd.png` renders the LCD buffer (`$4C00`, 240x128, 30 bytes per row) from a RAM dump.

## Status

- **M0 (done 2026-12-20):** memory map (256 KB RAM repeated over 2 MB, 4 MB flash at `$200000`, I/O at `$600000` and `$700000`), cold reset vector from flash `$200000`, ports as plain latches. AMS 3.10 runs about 4.5 M cycles of real init (protection, keyboard, link, LCD base `$4C00`, traps), then loops in its RAM flash routine at `$5B84` because flash commands are not emulated.
- **M1 (done 2026-12-20):** `src/flash.cpp`: LH28F320BF command interface at word level (read array/ID/status, clear status, word program, block erase, erase suspend/resume), status bit 7 busy for a cycle count (program ~12 us, erase ~0.5 s: typical values, not measured), byte writes replicated to both lanes like the 68000 bus. Boot sector writes always filtered. "The Protection" lock: stealth I/O at `$1C0000-$1FFFFF`, authorized by the documented HW2 instruction sequence from the authorized flash ranges; flash writes `$210000+` filtered while it is on. Disassembler reads have no side effects. **AMS 3.10 and 2.09 both boot to the Apps desktop** (about 30 emulated seconds, 0.9 s wall clock: about 35x real time with precise timing). AMS reformats 2 archive blocks on first boot.
- **M2 (next):** timers and auto-interrupts (AI1/AI3/AI5, `$600015`/`$600017`), RTC (`$700014`, clock is stuck at 12:00 AM 01/01/97), ON key / `STOP` low-power wake.
- Then: keyboard matrix input, LCD output in the run loop (not only from RAM dumps), remaining protection (`$600001` vector table int 7, `$700000-7` RAM exec pages, `$700012` flash exec limit, certificate read protection), link port, headless IPC.

Known approximations: uniform 64 KB flash blocks (the BF has small parameter blocks somewhere; check datasheet), flash busy times, Protection authorization check (pattern match on the preceding instruction words; J89hw says the real rule is probably looser), Protection assumed on at reset.
