#!/usr/bin/env python3
"""Pack a v200os program (V2X) from three links of the same program.

    mkv2x.py OUT.v2x ELF0 ELF1 ELF2

ELF0, ELF1 and ELF2 are the program linked at $0, $10000 and $20000
(os/apps/app.ld). Wherever the code or data holds an absolute address, the
three images differ by exactly the link address, so comparing them finds every
place the loader must fix up without parsing relocations. The result is checked
by rebuilding images 1 and 2 from image 0 and the list.

V2X layout, all big-endian:

    0   "V2X" 01       magic and format version
    4   image size     code + read-only data + data, even
    8   bss size       cleared by the loader after the image
    12  entry offset   v2x_main, from the start of the image
    16  fixup count    N
    20  image
        N offsets      each a 32-bit word in the image to add the load address to
"""
import os
import struct
import subprocess
import sys
import tempfile

CROSS = os.environ.get("CROSS", "m68k-elf-")
BASES = (0x0, 0x10000, 0x20000)


def symbols(elf):
    out = subprocess.run([CROSS + "nm", elf], capture_output=True, text=True, check=True).stdout
    syms = {}
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    return syms


def image(elf):
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, "img.bin")
        subprocess.run([CROSS + "objcopy", "-O", "binary", "-j", ".text", elf, out], check=True)
        with open(out, "rb") as f:
            return f.read()


def relocate(img, fixups, base):
    b = bytearray(img)
    for off in fixups:
        v = struct.unpack_from(">I", b, off)[0]
        struct.pack_into(">I", b, off, (v + base) & 0xFFFFFFFF)
    return bytes(b)


def main(argv):
    if len(argv) != 5:
        sys.exit(__doc__)
    out, elfs = argv[1], argv[2:]
    imgs = [image(e) for e in elfs]
    syms = [symbols(e) for e in elfs]
    for s, base in zip(syms, BASES):
        if s.get("v2x_main", -1) - base != syms[0].get("v2x_main", -2):
            sys.exit(f"mkv2x: {elfs[0]}: v2x_main missing or not linked at the expected address")
    img = imgs[0]
    if any(len(i) != len(img) for i in imgs):
        sys.exit("mkv2x: the three links differ in size")
    if len(img) & 1:
        img += b"\0"
        imgs = [i + b"\0" for i in imgs]

    delta = BASES[1] - BASES[0]
    fixups = []
    i = 0
    while i + 4 <= len(img):
        a, b = struct.unpack_from(">I", img, i)[0], struct.unpack_from(">I", imgs[1], i)[0]
        if (b - a) & 0xFFFFFFFF == delta:
            fixups.append(i)
            i += 4
        else:
            i += 2
    for im, base in zip(imgs[1:], BASES[1:]):
        if relocate(img, fixups, base) != im:
            sys.exit(f"mkv2x: link at ${base:X} is not image 0 plus fixups (unsupported address use)")

    bss = syms[0]["_bss_end"] - syms[0]["_bss_start"]
    entry = syms[0]["v2x_main"]
    head = b"V2X\x01" + struct.pack(">IIII", len(img), bss, entry, len(fixups))
    data = head + img + b"".join(struct.pack(">I", f) for f in fixups)
    with open(out, "wb") as f:
        f.write(data)
    print(f"{os.path.basename(out)}: {len(img)} bytes code+data, {bss} bss, {len(fixups)} fixups, {len(data)} bytes")


if __name__ == "__main__":
    main(sys.argv)
