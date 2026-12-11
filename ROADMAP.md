# Mirage 2000 — Roadmap

*Mirage 2000*: the Mirage 64's big sibling. A 32-bit computer in the spirit of the Amiga, with our own custom
chips, built in Verilog on a Sipeed Tang Console (Tang Mega 138K SOM).

**This is a teaching project, like the Mirage 64.** Every phase is explained step by step and gets a lesson in
`docs/lessons/`. Big design choices are discussed together when we reach them and recorded here with their date.
The story is told day by day in [`blog/`](blog/README.md).

**Day 1 (Thursday 2026-12-10):** the board inventoried ([docs/hardware-inventory.md](docs/hardware-inventory.md)),
the CPU chosen, the boot and the game model decided. The board is on its way (a few weeks): until it arrives we
build in software, on the lab bench, exactly as the Mirage 64 was built.

---

## The destination (draft, to be confirmed)

> A 32-bit home computer in the Amiga's spirit, on the Tang Console: its own custom chipset (display chip, copper,
> sprites, blitter, a multi-core GPU for 3D, multi-channel sound); a **true multitasking operating system** with a
> windowed desktop for productivity programs, driven by keyboard and mouse; an SD card drive; HDMI picture and sound;
> games that take over the machine **console-style**, booting straight from a card; and the Mirage 64's lab bench
> and tools for building software for it.

## Decisions so far

| Date | Decision | Why |
|---|---|---|
| 2026-12-10 | **The name: Mirage 2000** | the family of the Mirage 64 |
| 2026-12-10 | **The board: Sipeed Tang Console with the Tang Mega 138K SOM** | the Primer 25K ran out of logic, block RAM, speed and connectors; this board has 6x the logic and block RAM, 1 GB of DDR3, HDMI, two USB-A ports, microSD, two PMODs, all on FPGA pins ([inventory](docs/hardware-inventory.md)) |
| 2026-12-10 | **The CPU: the hard RISC-V inside the FPGA** (Andes A25: RV32IMAFDC, MMU, 32 + 32 KB caches, 800 MHz per Sipeed, ~1,600 DMIPS estimated) | one core at 800 MHz beats four soft cores at 100 MHz in every case (4 x VexRiscv: ~480 DMIPS even if the work splits perfectly); it costs no logic, so the FPGA goes to the custom chips. **Fallback**: soft VexRiscv cores (~2,400 LUTs each, ~121 DMIPS at 100 MHz) if the A25 disappoints on the board. The "many cores" idea moves to the GPU, where the work (pixels, vertices) really splits |
| 2026-12-10 | **Software first, hardware as soon as it arrives.** Simulation speed is not a goal this time: the lab bench is for building, testing and debugging, the board for running | the Mirage 64 began software-only; once it ran on the board, the simulator mattered for writing code, not for running it |
| 2026-12-10 | **A real operating system, and games console-style** ("option C"): desktop programs share the chips through the OS's libraries; a game asks for **exclusive mode**: the OS pauses the background, hands it the chips (registers and command lists mapped straight into its memory), keeps files, input and timers available, and takes the machine back when it quits or a "home" key is pressed. A game card can boot straight into its game | the way modern consoles work. Amiga games took the whole machine because of a 7 MHz CPU, CPU-timed effects, 512 KB and write-only chip registers; at 800 MHz with timing done by the chips, an OS costs well under 1%, and our peripherals (USB, SD + FAT32, HDMI audio) are too complex for every game to bring its own drivers |
| 2026-12-10 | **Bare-metal takeover stays possible**: a program may take everything, interrupts included, Amiga-style ("if somebody wants to code something that way, that's up to them"); reset or the home key brings the system back | demos, purists, the old way |

### Follows from those (recommended, to confirm when we build them)

