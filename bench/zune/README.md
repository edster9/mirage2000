# MirageMarkZune, build by build

How fast the real board runs Zune programs: windows, gadgets, lists ([MirageMarkZune](../../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2027-01-01-before-blending**: The first measurement: Bella fills, copies and writes text, the CPU blends
- **2027-01-01b-blending**: Bella blends pictures and smooth text
- **2027-01-01c-side-by-side**: The CPU and Bella side by side: it gives her a job and goes on
- **2027-01-01e-small-jobs**: Small jobs: the cache kept, lean locks, Bella from 8 x 8 pixels on

| Test | | 2027-01-01-before-blending | 2027-01-01b-blending | 2027-01-01c-side-by-side | 2027-01-01e-small-jobs |
|---|---|---:|---:|---:|---:|
| Making gadgets | pages/s | 866 | 823.5 (1.0x) | 821 (0.9x) | 988.5 (1.1x) |
| Opening a window | windows/s | 20.2 | 20.59 (1.0x) | 21.18 (1.0x) | 25.37 (1.3x) |
| Sizing a window | sizes/s | 29 | 28.71 (1.0x) | 30.85 (1.1x) | 40.1 (1.4x) |
| Turning pages | pages/s | 128 | 123 (1.0x) | 125 (1.0x) | 200.5 (1.6x) |
| A new layout | layouts/s | 58.5 | 56.5 (1.0x) | 56.93 (1.0x) | 83.5 (1.4x) |
| Filling a list | 1000 rows/s | 37.5 | 36.75 (1.0x) | 36.57 (1.0x) | 45.25 (1.2x) |
| ... row by row | 1000 rows/s | 0.28 | 0.27 (1.0x) | 0.27 (1.0x) | 0.37 (1.3x) |
| Sorting a list | 1000 rows/s | 31.75 | 31 (1.0x) | 31.25 (1.0x) | 37 (1.2x) |
| Scrolling a list | rows/s | 503.5 | 479 (1.0x) | 514 (1.0x) | 530.5 (1.1x) |
| Choosing in a list | rows/s | 1391 | 1322 (1.0x) | 1374 (1.0x) | 1839 (1.3x) |
| New text | texts/s | 1775 | 1684 (0.9x) | 1694 (1.0x) | 2816 (1.6x) |
| Typing | letters/s | 1709 | 1654 (1.0x) | 1762 (1.0x) | 2744 (1.6x) |
| A gauge | steps/s | 1119 | 1086 (1.0x) | 1190 (1.1x) | 1820 (1.6x) |
| A slider | steps/s | 973 | 927.5 (1.0x) | 895.5 (0.9x) | 1936 (2.0x) |
| **Total** (the first = 100) | | **100** | **97** | **99** | **138** |
