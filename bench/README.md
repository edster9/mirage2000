# MirageMark, build by build

How fast the real board draws ([MirageMark](../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2026-12-30-cpu-only**: The CPU draws everything: board day 2, before the blitter (screens in the DDR3, L2 cache, direct window moves)
- **2026-12-30b-bella**: Bella, the blitter, draws: fills, copies, cut-outs, text and patterns (the driver waits for each job)
- **2026-12-31-tear-free**: Windows move without tearing, AROS of 2026-12-31 (187 upstream changes) without atomic instructions or memory barriers

| Test | | 2026-12-30-cpu-only | 2026-12-30b-bella | 2026-12-31-tear-free |
|---|---|---:|---:|---:|
| Large rectangles | Mpixel/s | 18 | 206.8 (11.5x) | 206.6 (11.5x) |
| Small rectangles | 1000/s | 35.45 | 35.05 (1.0x) | 34.05 (1.0x) |
| Patterns | Mpixel/s | 17.28 | 162.1 (9.4x) | 160.4 (9.3x) |
| Filled triangles | a second | 726 | 1358 (1.9x) | 1354 (1.9x) |
| Lines | 1000/s | 11.81 | 12 (1.0x) | 12.28 (1.0x) |
| Circles | 1000/s | 8.39 | 8.38 (1.0x) | 8.55 (1.0x) |
| Single pixels | 1000/s | 186.5 | 185.1 (1.0x) | 131.4 (0.7x) |
| Text | 1000 ch/s | 207 | 407.7 (2.0x) | 404.2 (2.0x) |
| Text on a colour | 1000 ch/s | 166.4 | 408.6 (2.5x) | 404.2 (2.4x) |
| Copies on the screen | Mpixel/s | 13.68 | 102.4 (7.5x) | 98.28 (7.2x) |
| Copies from memory | Mpixel/s | 10.59 | 88.74 (8.4x) | 90.15 (8.5x) |
| Cut-out images | a second | 875 | 7725 (8.8x) | 7585 (8.7x) |
| Scrolling | steps/s | 51 | 415 (8.1x) | 399 (7.8x) |
| True colour pictures | Mpixel/s | 11.19 | 11.11 (1.0x) | 11.11 (1.0x) |
| See-through pictures | Mpixel/s | 7.72 | 7.7 (1.0x) | 7.73 (1.0x) |
| Moving a window | steps/s | 138.6 | 633.7 (4.6x) | 549 (4.0x) |
| Opening a window | windows/s | 39.6 | 91 (2.3x) | 86 (2.2x) |
| (CPU: copying memory) | MB/s | 37.75 | 37.5 (1.0x) | 37.5 (1.0x) |
| **Total** (the first = 100) | | **100** | **282** | **272** |
