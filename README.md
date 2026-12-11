# Mirage 2000

**What if the Amiga had kept going?** Commodore shelved AAA in 1993 and went bankrupt in 1994 with Hombre, its 3D
successor, still on paper. The Mirage 2000 is the Amiga of the year 2000 that never was:
**a home-designed 32-bit computer in the spirit of the Amiga:** a RISC-V CPU, our own custom chips (display, copper,
blitter, a 3D GPU, sound), a real multitasking operating system with a desktop, and games that take over the machine
console-style. Built in Verilog on a Sipeed Tang Console (Tang Mega 138K SOM), and developed first on a software lab
bench, as its little sibling the [Mirage 64](../virtual_computer/README.md) was.

**Status: Day 2 (part 2): Phases 0, 0b, 1 and 1b done; the picture now at 1080p.** The design decisions are made ([ROADMAP.md](ROADMAP.md)). On the lab bench, a
RISC-V CPU (a C++ stand-in for the A25 inside the FPGA) boots from our boot ROM through its AHB port and a C program
says "Hello from the Mirage 2000!" on the serial terminal, beside a 1920 x 1080 test picture at 60 Hz (1080p: the native resolution of our monitors). The board is
on its way.

```sh
git submodule update --init            # Dear ImGui and riscv-tests, first time only
make run                               # the lab bench (make loads ../env.sh itself: Verilator, RISC-V GCC)
make test                              # every PASS/FAIL test: ISA (riscv-tests), bus, video, serial
make shell                             # a terminal with the toolchains loaded (exit to leave)
```

- The plan and every decision: [ROADMAP.md](ROADMAP.md)
- The board, everything on it: [docs/hardware-inventory.md](docs/hardware-inventory.md)
- The story, day by day: [blog/](blog/README.md)

It's a **teaching project**: every phase will come with a lesson explaining what was built and why (`docs/lessons/`).
