#!/usr/bin/env python3
"""make_seeds.py - write the synthetic seed inputs of the fuzz targets (TC-20).

The seeds are made here, not copied from the corpus (ROM hygiene).
Usage: make_seeds.py OUT_FOLDER
Writes OUT_FOLDER/cart/* and OUT_FOLDER/xex/*.
"""
import os
import struct
import sys


def cart_file(ctype, data):
    return b"CART" + struct.pack(">II", ctype, sum(data) & 0xFFFFFFFF) + bytes(4) + data


def xex_seg(start, data, marker=False):
    head = b"\xff\xff" if marker else b""
    return head + struct.pack("<HH", start, start + len(data) - 1) + data


def main(out):
    pattern8 = bytes((i * 7 + 3) & 0xFF for i in range(8192))
    pattern16 = bytes((i * 13 + 1) & 0xFF for i in range(16384))
    seeds = {
        "cart/raw8k": pattern8,
        "cart/raw16k": pattern16,
        "cart/cart_std8": cart_file(1, pattern8),
        "cart/cart_std16": cart_file(2, pattern16),
        "cart/cart_short_header": b"CART" + bytes(8),
        "xex/one_seg": b"\xff\xff" + xex_seg(0x2000, bytes(range(16))),
        "xex/runad_initad": b"\xff\xff" + xex_seg(0x3000, b"\xa9\x00\x60")
        + xex_seg(0x02E2, b"\x00\x30", marker=True) + xex_seg(0x02E0, b"\x00\x30"),
        "xex/trailing": b"\xff\xff" + xex_seg(0x0600, b"\x60") + b"\x00\x01",
        "xex/one_byte_seg": b"\xff\xff" + xex_seg(0xBFFF, b"\xea"),
    }
    for name, data in seeds.items():
        path = os.path.join(out, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
    print("make_seeds: %d seeds in %s" % (len(seeds), out))
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
