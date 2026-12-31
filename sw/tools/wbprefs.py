#!/usr/bin/env python3
"""Mirage 2000: our choices in Wanderer's and Zune's preferences (sw/tools/wbprefs.py).

  wbprefs.py SYS/Wanderer/global.prefs Zune/global.prefs      changes the files (new ones take their places)

Drawer windows: the wallpaper FLOATS (moves with the icons) instead of being FIXED behind them.
With a fixed one, nothing on the screen can be moved when a drawer scrolls: AROS paints every
icon again at each step (seen on the board, day 2).

Windows made with Zune (Wanderer's too): SMART refresh. What another window hides is kept in memory (one bitmap
per window: AROS's rom/hyperlayers) and put back when it moves away; with AROS's default, simple refresh, each
program has to paint it again. (It wasn't the cure for the copy of a window that trailed behind it when dragged:
that was layers.library, which copied the window ten times for every step.)
"""
import os
import struct
import sys

TILE_MODE = 0x9F100002                    # MUIA_IconWindowExt_ImageBackFill_BGTileMode
FLOAT, FIXED = 1, 2


WINDOW_REFRESH = 0x404                    # MUICFG_Window_Refresh
SMART = 0


def replace(path: str, data: bytes) -> None:
    with open(path + ".new", "wb") as f:    # (not in place: on our card's tree the file is a hard link)
        f.write(data)
    os.replace(path + ".new", path)


def wanderer(path: str) -> None:
    d = bytearray(open(path, "rb").read())
    at = d.find(struct.pack("<I", TILE_MODE), d.index(b"wanderer:viewsettings.Drawer"))
    if at < 0 or struct.unpack_from("<I", d, at + 4)[0] not in (FLOAT, FIXED):
        sys.exit(f"{path}: no tile mode for drawers: has the file's format changed?")
    struct.pack_into("<I", d, at + 4, FLOAT)
    replace(path, d)
    print(f"{path}: the drawers' wallpaper floats")


def zune(path: str) -> None:
    """An IFF file; its chunk MUIC: entries of an id, a length, the data."""
    d = open(path, "rb").read()
    at = d.index(b"MUIC")
    size, = struct.unpack_from(">I", d, at + 4)
    if d[:4] != b"FORM" or d[8:12] != b"PREF" or at + 8 + size != len(d) or size & 1:
        sys.exit(f"{path}: not the file we know: has its format changed?")
    i, kept = at + 8, b""
    while i < len(d):
        key, n = struct.unpack_from(">II", d, i)
        if key != WINDOW_REFRESH: kept += d[i:i + 8 + n]
        i += 8 + n
    kept += struct.pack(">III", WINDOW_REFRESH, 4, SMART)
    kept += b"\0" * (len(kept) & 1)
    body = d[8:at] + b"MUIC" + struct.pack(">I", len(kept)) + kept
    replace(path, b"FORM" + struct.pack(">I", len(body)) + body)
    print(f"{path}: windows keep what's hidden (smart refresh)")


def main() -> int:
    wanderer(sys.argv[1])
    zune(sys.argv[2])
    return 0


if __name__ == "__main__":
    sys.exit(main())
