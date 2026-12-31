# v200os

A minimal bare-metal OS for the TI Voyage 200 (HW2), written in C and 68000 assembly. Phase 2 of the project; it runs in the project emulator (`../emulator`).

## Build and run

```sh
brew install m68k-elf-gcc          # GCC 16.2 + binutils 2.47, about 180 MB
make -C os                         # -> build/os/v200os.v2u (and .elf, .bin, .map), build/apps/*.v2x
./build/emu/v200emu build/os/v200os.v2u --seconds 2 --shot build/os/boot.png
python3 os/tests/test_os.py        # 81 tests, through the emulator's control server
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

## O3 (2026-12-23): files and programs on the C3

- **Files** (`src/file.c`): `file_read`, `file_write` and `file_delete` over V2L READ, WRITE and DELETE, any length (split into 1 KB requests). Shell: `put NAME TEXT` (the rest of the line plus a newline), `save NAME ADDR LEN` (memory to a file, hex), `rm NAME`. `save` of 4 KB takes about 650 ms in wire mode (about 6.3 KB/s).
- **Programs** (`run NAME [ARG]`, `src/exec.c`): a program is a V2X file. The loader reads it into the free RAM above the OS's bss (up to `$03DFFF`, 8 KB kept for the stack; about 210 KB), adds the load address at every place listed in the file, clears the bss and calls `v2x_main(os, arg)`. The return value is shown as `exit N` when it is not 0. Afterwards grayscale is switched off and the text repainted, in case the program changed the screen.
- **Program interface** (`src/api.h`, version 1): console, keys (`getkey`, `waitkey`), the tick counter, the LCD and grayscale planes, `idle`, and the file functions. Fields are only ever added at the end.
- **Writing a program:** put `apps/NAME.c` here with `V2X_ENTRY int v2x_main(const struct v2os_api *os, const char *arg)`; `make -C os` builds `build/apps/NAME.v2x`. Copy it to the C3's card (for the mock: the `--sd` folder) and type `run NAME.v2x`. Programs get `memcpy` and friends from `src/lib.c` and the 68000 maths helpers from libgcc.
- **V2X format** (`tools/mkv2x.py`): each program is linked at `$0`, `$10000` and `$20000`; wherever the three images differ by exactly the link address, the program holds an absolute address. That gives the fix-up list without parsing ELF relocations, and the tool checks it by rebuilding the other two images from the first. Header: `"V2X" 01`, image size, bss size, entry offset, fix-up count (all 32-bit big-endian), then the image, then the fix-up offsets.
- **Examples:** `apps/hello.c` (argument, data with pointers, bss, writes `hello.out`, returns 42) and `apps/life.c` (Game of Life on a 120x64 grid of 2x2 pixels, about 230 ms per generation; `run life.v2x N` stops after N generations, the test checks the population against a Python model).
- A program that hangs can only be stopped by resetting the calculator for now.

## M1 (`v200os 0.4`, 2026-12-31): 60x21 VT100 console, input, ON unwind

- **Console** (`src/console.c`, `src/font4x6.c`): defaults to **60×21** (4×6 cell) with `font [40|60]` to switch back to 40×16 (6×8 cell). Minimal VT100/ANSI CSI parser (`\r`, `\t`, `ESC[H`, `ESC[r;cH`, `ESC[2J`, `ESC[K`, `ESC[A/B/C/D`, `ESC[0m`/`ESC[7m` inverse video, `ESC[?25h/l`).
- **Keyboard** (`src/kbd.c`): key repeat (~375 ms delay, 16 Hz rate), `DIAMOND` as `Ctrl` (`DIAMOND+C` sets `kbd_break` and prints `^C` at the prompt), `2ND+SPACE` as Tab (`\t`).
- **Grayscale RAM** (`src/gray.h`): the two 3,840-byte planes moved out of kernel `.bss` to fixed addresses `$3C200` and `$3D100` (right below `STACK_RESERVE`).
- **`ON`-key unwind** (`src/crt0.S`, `src/exec.c`): `irq6_entry` + `v2_setjmp`/`v2_longjmp` interrupts hung V2X programs cleanly and returns to the prompt (`interrupted`). Test app: `apps/hang.c`.

## M2 (`v200os 0.5`, 2026-12-31): RTC, `/home` Flash FS, VFS & FDs

- **RTC** (`src/rtc.c`, `src/irq.c`): 1 Hz hardware clock via Auto-Int 3; shell command `date [SEC]`.
- **NOR Flash driver** (`src/flash.c`, `src/crt0.S`): `flash_prot_unlock`/`flash_prot_lock` in `.text.boot` (`$212000-$217FFF`); `flash_ram_erase`/`flash_ram_prog_word` executed from RAM (`.data`), with a hard bounds guard refusing writes/erases outside `$280000-$5FFFFF`.
- **`/home` Flash FS** (`src/flashfs.c`): zero-RAM-table log-structured filesystem (`V2F1` headers, commit/alive flags, sector reclamation, `mkfs`).
- **`/tmp` RAMFS** (`src/ramfs.c`): 4 slots × 1 KB (4 KB `.bss`).
- **VFS & FDs** (`src/vfs.c`): 16 file descriptors (`0/1/2` = `/dev/tty`), `cwd` (default `/home`), mounts `/home`, `/tmp`, `/mnt/pi` (V2L), `/dev/tty`, `/dev/null`, `/bin`. Shell commands: `pwd`, `cd [DIR]`, `ls [DIR]`, `cat PATH`, `put PATH TEXT`, `save PATH ADDR LEN`, `rm PATH`, `run PATH [ARG]`, `mkfs`.
- **`v2os_api` v2** (`src/api.h`): preserves all v1 fields and appends `rtc_now`, `rtc_set`, `open`, `close`, `read`, `write`, `lseek`, `unlink`.

## M3–M5 (`v200os 0.6`–`0.8`, 2026-12-31): `vsh`, coreutils, `vi`, `as68k`, `cc`

- **M3 (`v200os 0.6`):** Flash-XIP `applets[]` table (`src/applets.c`) and `vsh` shell (`src/shell.c`): history ring (Up/Down), line editing (Left/Right/Ctrl-A/Ctrl-E), Tab completion, `<`/`>`/`>>` redirection, sequential `/tmp/_p0`/`_p1` pipes (`|`), direct `./prog` V2X exec, coreutils (`echo`, `head`, `tail`, `cp`, `mv`, `grep`, `wc`, `hexdump`, `df`, `free`, `uname`).
- **M4 (`v200os 0.7`):** Mini-Vim modal editor (`src/vi.c`): 64 KB gap buffer + 32 KB undo + 1 KB yank in the exec arena, Normal/Insert/Command/Search modes, inverted VT100 status bar, auto-indent.
- **M5 (`v200os 0.8`):** On-device 2-pass 68000 assembler (`src/as68k.c`, `as SRC [-o OUT.V2X]`) + single-pass C-subset compiler (`src/cc.c`, `cc [-S] SRC.C [-o OUT.V2X]`) emitting relocatable `.v2x` binaries with built-in `v2os_api` v2 wrappers (`puts`, `putc`, `print_dec`, `print_hex`, `open`/`read`/`write`/`close`/`unlink`, `rtc_now`). All tables/buffers live in the exec arena.

## Memory map

| Range | Use |
|---|---|
| `$000000-$0000FF` | vector table (copied from flash at boot) |
| `$004C00-$005BFF` | LCD window (the HW2 LCD controller snoops writes here) |
| `$005C00-` | `.data` (incl. flash RAM trampolines) and `.bss` (~13.5 KB total) |
| after `.bss` to `$03DFFF` | programs loaded by `run` (`about` shows the exact range); grayscale planes at `$3C200`/`$3D100` |
| `$03E000-$03FFFF` | stack (8 KB kept, starts at `$40000`, growing down) |
| `$212000-$27FFFF` | OS & XIP applets in flash (`$88`-byte TI header, then vector table at `$212088`) |
| `$280000-$5FFFFF` | `/home` NOR flash filesystem (56 × 64 KB sectors, 3.5 MB) |

## OS file format

`tools/mkv2u.py` wraps the linked binary in the TI OS header (same field sequence as AMS and PedroM: total length, product `08` = Voyage 200, version, name, date, header signature; then the code length, `CC CC CC CC`, the code, and the trailing OS signature) and the `**TIFL**` file header (device `$88`, type `$23`). Both signatures are zeros: the emulator does not check them, real hardware will need the OS signed (Phase 4).

## Next

Milestones 1–5 are complete (`v200os 0.8`, 81/81 OS tests passing). Next: port `digipet-c89` onto `/home` + RTC, optional interactive SDL window for `v200emu`, and M6 Pwntatske (Pi Zero 2 W) `v2l-daemon` integration over USB OTG + SilverLink.
