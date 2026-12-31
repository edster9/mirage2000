# MirageMark3D, build by build

How fast the real board draws with OpenGL ([MirageMark3D](../../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2026-12-31-cpu-only**: The CPU draws everything (Mesa 26.3's softpipe), before Morgana
- **2026-12-31b-fetch-ahead**: The CPU alone, with the second-level cache fetching ahead

| Test | | 2026-12-31-cpu-only | 2026-12-31b-fetch-ahead |
|---|---|---:|---:|
| Clearing the picture | Mpixel/s | 2.76 | 3.08 (1.1x) |
| Large triangles | Mpixel/s | 0.35 | 0.43 (1.2x) |
| Small triangles | 1000/s | 0.81 | 1.09 (1.3x) |
| Colour gradients | Mpixel/s | 0.33 | 0.41 (1.2x) |
| ... in front or behind | Mpixel/s | 0.38 | 0.48 (1.3x) |
| See-through | Mpixel/s | 0.3 | 0.37 (1.2x) |
| Textures | Mpixel/s | 0.2 | 0.25 (1.2x) |
| Smooth textures | Mpixel/s | 0.17 | 0.2 (1.2x) |
| Sending textures | Mpixel/s | 1.4 | 1.63 (1.2x) |
| A shader's light | Mpixel/s | 0.11 | 0.11 (1.0x) |
| Moving and lighting | 1000 tri/s | 17.02 | 16.94 (1.0x) |
| Showing the picture | frames/s | 94.5 | 160 (1.7x) |
| A turning ring | frames/s | 3.62 | 4.13 (1.1x) |
| **Total** (the first = 100) | | **100** | **121** |
