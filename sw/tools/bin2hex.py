#!/usr/bin/env python3
"""Mirage 2000 — a binary file -> 32-bit words in hex, one per line, for Verilog's $readmemh.

    bin2hex.py boot.bin boot.hex [words]

Little-endian (the RISC-V's byte order): the first byte of the file is the
lowest byte of the first word. Padded with zeros to `words` (the ROM's size).
"""
import sys

src, dst = sys.argv[1], sys.argv[2]
words = int(sys.argv[3]) if len(sys.argv) > 3 else 0
data = open(src, "rb").read()
data += b"\0" * (-len(data) % 4)
n = len(data) // 4
if words and n > words:
    sys.exit(f"bin2hex: {src} is {len(data)} bytes, the ROM holds {words * 4}")
with open(dst, "w") as f:
    for i in range(max(n, words)):
        w = int.from_bytes(data[4 * i:4 * i + 4], "little") if i < n else 0
        f.write(f"{w:08x}\n")
