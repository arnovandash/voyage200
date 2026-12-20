# v200emu

TI Voyage 200 (HW2) emulator on the [Moira](https://github.com/dirkwhoffmann/Moira) 68000 core (submodule in `third_party/Moira`, pinned to master `990e3d5`), built with precise timing (`sync()` before every bus access) and address-error emulation.

## Build and run

```sh
git submodule update --init
cmake -S emulator -B build/emu && cmake --build build/emu -j8
(cd resources/mame_rom && unzip -o v200.zip)        # ROMs are not in git
./build/emu/v200emu resources/mame_rom/voyage200v310.rom 3000000 --trace 40
```

Arguments: flash image (raw 4 MB), instruction count, `--trace N` to disassemble the first N instructions. Every I/O port access (first 4 per port), flash write, exception and interrupt is logged.

## Status

- **M0 (done 2026-12-20):** memory map (256 KB RAM repeated over 2 MB, 4 MB flash at `$200000`, I/O at `$600000` and `$700000`), cold reset vector from flash `$200000`, ports as plain latches. AMS 3.10 runs about 4.5 M cycles of real init (protection, keyboard, link, LCD base `$4C00`, traps), then loops in its RAM flash routine at `$5B84` because flash commands are not emulated.
- **M1 (next):** LH28F320 flash command state machine (read ID `$90`, clear status `$50`, program `$10`, erase `$20/$D0`, read array `$FF`; status bit 7). Reference: TiEmu `src/core/ti_hw/flash.c`.
- Then: timers and auto-interrupts (AI1/AI3/AI5, `$600015`/`$600017`), keyboard matrix, LCD output to PNG, protection (`$600001` vector table, `$700012` exec range), link port, headless IPC.
