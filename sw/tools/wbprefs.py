#!/usr/bin/env python3
"""Mirage 2000: our choices in Wanderer's preferences (sw/tools/wbprefs.py).

  wbprefs.py global.prefs      changes the file (a new one takes its place)

Drawer windows: the wallpaper FLOATS (moves with the icons) instead of being FIXED behind them.
With a fixed one, nothing on the screen can be moved when a drawer scrolls: AROS paints every
icon again at each step (seen on the board, day 2).
"""
import os
import struct
import sys

TILE_MODE = 0x9F100002                    # MUIA_IconWindowExt_ImageBackFill_BGTileMode
FLOAT, FIXED = 1, 2


def main() -> int:
    path = sys.argv[1]
    d = bytearray(open(path, "rb").read())
    at = d.find(struct.pack("<I", TILE_MODE), d.index(b"wanderer:viewsettings.Drawer"))
    if at < 0 or struct.unpack_from("<I", d, at + 4)[0] not in (FLOAT, FIXED):
        sys.exit(f"{path}: no tile mode for drawers: has the file's format changed?")
    struct.pack_into("<I", d, at + 4, FLOAT)
    with open(path + ".new", "wb") as f:    # (not in place: on our card's tree the file is a hard link)
        f.write(d)
    os.replace(path + ".new", path)
    print(f"{path}: the drawers' wallpaper floats")
    return 0


if __name__ == "__main__":
    sys.exit(main())
