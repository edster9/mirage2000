# Mirage 2000

**Read the story: <https://edster9.github.io/mirage2000/>** (a blog chapter for every working day; the Markdown is in
[`blog/`](blog/README.md), the lessons in [`docs/lessons/`](docs/lessons/)).

**What if the Amiga had kept going?** Commodore shelved AAA in 1993 and went bankrupt in 1994 with Hombre, its 3D
successor, still on paper. The Mirage 2000 is the Amiga of the year 2000 that never was:
**a home-designed 32-bit computer in the spirit of the Amiga:** a RISC-V CPU, our own custom chips (display, copper,
blitter, a 3D GPU, sound), a real multitasking operating system with a desktop, and games that take over the machine
console-style. Built in Verilog on a Sipeed Tang Console (Tang Mega 138K SOM), and developed first on a software lab
bench, as its little sibling the [Mirage 64](https://github.com/edster9/mirage64) was.

**Status: Day 3: AROS boots on the Mirage 2000 to its shell (on the lab bench, over the serial port).** The design decisions are made ([ROADMAP.md](ROADMAP.md)). On the lab bench, a
RISC-V CPU (a C++ stand-in for the A25 inside the FPGA) runs our boot ROM through its AHB port; the boot ROM finds
Kickstart on an SD card or in the flash, checks it with the Amiga's own checksum and starts it, and Kickstart says
"Hello from the Mirage 2000!" on the serial terminal and on its own screen: Iris, the display chip, shows a
Workbench-blue console at 1920 x 1080 (1080p: the native resolution of our monitors). The board is on its way.

```sh
git submodule update --init            # Dear ImGui and riscv-tests, first time only
make run                               # the lab bench (make loads ../env.sh itself: Verilator, RISC-V GCC)
make run-card                          # the same, booting Kickstart from an SD card image
make test                              # every PASS/FAIL test: ISA (riscv-tests), bus, video, Iris, serial, boot
make test-aros                         # AROS on the Mirage 2000 (needs the AROS build: docs/os/aros-study.md)
make shell                             # a terminal with the toolchains loaded (exit to leave)
```

The operating system is **AROS** (the open-source AmigaOS), in our fork: <https://github.com/edster9/AROS>, branch
`mirage2000` (`arch/riscv-mirage2000`).

- The plan and every decision: [ROADMAP.md](ROADMAP.md)
- The board, everything on it: [docs/hardware-inventory.md](docs/hardware-inventory.md)
- The story, day by day: [blog/](blog/README.md)

It's a **teaching project**: every phase will come with a lesson explaining what was built and why (`docs/lessons/`).

## Author

The Mirage 2000 is designed and built by **Ed Sahakian** ([edster9](https://github.com/edster9) on GitHub), with
Claude as the engineering partner, the same way as its sibling, the [Mirage 64](https://github.com/edster9/mirage64).
Questions, ideas and stories from fellow Amiga owners are welcome: **ed.sahakian@gmail.com**, or open an issue
here.

The story online: **<https://edster9.github.io/mirage2000/>** (the blog, a chapter for every working day).

## Licence

The Mirage 2000's own work (the Verilog, the lab bench, the tools, the software, the documents and the blog) is
under the **MIT licence** ([LICENSE](LICENSE)). Third-party parts keep their own: Dear ImGui (MIT) and riscv-tests
(BSD) as git submodules, the u_vga16 font (MIT-style, [its licence](third_party/fonts/u_vga16/LICENSE.txt)), and
AROS (the AROS Public License) in its own repository, [edster9/AROS](https://github.com/edster9/AROS).
