#!/usr/bin/env python3
"""Mirage 2000: finish a Kickstart image (sw/tools/mkkick.py).

  mkkick.py IN.bin OUT.kick

IN.bin is Kickstart as objcopy made it (the header first: sw/kickstart/start.S).
This checks the header's size against the file and fills in the checksum word,
the Amiga's way: the sum of all 32-bit words, with every overflow carried back
into the sum, must come to 0xFFFFFFFF. With the checksum word at 0 the sum is S;
adding NOT S makes it S + ~S = 0xFFFFFFFF (no overflow, so no carry).
"""
import struct
import sys

MAGIC = 0x4B43494B  # "KICK"


def amiga_sum(data: bytes) -> int:
    s = 0
    for (w,) in struct.iter_unpack("<I", data):
        s += w
        if s > 0xFFFFFFFF:
            s = (s & 0xFFFFFFFF) + 1  # the end-around carry
    return s


def main() -> int:
    src, dst = sys.argv[1], sys.argv[2]
    data = bytearray(open(src, "rb").read())
    magic, version, load, entry, size, checksum = struct.unpack_from("<6I", data, 0)
    if magic != MAGIC:
        sys.exit(f"{src}: no KICK header")
    if size != len(data) or size % 4:
        sys.exit(f"{src}: the header says {size} bytes, the file has {len(data)}")
    struct.pack_into("<I", data, 20, 0)
    struct.pack_into("<I", data, 20, ~amiga_sum(data) & 0xFFFFFFFF)
    assert amiga_sum(data) == 0xFFFFFFFF
    open(dst, "wb").write(data)
    print(f"Kickstart {version >> 16}.{version & 0xFFFF}: {size:,} bytes at 0x{load:08X}, "
          f"entry 0x{entry:08X}, checksum 0x{struct.unpack_from('<I', data, 20)[0]:08X}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
