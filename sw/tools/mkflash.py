#!/usr/bin/env python3
"""Mirage 2000: the flash chip's contents for the lab bench (sw/tools/mkflash.py).

  mkflash.py OUT.bin OFFSET KICK.kick

The real flash holds the FPGA's bitstream from address 0; the lab bench has none,
so that part stays erased (0xFF), and Kickstart goes at OFFSET (8 MB).
"""
import sys


def main() -> int:
    out, offset, kick = sys.argv[1], int(sys.argv[2], 0), sys.argv[3]
    image = open(kick, "rb").read()
    with open(out, "wb") as f:
        f.write(b"\xff" * offset)
        f.write(image)
    print(f"Flash image: Kickstart at 0x{offset:06X} ({len(image):,} bytes) -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
