# MirageMark, build by build

How fast the real board draws ([MirageMark](../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2026-12-30-cpu-only**: The CPU draws everything: board day 2, before the blitter (screens in the DDR3, L2 cache, direct window moves)
- **2026-12-30b-bella**: Bella, the blitter, draws: fills, copies, cut-outs, text and patterns (the driver waits for each job)
- **2026-12-31-tear-free**: Windows move without tearing, AROS of 2026-12-31 (187 upstream changes) without atomic instructions or memory barriers
- **2026-12-31b-fetch-ahead**: The second-level cache fetches ahead: the CPU reads and copies main memory in order 1.5 to 2 times as fast
- **2027-01-01b-blending**: Bella blends: true-colour pictures, see-through pictures and smooth text
- **2027-01-01c-side-by-side**: The CPU and Bella side by side: it gives her a job and goes on
- **2027-01-01d-lines**: Lines and circles straight into memory
- **2027-01-01e-small-jobs**: Small jobs: the cache kept, lean locks, Bella from 8 x 8 pixels on

| Test | | 2026-12-30-cpu-only | 2026-12-30b-bella | 2026-12-31-tear-free | 2026-12-31b-fetch-ahead | 2027-01-01b-blending | 2027-01-01c-side-by-side | 2027-01-01d-lines | 2027-01-01e-small-jobs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Large rectangles | Mpixel/s | 18 | 206.8 (11.5x) | 206.6 (11.5x) | 206.5 (11.5x) | 205.3 (11.4x) | 217.3 (12.1x) | 217.3 (12.1x) | 217.6 (12.1x) |
| Small rectangles | 1000/s | 35.45 | 35.05 (1.0x) | 34.05 (1.0x) | 33.9 (1.0x) | 32.3 (0.9x) | 31.75 (0.9x) | 31.7 (0.9x) | 109.5 (3.1x) |
| Patterns | Mpixel/s | 17.28 | 162.1 (9.4x) | 160.4 (9.3x) | 160.8 (9.3x) | 158.9 (9.2x) | 194.3 (11.2x) | 194.6 (11.3x) | 194.5 (11.3x) |
| Filled triangles | a second | 726 | 1358 (1.9x) | 1354 (1.9x) | 1362 (1.9x) | 1326 (1.8x) | 1322 (1.8x) | 1320 (1.8x) | 1326 (1.8x) |
| Lines | 1000/s | 11.81 | 12 (1.0x) | 12.28 (1.0x) | 12.29 (1.0x) | 11.92 (1.0x) | 11.25 (1.0x) | 17.19 (1.5x) | 18.17 (1.5x) |
| Circles | 1000/s | 8.39 | 8.38 (1.0x) | 8.55 (1.0x) | 8.6 (1.0x) | 8.33 (1.0x) | 8 (1.0x) | 10.24 (1.2x) | 10.46 (1.2x) |
| Single pixels | 1000/s | 186.5 | 185.1 (1.0x) | 131.4 (0.7x) | 131.2 (0.7x) | 146.3 (0.8x) | 155.7 (0.8x) | 138.6 (0.7x) | 241.4 (1.3x) |
| Text | 1000 ch/s | 207 | 407.7 (2.0x) | 404.2 (2.0x) | 407.4 (2.0x) | 386.9 (1.9x) | 393.3 (1.9x) | 377.6 (1.8x) | 452.2 (2.2x) |
| Text on a colour | 1000 ch/s | 166.4 | 408.6 (2.5x) | 404.2 (2.4x) | 408 (2.5x) | 382.4 (2.3x) | 396.2 (2.4x) | 378.2 (2.3x) | 449 (2.7x) |
| Copies on the screen | Mpixel/s | 13.68 | 102.4 (7.5x) | 98.28 (7.2x) | 100.4 (7.3x) | 99.84 (7.3x) | 86.88 (6.4x) | 86.64 (6.3x) | 86.76 (6.3x) |
| Copies from memory | Mpixel/s | 10.59 | 88.74 (8.4x) | 90.15 (8.5x) | 88.92 (8.4x) | 87.63 (8.3x) | 98.85 (9.3x) | 98.4 (9.3x) | 98.73 (9.3x) |
| Cut-out images | a second | 875 | 7725 (8.8x) | 7585 (8.7x) | 7605 (8.7x) | 7355 (8.4x) | 7620 (8.7x) | 7410 (8.5x) | 9490 (10.8x) |
| Scrolling | steps/s | 51 | 415 (8.1x) | 399 (7.8x) | 401 (7.9x) | 392 (7.7x) | 422 (8.3x) | 422 (8.3x) | 422 (8.3x) |
| True colour pictures | Mpixel/s | 11.19 | 11.11 (1.0x) | 11.11 (1.0x) | 15.01 (1.3x) | 79.33 (7.1x) | 76.64 (6.8x) | 79.59 (7.1x) | 78.09 (7.0x) |
| See-through pictures | Mpixel/s | 7.72 | 7.7 (1.0x) | 7.73 (1.0x) | 9.01 (1.2x) | 57.85 (7.5x) | 56.38 (7.3x) | 57.61 (7.5x) | 56.93 (7.4x) |
| Moving a window | steps/s | 138.6 | 633.7 (4.6x) | 549 (4.0x) | 549 (4.0x) | 540 (3.9x) | 752.5 (5.4x) | 752.5 (5.4x) | 772.3 (5.6x) |
| Opening a window | windows/s | 39.6 | 91 (2.3x) | 86 (2.2x) | 99 (2.5x) | 99 (2.5x) | 109 (2.8x) | 107 (2.7x) | 124 (3.1x) |
| (CPU: copying memory) | MB/s | 37.75 | 37.5 (1.0x) | 37.5 (1.0x) | 74 (2.0x) | 70 (1.9x) | 70 (1.9x) | 70 (1.9x) | 70 (1.9x) |
| **Total** (the first = 100) | | **100** | **282** | **272** | **282** | **342** | **356** | **367** | **428** |
