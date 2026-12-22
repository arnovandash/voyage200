# v200os

A minimal bare-metal OS for the TI Voyage 200 (HW2), written in C and 68000 assembly. Phase 2 of the project; it runs in the project emulator (`../emulator`).

## Build and run

```sh
brew install m68k-elf-gcc          # GCC 16.2 + binutils 2.47, about 180 MB
make -C os                         # -> build/os/v200os.v2u (and .elf, .bin, .map)
./build/emu/v200emu build/os/v200os.v2u --seconds 2 --shot build/os/boot.png
python3 os/tests/test_os.py        # 25 tests, through the emulator's control server
```

Interactive: `./build/emu/v200emu build/os/v200os.v2u --serve build/v200.sock`, then `python3 tools/v200ctl.py build/v200.sock "run 1" "type help" "press ENTER" "wait 0.3"` and `--ascii` to look at the screen.

## What it does (O1, 2026-12-22)

- Boot code (`src/crt0.S`): screen off, Protection unlock (the TI pattern, from the first 24 KB of the OS), all flash and RAM executable, no wait states, LCD window at `$4C00`, clear RAM, vector table to RAM, data copy, Protection locked again, then `kmain`.
- Every unexpected exception shows a crash screen (name, vector, PC, SR, access address for bus/address errors).
- 256 Hz tick (auto-int 1). Keyboard: the 10x8 matrix is scanned every 2nd tick (128 Hz), debounced over two scans, with SHIFT (capitals) and a 2ND layer that is this OS's own choice (`src/kbd.c`).
- Text console: 40 x 16 characters with a 5x7 font drawn for this project (`tools/font5x7.txt`, 8 rows for descenders, generated into `src/font.c`). The text is also kept in RAM (`console_text`) so tests and debuggers can read the screen as text.
- Shell: `help`, `about`, `uptime`, `mem ADDR [LEN]`, `poke ADDR BYTE`, `clear`, `off` (screen off, CPU asleep via `$600005`, ON wakes it).
- Idles with `STOP #$2000` between interrupts (about 84% idle at the prompt in the emulator).

## O2 (2026-12-22): grayscale and the link

- **Grayscale** (`src/gray.c`, `src/gray_copy.S`): two planes, light shown 1 frame in 3 and dark 2 in 3, so shade = light + 2 x dark. HW2's LCD controller keeps its own copy of the screen (filled by snooping writes to `$4C00`), so each LCD frame the next plane is copied into the window: frame starts are seen by polling `$70001D:7` from the 256 Hz tick, and the copy uses `movem` (48 bytes per instruction pair, about 18,000 cycles, roughly 14% of the CPU at 90 Hz). `gray` shows a 4-shade test card until a key is pressed. Verified in the emulator: bands average to exactly 0, 4, 8 and 12 twelfths.
- **Link** (`src/link.c`, `src/link_wire.S`, protocol in `../docs/link-protocol.md`): V2L request/response packets with CRC-16 over TI's own 4-step bit handshake, in **wire mode** (the CPU drives `$60000E`; inner loops in assembly) or **engine mode** (TI's link hardware, `$60000F`). Commands: `link [wire|engine]`, `ping [N]`, `info`, `ls`, `cat NAME`. Against the C3 mock (`../esp32/mock/c3mock.py`), measured in the emulator (68000 timing exact, mock answering instantly): wire mode about **6.1 KB/s**; engine mode about 13 KB/s, but that figure is only the emulator's assumed byte-engine speed. With a slow device (5 to 300 µs per step) wire mode still works, at about 0.4 KB/s. Profile of wire mode: about 70% in the bit handshake (about 175 cycles per bit), so the CPU, not the protocol, sets the ceiling; the plan's 30 to 80 KB/s is not reachable this way.
- Keyboard scan reads all rows at once first and skips the per-row scan when nothing is down; `memcpy`/`memmove`/`memset` copy 4 bytes at a time on even addresses.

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

Load and run programs from the C3's SD card (`EXEC`), `WRITE`, then the first real C3 firmware speaking V2L (needs the link line voltage measured first).
