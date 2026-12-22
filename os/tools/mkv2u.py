#!/usr/bin/env python3
"""Wrap a raw OS binary (linked at $212088) into a TI Voyage 200 OS file (.v2u).

    mkv2u.py IMAGE.bin OUT.v2u

OS data layout (same field sequence as AMS and PedroM; the TI boot code
copies it to flash $212000 and takes the reset vectors from $212088):
    80 0F <len32>      total length (to the end of the code)
    80 11 08           product: Voyage 200
    80 21 03           OS version field
    ... name "Advanced Mathematics Software", date, 02 0D 40 + 64-byte header signature
    80 7F <len32>      code length
    CC CC CC CC        then the code: vector table first, at offset $88
    02 0D 40 <64 B>    OS signature

The signatures are left as zeros. The emulator does not check them; real
hardware will need the OS signed (Phase 4).
"""
import datetime
import struct
import sys

# Header fields $00-$83, as in PedroM-v2.9xu; the two lengths are patched.
HEADER = bytes.fromhex(
    "800f00000000" "801108" "802103" "8032384f" "80a102"
    "804d1d" + b"Advanced Mathematics Software".hex() +
    "032609041a07fded" "020d40" + "00" * 64 +
    "807f00000000"
)
assert len(HEADER) == 0x84, hex(len(HEADER))
SIG = b"\x02\x0d\x40" + bytes(64)


def build(code):
    if len(code) & 1:
        code += b"\xff"
    data = bytearray(HEADER + b"\xcc" * 4 + code + SIG)
    struct.pack_into(">I", data, 2, len(data) - 6 - len(SIG))
    struct.pack_into(">I", data, 0x80, len(data) - 0x84 - len(SIG))
    return bytes(data)


def tifl(data, name=b"basecode"):
    today = datetime.date.today()
    bcd = lambda v: int(str(v), 16)  # noqa: E731
    h = bytearray(0x4E)
    h[0:8] = b"**TIFL**"
    h[0x0C:0x10] = bytes([bcd(today.day), bcd(today.month), bcd(today.year // 100), bcd(today.year % 100)])
    h[0x10] = len(name)
    h[0x11:0x11 + len(name)] = name
    h[0x30] = 0x88          # device: Voyage 200
    h[0x31] = 0x23          # type: OS
    struct.pack_into("<I", h, 0x4A, len(data))
    return bytes(h) + data


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    code = open(argv[1], "rb").read()
    if len(code) < 8:
        sys.exit("image too small")
    out = tifl(build(code))
    open(argv[2], "wb").write(out)
    ssp, pc = struct.unpack(">II", code[:8])
    print(f"{argv[2]}: {len(out)} bytes, code {len(code)} bytes, SSP ${ssp:06X}, PC ${pc:06X}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
