# Mirage 2000

**Read the story: <https://edster9.github.io/mirage2000/>** (a blog chapter for every working day; the Markdown is in
[`blog/`](blog/README.md), the lessons in [`docs/lessons/`](docs/lessons/)).

**What if the Amiga had kept going?** Commodore shelved AAA in 1993 and went bankrupt in 1994 with Hombre, its 3D
successor, still on paper. The Mirage 2000 is the Amiga of the year 2000 that never was:
**a home-designed 32-bit computer in the spirit of the Amiga:** a RISC-V CPU, our own custom chips (display, copper,
blitter, a 3D GPU, sound), a real multitasking operating system with a desktop, and games that take over the machine
console-style. Built in Verilog on a Sipeed Tang Console (Tang Mega 138K SOM), and developed first on a software lab
bench, as its little sibling the [Mirage 64](https://github.com/edster9/mirage64) was.

**Status: Day 5: paused until the board arrives.** On the lab bench AROS boots to its Workbench in true colour, on 32
MB of chip RAM; for the board, the design builds with Gowin's tools and meets timing at 148.5 MHz (`make board`).
Earlier: AROS's desktop, drawers, windows dragged with the mouse (Day 4). The design decisions are made ([ROADMAP.md](ROADMAP.md)). On the lab bench, a
RISC-V CPU (a C++ stand-in for the A25 inside the FPGA) runs our boot ROM through its AHB port; the boot ROM finds
Kickstart on an SD card or in the flash, checks it with the Amiga's own checksum and starts it, and Kickstart says
"Hello from the Mirage 2000!" on the serial terminal and on its own screen: Iris, the display chip, shows a
Workbench-blue console at 1920 x 1080 (1080p: the native resolution of our monitors). The board is on its way.

## Getting started

The lab bench (a simulation of the whole machine) runs on **Linux on x86-64**, or **Windows 11 with WSL 2**
(Ubuntu: the lab bench's window appears through WSLg). You need about 4 GB of disk for the toolchains.

**1. System packages** (Ubuntu / Debian):

```sh
sudo apt-get install -y build-essential pkg-config libsdl2-dev python3 git
sudo apt-get install -y imagemagick python3-markdown          # optional: make screenshots, make site
```

**2. The repository, with its submodules** (Dear ImGui and riscv-tests):

```sh
git clone --recurse-submodules https://github.com/edster9/mirage2000.git
cd mirage2000                    # (already cloned without them? git submodule update --init)
```

**3. The toolchains**, at the versions the project is built and tested with:

```sh
tools/setup-toolchains.sh        # the OSS CAD Suite 2026-12-01 (Verilator) and the xPack RISC-V GCC 15.2.0-1
```

They go **next to the repository** (in the folder `mirage2000/` sits in), so other projects there can share
them; `TOOLCHAINS=/somewhere tools/setup-toolchains.sh` puts them elsewhere (then pass the same `TOOLCHAINS` to
make). Already have **Verilator 5** and **riscv-none-elf-gcc** on your PATH? Skip this step: tools on the PATH
win. You never need to "activate" anything: make loads the toolchains itself (`tools/env.sh`).

**4. Check, then run:**

```sh
make doctor                      # everything the project needs: found, or how to get it
make run                         # the lab bench: boot ROM, Kickstart, Iris's screen, the serial terminal
make test                        # every PASS/FAIL test: ISA (riscv-tests), bus, video, Iris, serial, boot
```

More: `make run-card` (Kickstart from an SD card image), `make bench` (simulation speed), `make screenshots`,
`make site` (this project's website, locally), `make shell` (a terminal with the toolchains loaded).
**AROS on the Mirage 2000** (`make test-aros`, `make run-aros`: it boots from an SD card image into a shell window
on the screen; over the picture your mouse is its mouse, and a click there gives it the keyboard; `make
run-workbench`, `make test-workbench`: AROS's whole system on its own card, booting to the Workbench in several
minutes of lab-bench time) also needs AROS built for it, with
AROS's own toolchain, and `mtools` for the card: [docs/os/aros-study.md](docs/os/aros-study.md) has the steps. The board itself (Gowin's tools) comes
when it arrives.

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
