#!/usr/bin/env python3
"""Mirage 2000: wrap a kernel ELF (AROS's core.elf) into a KICK image (sw/tools/elf2kick.py).

  elf2kick.py IN.elf OUT.kick VERSION [OBJCOPY] [LOAD]

Our own Kickstart carries its 32-byte header inside (sw/kickstart/start.S). An
outside kernel like AROS's is linked to start right AFTER the header
(0x0780_0020: arch/riscv-mirage2000/kernel/ldscript.lds), and this tool puts the
header in front: "KICK", the version (major.minor), the load address (LOAD,
default 0x0780_0000: the top 8 MB of fast RAM), the entry point (the ELF's),
the size, and the Amiga checksum (sw/tools/mkkick.py explains it). If the ELF
starts more than 32 bytes in (a section's alignment can push it: AROS's .text
asks for 64), zeros fill the gap.
"""
import struct
import subprocess
import sys
import tempfile

MAGIC = 0x4B43494B  # "KICK"


def amiga_sum(data: bytes) -> int:
    s = 0
    for (w,) in struct.iter_unpack("<I", data):
        s += w
        if s > 0xFFFFFFFF:
            s = (s & 0xFFFFFFFF) + 1
    return s


def main() -> int:
    elf, out, version = sys.argv[1], sys.argv[2], sys.argv[3]
    objcopy = sys.argv[4] if len(sys.argv) > 4 else "riscv-none-elf-objcopy"
    load = int(sys.argv[5], 0) if len(sys.argv) > 5 else 0x07800000
    raw = open(elf, "rb").read()
    if raw[:4] != b"\x7fELF" or raw[4] != 1:
        sys.exit(f"{elf}: not a 32-bit ELF file")
    entry = struct.unpack_from("<I", raw, 0x18)[0]
    # The lowest address any loaded (PT_LOAD) segment starts at: the image's first byte.
    phoff, phentsize, phnum = struct.unpack_from("<I", raw, 0x1C)[0], *struct.unpack_from("<HH", raw, 0x2A)
    first = min(struct.unpack_from("<I", raw, phoff + i * phentsize + 8)[0]
                for i in range(phnum) if struct.unpack_from("<I", raw, phoff + i * phentsize)[0] == 1)
    with tempfile.NamedTemporaryFile() as tmp:
        subprocess.run([objcopy, "-O", "binary", elf, tmp.name], check=True)
        body = open(tmp.name, "rb").read()
    gap = first - load - 32
    if gap < 0:
        sys.exit(f"{elf}: starts at 0x{first:08X}, leaving no room for the header at 0x{load:08X}")
    body = b"\0" * gap + body
    body += b"\0" * (-len(body) % 4)
    major, minor = (int(x) for x in version.split("."))
    size = 32 + len(body)
    header = struct.pack("<8I", MAGIC, major << 16 | minor, load, entry, size, 0, 0, 0)
    image = bytearray(header + body)
    struct.pack_into("<I", image, 20, ~amiga_sum(image) & 0xFFFFFFFF)
    assert amiga_sum(image) == 0xFFFFFFFF
    open(out, "wb").write(image)
    print(f"KICK image: {elf} -> {out}: version {major}.{minor}, {size:,} bytes at 0x{load:08X}, "
          f"entry 0x{entry:08X}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