- **The boot, Amiga-style updated:** a small **boot ROM** in block RAM (sets up DDR3, a boot screen) loads the
  **Kickstart** (the kernel and its core libraries) from the **SPI flash**, or from a `KICK` file on the SD card if
  there is one (a new kernel tested by copying one file: the Amiga 1000's Kickstart disk, reborn), copies it into DDR3,
  write-protects it and starts it. Kickstart then looks at the SD card: a Workbench card runs its startup script and
  opens the desktop; a game card starts its game; a key held at power-on opens a boot menu.
- **Kickstart's contents:** the kernel (tasks, memory, messages, interrupts), drivers for our chips, the FAT32 file
  system, input, graphics and the GUI toolkit. Programs reach it through **library jump tables, never fixed
  addresses** (the Amiga 500+ broke games that jumped into Kickstart 1.3's ROM).
- **Chips designed for sharing and exclusive mode:** every register readable (the OS saves and restores a chip's
  state: the Amiga's write-only registers made takeover one-way); timing done in hardware (copper, display lists,
  DMA, command lists), never by counting CPU cycles; memory protection so a crashing game can't harm Kickstart; a home
  key with its own interrupt (the Mirage 64's RESTORE).
- **The lab bench boots the same way:** the flash is a file answering on the SPI pins, like the Mirage 64's SD card.

---

## The architecture (a first sketch, to be decided chip by chip)

```
             ┌──────────── GW5AST-138 FPGA ─────────────────────────────────────────────┐
             │  hard: Andes A25 RISC-V (AE350)                                          │
             │          │ AXI bus (in the lab bench: a C++ RISC-V model on the same pins)│
             │   ┌──────┴────────────── system bus + memory arbiter ──────────────┐     │
 DDR3 1 GB ──┼── │ DDR3 controller     DMA slots for every chip, interrupts        │     │
             │   └──┬──────┬──────┬──────┬──────┬──────┬───────────────────────────┘     │
             │   display copper blitter  GPU   sound   I/O (USB x2, pads, SD, UART,     │
             │    chip                 (3D)          flash, timers, LEDs, buttons)      │
             └──────┼──────────────────────────┼──────────┼──────────────────────────────┘
                  HDMI (picture + sound) ◄─────┘          └─► keyboard, mouse, pads, SD card
```

| Chip | Amiga ancestor | First ideas |
|---|---|---|
| **System controller** | Agnus (DMA, memory) | DDR3 controller, arbitration between the CPU and the chips, DMA slots, interrupt lines into the A25's PLIC |
| **Display chip** | Denise | screens of different modes stacked on one display (Amiga screens), chunky pixels (8-bit palette, 16 and 32-bit color), layers with smooth scrolling, hardware sprites (the mouse pointer) |
| **Copper** | Copper | a list processor synchronized with the beam: changes any chip register at any screen position |
| **Blitter** | Blitter | the Mirage 64's blitter grown up: fills, copies, masks, lines, filled shapes, scaling |
| **GPU** | (none: the 3D generation after the Amiga) | **several cores**: triangles, Z-buffer, texture mapping, shading, fed by command lists; the 298 DSP multipliers are its fuel; built in stages |
| **Sound chip** | Paula | many channels of sampled sound by DMA (the Amiga had 4), 48 kHz to HDMI and the speaker; maybe the Mirage 64's SID as a guest |
| **I/O chip** | the CIAs | timers, two USB hosts (keyboard and mouse on their own ports), PlayStation pads, SD card, serial console + Mirage Link, flash |

---

## Next decisions (in the order we need them)

1. **The destination**: confirm or change the draft above.
2. **The display**: resolution and shape (the Mirage 64's 640x480 4:3; Amiga-like modes; 720p 16:9; several), color
   depths, the pixel clock. Everything depends on it: memory bandwidth, the chips, HDMI.
3. **The CPU in the lab bench**: the A25 can't be simulated (no Verilog of it). Options: a C++ RISC-V model of our own
   (teaching, exactly the A25's instruction set), an existing one, or a VexRiscv soft core as a stand-in. And the bus
   between the CPU and our chips (AXI, as the A25 speaks; or a simpler bus behind a bridge).
4. **The operating system**: our own Exec-like kernel in C (the Amiga's spirit, teachable) or an existing one
   (FreeRTOS, Zephyr, Linux: the A25 has an MMU).
5. **The memory**: everything in the DDR3 (one big shared memory), or the SDRAM module as low-latency "chip RAM" next
   to it (the Amiga's chip RAM / fast RAM). Measured on the board first; the system bus is designed to allow both.
6. **Each chip, when its phase comes**: the sound design (channels, synthesis), the GPU's first generation (a
   PlayStation-like fixed pipeline first?), the chips' names (the Amiga's had names: ours can too).
7. **Languages and tools**: GCC/LLVM for RISC-V (C, C++); a BASIC in the spirit of AMOS (the Amiga's game BASIC) one day.

## Phases (a first draft)

Each phase ends in something you can see working. Don't move on until it does.

| Phase | What | Done when |
|---|---|---|
| 0 | **Workbench**: the repo, the Makefile, the lab bench copied from the Mirage 64 and renamed, the RISC-V toolchain, an empty `system_top` | color bars at the chosen resolution in the lab bench |
| 1 | **The CPU on a bus** (its stand-in in the lab bench), memory, a serial port, the debugger panels for RISC-V | "Hello" from a C program on the serial terminal |
| 2 | **The boot**: boot ROM, the flash and the SD card at their pins, a first Kickstart image loaded and started | the boot screen, then Kickstart's first words |
| 3 | **The display chip, first version** + Kickstart's text console | a prompt on the HDMI-style screen |
| 4 | **The kernel**: tasks, memory, messages, interrupts, timers | several tasks printing side by side |
| 5 | **Input and storage**: keyboard, mouse, pads, SD card, FAT32 | files listed, a program loaded and run |
| 6 | **Copper, sprites, layers, screens** | a mouse pointer; screens with different modes on one display |
| 7 | **The blitter** | windows drawn and moved by it |
| 8 | **Sound** | music by DMA |
| 9 | **The GUI**: windows, menus, the desktop (Workbench) | a desktop with icons, a program in a window |
| 10 | **Exclusive mode and booting a game card** | a game boots from its card and returns to the desktop |
| 11+ | **The GPU**, in stages, each proven by a demo | a textured 3D scene |
| **B** | **Board day** (whenever it arrives): CoreMark on the A25 (Sipeed's AE350 demo) and on VexRiscv (LiteX supports this board), DDR3 speed, HDMI color bars, a USB keyboard and mouse, the SD card. Then every finished chip moves onto the board | the CPU decision confirmed with measurements |

## What carries over from the Mirage 64

Everything that made the Mirage 64 work: the **pin boundary** (the lab bench talks to the computer only through its
pins, like lab equipment), the lab bench itself (Dear ImGui panels, the monitor, the serial terminal, the debugger,
the logic analyzer, the live schematic generated from the Verilog, the Computer view, the browser version), the
`make test-*` suites checking every chip against a C++ model, the lessons, the blog, Mirage Link and `m64`, Gowin's
tools driven headless from WSL, and Verilog for HDMI with sound, SDRAM, USB keyboards, SD cards and gamepads.
