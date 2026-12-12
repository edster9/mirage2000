#!/usr/bin/env python3
# ============================================================================
# Mirage 2000 — the console font (sw/tools/make_font.py)
# ============================================================================
# From the Mirage 64 (its sw/tools/make_video_data.py, the font part): 256
# characters of 8 x 16 pixels in the IBM PC's "code page 437" order (ASCII +
# box drawing, blocks, card suits, Greek letters ...), one byte per row, bit 7
# = the left pixel. The glyphs come from u_vga16 by Dmitry Bolkhovityanov
# (MIT-style license, third_party/fonts/u_vga16/LICENSE.txt), a faithful
# re-creation of the VGA text font; the few characters it lacks are composed
# from relatives or drawn by hand below.
#
#   python3 sw/tools/make_font.py <font.psf.gz> <out.c> <out.bin>
#
# out.c: `const unsigned char font8x16[4096]`, built into Kickstart (the console
# draws its text with it); out.bin: the same bytes, for the lab bench's tests.
# ============================================================================
import gzip
import os
import struct
import sys

# ---- Code page 437: which character each code 0..255 shows -------------------
LOW = "\u0000☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼"   # codes 0..31 as PC pictures


def cp437(code):
    if code < 32:
        return LOW[code]
    if code == 127:
        return "⌂"
    return bytes([code]).decode("cp437")


# ---- Glyphs the font doesn't have: 16 bytes each, top row first -------------------
def rows(*b):
    return bytes(b) + bytes(16 - len(b))

HAND = {
    "☺": rows(0x00, 0x00, 0x7E, 0x81, 0xA5, 0x81, 0x81, 0xBD, 0x99, 0x81, 0x81, 0x7E),
    "☻": rows(0x00, 0x00, 0x7E, 0xFF, 0xDB, 0xFF, 0xFF, 0xC3, 0xE7, 0xFF, 0xFF, 0x7E),
    "♥": rows(0x00, 0x00, 0x00, 0x00, 0x6C, 0xFE, 0xFE, 0xFE, 0xFE, 0x7C, 0x38, 0x10),
    "♣": rows(0x00, 0x00, 0x00, 0x18, 0x3C, 0x3C, 0xE7, 0xE7, 0xE7, 0x18, 0x18, 0x3C),
    "♠": rows(0x00, 0x00, 0x00, 0x18, 0x3C, 0x7E, 0xFF, 0xFF, 0x7E, 0x18, 0x18, 0x3C),
    "◘": bytes([0xFF] * 6 + [0xE7, 0xC3, 0xC3, 0xE7] + [0xFF] * 6),
    "○": rows(0x00, 0x00, 0x00, 0x00, 0x00, 0x3C, 0x66, 0x42, 0x42, 0x66, 0x3C),
    "◙": bytes([0xFF] * 5 + [0xC3, 0x99, 0xBD, 0xBD, 0x99, 0xC3] + [0xFF] * 5),
    "♂": rows(0x00, 0x00, 0x1E, 0x0E, 0x1A, 0x32, 0x78, 0xCC, 0xCC, 0xCC, 0xCC, 0x78),
    "♀": rows(0x00, 0x00, 0x3C, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x18, 0x7E, 0x18, 0x18),
    "♪": rows(0x00, 0x00, 0x3F, 0x33, 0x3F, 0x30, 0x30, 0x30, 0x30, 0x70, 0xF0, 0xE0),
    "♫": rows(0x00, 0x00, 0x7F, 0x63, 0x7F, 0x63, 0x63, 0x63, 0x63, 0x67, 0xE7, 0xE6, 0xC0),
    "☼": rows(0x00, 0x00, 0x00, 0x18, 0x18, 0xDB, 0x3C, 0xE7, 0x3C, 0xDB, 0x18, 0x18),
    "►": rows(0x00, 0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFE, 0xF8, 0xF0, 0xE0, 0xC0, 0x80),
    "◄": rows(0x00, 0x02, 0x06, 0x0E, 0x1E, 0x3E, 0xFE, 0x3E, 0x1E, 0x0E, 0x06, 0x02),
    "↕": rows(0x00, 0x00, 0x18, 0x3C, 0x7E, 0x18, 0x18, 0x18, 0x7E, 0x3C, 0x18),
    "▬": rows(0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFE, 0xFE, 0xFE, 0xFE),
    "↨": rows(0x00, 0x00, 0x18, 0x3C, 0x7E, 0x18, 0x18, 0x18, 0x7E, 0x3C, 0x18, 0x7E),
    "∟": rows(0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xC0, 0xC0, 0xFE),
    "↔": rows(0x00, 0x00, 0x00, 0x00, 0x00, 0x28, 0x6C, 0xFE, 0x6C, 0x28),
    "⌂": rows(0x00, 0x00, 0x00, 0x00, 0x10, 0x38, 0x6C, 0xC6, 0xC6, 0xC6, 0xFE),
    # Block elements: exact geometric shapes.
    "▀": bytes([0xFF] * 8 + [0x00] * 8),
    "▄": bytes([0x00] * 8 + [0xFF] * 8),
    "▌": bytes([0xF0] * 16),
    "▐": bytes([0x0F] * 16),
    "▓": bytes([0xDD, 0x77] * 8),
}


