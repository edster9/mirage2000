# MirageMark3D, build by build

How fast the real board draws with OpenGL ([MirageMark3D](../../sw/tools/miragemark.py), a Workbench program in our AROS fork).
Written by `sw/tools/miragemark.py`: don't edit. In brackets: how many times as fast as the first build.

- **2026-12-31-cpu-only**: The CPU draws everything (Mesa 26.3's softpipe), before Morgana

| Test | | 2026-12-31-cpu-only |
|---|---|---:|
| Clearing the picture | Mpixel/s | 2.76 |
| Large triangles | Mpixel/s | 0.35 |
| Small triangles | 1000/s | 0.81 |
| Colour gradients | Mpixel/s | 0.33 |
| ... in front or behind | Mpixel/s | 0.38 |
| See-through | Mpixel/s | 0.3 |
| Textures | Mpixel/s | 0.2 |
| Smooth textures | Mpixel/s | 0.17 |
| Sending textures | Mpixel/s | 1.4 |
| A shader's light | Mpixel/s | 0.11 |
| Moving and lighting | 1000 tri/s | 17.02 |
| Showing the picture | frames/s | 94.5 |
| A turning ring | frames/s | 3.62 |
| **Total** (the first = 100) | | **100** |
