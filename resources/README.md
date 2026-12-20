# Resources

Reference material for the emulator and OS. Large third-party clones are gitignored; re-fetch them with the commands below.

## In the repo

- `pedrom/pedrom.zip`: PedroM 0.83 (GPL), free replacement OS by PpHd. Extract with `unzip pedrom/pedrom.zip -d pedrom/`.
  - `PedroM-v2.9xu` is the Voyage 200 build: our first boot target in the emulator (no TI ROM needed).
  - `src/Boot.asm`, `Vectors.asm`, `Ints.asm`, `Link.asm`, `Flash.asm`: how a working OS drives the real hardware.

## ROM images (gitignored, never commit)

- `mame_rom/v200.zip`: MAME `v200` ROM set, two full 4 MB flash images, both matching MAME's SHA1s:
  - `voyage200v209.rom` (AMS 2.09), SHA1 `818b919058ba3bd7d15604f11fff6740010d07fc`
  - `voyage200v310.rom` (AMS 3.10, 07/18/2005), SHA1 `39cdb9932f314ff792b1cc5e3fe041d98b9fd101`
  - Layout: OS image at offset `0x12000` (flash `0x212000`). The 64 KB boot sector holds **no real boot code**: only 288 bytes, a copy of the OS vector table at `0x000` (so the cold reset vector at `$200000` points straight into AMS at `$212188`) and a TiEmu-style hardware parameter block at `0x100` (hardware ID 8 = V200, revision 2). These images were built from OS upgrade files the way TiEmu's `images.c` does it. Real boot code needs a dump of our own unit.
  - Use: AMS as the hardest compatibility test for the emulator. TI copyright: never commit or publish. The legal long-term source is a dump of our own unit (TiLP over a link cable).

## Reference clones (gitignored, `resources/reference/`)

| Path | Source | Commit | Use |
|---|---|---|---|
| `tiemu/` | `git clone --depth 1 https://github.com/debrouxl/tiemu.git` | `2b8df92` (2024-09-08) | Behavioural spec. Hardware model in `tiemu/trunk/src/core/ti_hw/` (about 6k lines: `ports.c`, `memv2.c`, `flash.c`, `dbus.c`, `kbd.c`, `gscales.c`, `hwprot.c`). |
| `tiemu/tiemu/trunk/misc/iodefs_v200_hw2.txt`, `memmap_v200_hw2.txt` | same | | V200 HW2 I/O port bit map and memory map. |
| `tiemu/tiemu/trunk/docs/ti_hw/misc/J89hw.txt` | same | | Johan Eilert's hardware programming doc (ports, interrupts, LCD, link, protection). |
| `tiemu/tiemu/trunk/docs/ti_hw/tie/IO-PORTS.TXT`, `flash/EEPROM Programming.htm` | same | | Port list; flash command sequences. |
| `tiemu/hwguide/trunk/TI HW guide.odt` | same | | TiEmu authors' hardware guide. |
| `gcc4ti/` | `git clone --depth 1 https://github.com/debrouxl/gcc4ti.git` | `4cb128b` (2025-03-14) | SDK, headers, hardware-related examples. |
| `mame/ti89.cpp` | `curl -sSLO https://raw.githubusercontent.com/mamedev/mame/master/src/mame/ti/ti89.cpp` | master 2026-12-20 | Second opinion on HW2 behaviour (no link port). |

## To get manually

- Motorola **M68000 Family Programmer's Reference Manual** (`M68000PRM.pdf`) and **M68000 User's Manual** (`MC68000UM.pdf`), from NXP's site (their server blocks scripted downloads). These are the CPU spec: instruction semantics, exceptions, and cycle timings.
- Sharp `LH28F320` flash datasheet (command set and status register; TiEmu's `flash.c` covers what the OS uses).
