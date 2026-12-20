#!/usr/bin/env python3
"""Render the V200 LCD buffer from a RAM dump to PNG.
Usage: lcd2png.py ram.bin out.png [base=0x4C00] [scale=3]
The V200 LCD is 240x128, 1 bit per pixel, 30 bytes per row, MSB = leftmost.
"""
import struct, sys, zlib

ram = open(sys.argv[1], 'rb').read()
out = sys.argv[2]
base = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0x4C00
scale = int(sys.argv[4]) if len(sys.argv) > 4 else 3
W, H, STRIDE = 240, 128, 30
on, off = (0x22, 0x2A, 0x22), (0xB8, 0xC4, 0xA8)   # STN-ish green-grey

raw = bytearray()
for y in range(H):
    row = bytearray()
    for x in range(W):
        bit = (ram[base + y * STRIDE + x // 8] >> (7 - x % 8)) & 1
        row += bytes(on if bit else off) * scale
    for _ in range(scale):
        raw += b'\x00' + row

def chunk(tag, data):
    c = struct.pack('>I', len(data)) + tag + data
    return c + struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF)

png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W * scale, H * scale, 8, 2, 0, 0, 0))
png += chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b'')
open(out, 'wb').write(png)
