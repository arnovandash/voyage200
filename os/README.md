# v200os

A minimal bare-metal OS for the TI Voyage 200 (HW2), written in C and 68000 assembly. Phase 2 of the project; it runs in the project emulator (`../emulator`).

## Build and run

```sh
brew install m68k-elf-gcc          # GCC 16.2 + binutils 2.47, about 180 MB
make -C os                         # -> build/os/v200os.v2u (and .elf, .bin, .map)
./build/emu/v200emu build/os/v200os.v2u --seconds 2 --shot build/os/boot.png
python3 os/tests/test_os.py        # 14 tests, through the emulator's control server
```

Interactive: `./build/emu/v200emu build/os/v200os.v2u --serve build/v200.sock`, then `python3 tools/v200ctl.py build/v200.sock "run 1" "type help" "press ENTER" "wait 0.3"` and `--ascii` to look at the screen.

## What it does (O1, 2026-12-22)

- Boot code (`src/crt0.S`): screen off, Protection unlock (the TI pattern, from the first 24 KB of the OS), all flash and RAM executable, no wait states, LCD window at `$4C00`, clear RAM, vector table to RAM, data copy, Protection locked again, then `kmain`.
- Every unexpected exception shows a crash screen (name, vector, PC, SR, access address for bus/address errors).
- 256 Hz tick (auto-int 1). Keyboard: the 10x8 matrix is scanned every 2nd tick (128 Hz), debounced over two scans, with SHIFT (capitals) and a 2ND layer that is this OS's own choice (`src/kbd.c`).
- Text console: 40 x 16 characters with a 5x7 font drawn for this project (`tools/font5x7.txt`, 8 rows for descenders, generated into `src/font.c`). The text is also kept in RAM (`console_text`) so tests and debuggers can read the screen as text.
- Shell: `help`, `about`, `uptime`, `mem ADDR [LEN]`, `poke ADDR BYTE`, `clear`, `off` (screen off, CPU asleep via `$600005`, ON wakes it).
- Idles with `STOP #$2000` between interrupts (about 84% idle at the prompt in the emulator).

## Memory map

| Range | Use |
|---|---|
| `$000000-$0000FF` | vector table (copied from flash at boot) |
| `$004C00-$005BFF` | LCD window (the HW2 LCD controller snoops writes here) |
| `$005C00-` | `.data` and `.bss` |
| up to `$03FFFF` | free, stack at the top (`$40000`, growing down) |
| `$212000` | OS in flash: `$88`-byte TI header, then the vector table at `$212088` and the code |

## OS file format

`tools/mkv2u.py` wraps the linked binary in the TI OS header (same field sequence as AMS and PedroM: total length, product `08` = Voyage 200, version, name, date, header signature; then the code length, `CC CC CC CC`, the code, and the trailing OS signature) and the `**TIFL**` file header (device `$88`, type `$23`). Both signatures are zeros: the emulator does not check them, real hardware will need the OS signed (Phase 4).

## Next

Grayscale (HW2 needs the plane copied into the LCD window each frame), the clock + data link protocol on `$60000E` with the ESP32-C3 mock, then the storage RPCs.
