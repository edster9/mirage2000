# MirageMark, build by build

How fast the real board draws ([MirageMark](../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2026-12-30-cpu-only**: The CPU draws everything: board day 2, before the blitter (screens in the DDR3, L2 cache, direct window moves)

| Test | | 2026-12-30-cpu-only |
|---|---|---:|
| Large rectangles | Mpixel/s | 18 |
| Small rectangles | 1000/s | 35.45 |
| Patterns | Mpixel/s | 17.28 |
| Filled triangles | a second | 726 |
| Lines | 1000/s | 11.81 |
| Circles | 1000/s | 8.39 |
| Single pixels | 1000/s | 186.5 |
| Text | 1000 ch/s | 207 |
| Text on a colour | 1000 ch/s | 166.4 |
| Copies on the screen | Mpixel/s | 13.68 |
| Copies from memory | Mpixel/s | 10.59 |
| Cut-out images | a second | 875 |
| Scrolling | steps/s | 51 |
| True colour pictures | Mpixel/s | 11.19 |
| See-through pictures | Mpixel/s | 7.72 |
| Moving a window | steps/s | 138.6 |
| Opening a window | windows/s | 39.6 |
| (CPU: copying memory) | MB/s | 37.75 |
| **Total** (the first = 100) | | **100** |
