# MirageMarkZune, build by build

How fast the real board runs Zune programs: windows, gadgets, lists ([MirageMarkZune](../../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2027-01-01-before-blending**: The first measurement: Bella fills, copies and writes text, the CPU blends
- **2027-01-01b-blending**: Bella blends pictures and smooth text
- **2027-01-01c-side-by-side**: The CPU and Bella side by side: it gives her a job and goes on

| Test | | 2027-01-01-before-blending | 2027-01-01b-blending | 2027-01-01c-side-by-side |
|---|---|---:|---:|---:|
| Making gadgets | pages/s | 866 | 823.5 (1.0x) | 821 (0.9x) |
| Opening a window | windows/s | 20.2 | 20.59 (1.0x) | 21.18 (1.0x) |
| Sizing a window | sizes/s | 29 | 28.71 (1.0x) | 30.85 (1.1x) |
| Turning pages | pages/s | 128 | 123 (1.0x) | 125 (1.0x) |
| A new layout | layouts/s | 58.5 | 56.5 (1.0x) | 56.93 (1.0x) |
| Filling a list | 1000 rows/s | 37.5 | 36.75 (1.0x) | 36.57 (1.0x) |
| ... row by row | 1000 rows/s | 0.28 | 0.27 (1.0x) | 0.27 (1.0x) |
| Sorting a list | 1000 rows/s | 31.75 | 31 (1.0x) | 31.25 (1.0x) |
| Scrolling a list | rows/s | 503.5 | 479 (1.0x) | 514 (1.0x) |
| Choosing in a list | rows/s | 1391 | 1322 (1.0x) | 1374 (1.0x) |
| New text | texts/s | 1775 | 1684 (0.9x) | 1694 (1.0x) |
| Typing | letters/s | 1709 | 1654 (1.0x) | 1762 (1.0x) |
| A gauge | steps/s | 1119 | 1086 (1.0x) | 1190 (1.1x) |
| A slider | steps/s | 973 | 927.5 (1.0x) | 895.5 (0.9x) |
| **Total** (the first = 100) | | **100** | **97** | **99** |