def load_psf(path):
    """A Linux console font: glyph bitmaps + a table of which Unicode characters each one shows."""
    d = gzip.open(path).read()
    table = {}
    if d[:2] == b"\x36\x04":                                     # PSF version 1
        mode, height = d[2], d[3]
        n = 512 if mode & 1 else 256
        glyphs = [d[4 + i * height: 4 + (i + 1) * height] for i in range(n)]
        p, g = 4 + n * height, 0
        while mode & 2 and p + 1 < len(d) and g < n:
            v = struct.unpack_from("<H", d, p)[0]
            p += 2
            if v == 0xFFFF:
                g += 1
            elif v != 0xFFFE:
                table.setdefault(chr(v), g)
        return height, glyphs, table
    _, _, hsize, _, n, gsize, height, _ = struct.unpack_from("<8I", d, 0)   # PSF version 2
    glyphs = [d[hsize + i * gsize: hsize + (i + 1) * gsize] for i in range(n)]
    for g, entry in enumerate(d[hsize + n * gsize:].split(b"\xff")[:n]):
        for ch in entry.split(b"\xfe")[0].decode("utf-8", "ignore"):
            table.setdefault(ch, g)
    return height, glyphs, table


def mirror(glyph):
    # Flip left-right within the 7 columns VGA letters use (column 8 is spacing).
    return bytes(int(f"{b >> 1:07b}"[::-1], 2) << 1 for b in glyph)


def with_ring(glyph):
    # Replace the accent (the block of rows at the top, above the first empty
    # row) with a small ring: a with umlaut -> a with ring.
    first = next(i for i in range(16) if glyph[i])
    rows = []
    for i in range(first, 16):
        if not glyph[i]:
            break
        rows.append(i)
    out = bytearray(glyph)
    ring = {1: [0x38], 2: [0x38, 0x38], 3: [0x38, 0x6C, 0x38]}.get(len(rows), [0x38, 0x6C, 0x38])
    for i, r in zip(rows, ring):
        out[i] = r
    return bytes(out)


def compose(ch, glyph_of):
    # Accented letters this font lacks, made from ones it has.
    if ch == "ì": return mirror(glyph_of("í"))
    if ch == "ò": return mirror(glyph_of("ó"))
    if ch == "å": return with_ring(glyph_of("ä"))
    if ch == "Å": return with_ring(glyph_of("Ä"))
    return None


def main():
    psf, out_c, out_bin = sys.argv[1], sys.argv[2], sys.argv[3]
    height, glyphs, table = load_psf(psf)
    assert height == 16, "need an 8x16 font"
    font, missing = bytearray(), []
    glyph_of = lambda c: glyphs[table[c]]
    for code in range(256):
        ch = cp437(code)
        if ch in table:
            font += glyphs[table[ch]]
        elif ch in HAND:
            font += HAND[ch]
        elif compose(ch, glyph_of):
            font += compose(ch, glyph_of)
        else:
            font += bytes(16)
            if code:
                missing.append(code)
    with open(out_bin, "wb") as f:
        f.write(font)
    with open(out_c, "w") as f:
        f.write("/* Generated by sw/tools/make_font.py from u_vga16 (third_party/fonts/u_vga16: MIT-style license).\n"
                " * 256 characters (code page 437) x 16 rows; bit 7 = the left pixel. */\n")
        f.write("const unsigned char font8x16[4096] = {\n")
        for i in range(0, len(font), 16):
            f.write("    " + ", ".join(f"0x{b:02X}" for b in font[i:i + 16]) + ",\n")
        f.write("};\n")
    print(f"font: {len(font)} bytes ({len(missing)} blank: {missing}) -> {out_c}, {out_bin}")


if __name__ == "__main__":
    main()
