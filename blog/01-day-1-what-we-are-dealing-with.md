---
title: "Day 1: Before the first line of code"
series: "How I Used Claude to Build the Amiga That Never Was (working title)"
date: 2026-12-10
chapter: 1
phases: "before Phase 0: the board inventoried, the CPU chosen, the boot and the game model decided"
summary: "A new folder, a board still in the mail, and no code at all: a whole evening spent finding out exactly what we have, then making the three decisions everything else will stand on."
---

# Day 1: Before the first line of code

*The Mirage 64 is almost done: a 6502 computer of our own, built in Verilog with Claude in nine working days, now
running BASIC, Zork, its own games and C64 music on a real FPGA board. The same evening its last chapter was
written, I opened an empty folder for the next one. This time I wanted something much bigger: a 32-bit machine in
the spirit of the Amiga. Before designing anything, we needed to know exactly what we were building it on, and what
kind of machine it should be.*

## A new folder, and a board in the mail

At 8:15 pm on Thursday 10 December 2026 the folder `mirage-2000` appeared next to the Mirage 64's. The first thing I
asked Claude to do was not to write code but to study the Mirage 64 itself: everything in it, the tools, the lab
bench (the simulator with its panels, the live schematic, the debugger) and the way we had worked. "Everything
that's in here is going to be the basis for this next project."

The name follows the family: the **Mirage 2000**.

*(Looking back: that evening I only said "in the spirit of the Amiga". The next day it became the whole story of the
machine, the Amiga that would have come after AAA and Hombre, the chipsets Commodore never finished. The
[prologue](00-prologue.md) tells it.)*

The Mirage 64 lived on a Sipeed Tang Primer 25K, a capable little board that we had filled to the brim: 69% of its
logic and 51 of its 56 block memories. For the next machine I ordered a **Sipeed Tang Console** with the **Tang
Mega 138K** module. It's in the mail, and shipping may take a few weeks.

That changes how we start. The Mirage 64 began as a software-only computer: "I set out just to build the software
Verilator 6502 computer to get to playing a Zork game. That really was its intention." Then it grew into a real
machine on a real board, and the simulator became a tool for writing and testing code rather than a place to run
it. This time I said it up front: the simulation's speed doesn't matter. "Even if it runs really slow, it's okay,
but it's there to allow us to build." We build in software until the board arrives, then move to the hardware as
soon as we can.

## The inventory

"So first, let's start to make sure to inventory what asset we are dealing with." FPGA boards come with all kinds
of memories and connectors, and on the Primer 25K we had to plug in an external memory module because it had none.
I wanted to know exactly what this one has.

Claude went through Sipeed's wiki pages (which disagree with each other in places), Gowin's and Andes'
announcements, and something more reliable than marketing tables: the pin files of projects that already run on
this board, such as nand2mario's SNES core and the LiteX board definitions. The result went into
[`docs/hardware-inventory.md`](../docs/hardware-inventory.md). The headlines:

| | Tang Primer 25K (Mirage 64) | Tang Console 138K (Mirage 2000) |
|---|---|---|
| Logic | 23,040 LUTs | **138,240 LUTs** |
| Fast memory inside the FPGA | 56 blocks, ~126 KB | **340 blocks, ~765 KB** |
| Hardware multipliers | (we used 7) | **298** |
| Main memory | none (we added a 64 MB SDRAM module) | **1 GB of DDR3** |
| A CPU built into the chip | no | **yes, a RISC-V** |
| Connectors | 3 PMODs, a 40-pin header | HDMI, 2 USB-A, microSD, 2 PMODs, two 40-pin headers, a speaker connector |

Three findings mattered most. The two USB-A ports are wired straight to FPGA pins, so a keyboard and a mouse can
each have their own port: on the Mirage 64 we never found a good way to have both. The two 40-pin headers are laid
out for Sipeed's SDRAM modules, so the one I already own should fit. And the "RISC-V hard core" turned out to be
something we needed to understand before going any further.

## One fast core, or four of our own?

My plan had been to build the CPU in the FPGA, and to build several. "Ultimately, I wanted to do four cores for
better multi-threading." I was thinking of VexRiscv, an open-source RISC-V core of about 2,000 LUTs: four of them
plus everything around them would still leave most of the chip free. But the board has a CPU built in, and I said
what I hoped: "If it's a very, very good capable processor, then we don't have to build a processor core in FPGA,
and the focus of our work is going to be all our custom chips, which would be even better."

It is one core, not several: an Andes A25, 32-bit, with floating point, a memory management unit (what an operating
system needs to keep programs apart) and 32 KB caches. Sipeed says it runs at 800 MHz; Gowin's announcement from 2023
said 400. Claude estimated it at about 1,600 **DMIPS**.

I asked what a DMIPS actually is, since that number made it nearly a thousand times faster than the Amiga's 68000.
Dhrystone is a small benchmark from 1984 that does ordinary integer work. Its score is divided by the score of a
1970s VAX minicomputer, so 1 DMIPS means "as fast as a VAX". The Amiga 500 is about 1. A VexRiscv core does 1.21
DMIPS per MHz according to its own documentation: at 100 MHz, 121. Four of them reach 484, but only if the work
splits perfectly into four equal parts, which most programs don't. The A25 alone gets about 1,600 (or 800 at 400
MHz): 13 times one VexRiscv core for a program that can't be split, and still more than all four together when it
can. Claude added two honest caveats: Dhrystone fits entirely in the cache, so it ignores the time spent waiting for
memory, and nobody seems to have measured the A25 on this board yet.

Then the part that changed my mind about cores. Multitasking doesn't need several cores: one core switches between
tasks a thousand times a second, which costs it well under 1%, and that is how the Amiga multitasked on one 7 MHz
CPU. Many cores pay off where the work really splits into millions of independent pieces, like pixels and
triangles. That's a GPU, and a multi-core GPU for 3D was already on my list, next to the Amiga's own ideas: a
blitter and a copper.

So: the built-in core is the CPU, "since it's already a lot faster", and VexRiscv is the fallback. The first thing
we do when the board arrives is run the same benchmark on both, to confirm it with real numbers.

## Kickstart, a BIOS, or something else?

The next question was how the operating system starts. I remembered that the Amiga had a Kickstart ROM, that you
then inserted the Workbench disk to get the desktop, and that games booted straight from their own disks. "What was
the Kickstart in the Amiga? Was it the kernel? Or was it like the system BIOS?"

It was the kernel, and a lot more: 256 KB (later 512 KB) of ROM holding the multitasking kernel, the graphics
library, the windowing system, AmigaDOS and the device drivers. The Workbench disk held the rest: the desktop, the
commands, the fonts, and the startup script. A PC's BIOS is the opposite: a small loader that tests the hardware,
reads the first 512 bytes of a disk and hands over, while the whole operating system lives on the disk. The Amiga 1000
even loaded its Kickstart from a floppy, because the OS wasn't finished when the machine shipped.

Claude's suggestion for us is the Amiga's arrangement, updated: a tiny boot ROM inside the FPGA, a Kickstart in the
board's flash memory (or in a file on the SD card, which wins if it's there: a new kernel tested by copying one
file), and the SD card deciding what starts, a desktop or a game.

## A console, or a PC?

Games were the real question. On the Amiga, the best games took the whole machine: no operating system, their own
disk loaders, exact control of the timing. A modern PC launches games from inside Windows, and it's fast enough
that background tasks don't matter. I said what worried me: "If you do it in a multitasking way, we're basically
building a Windows or a Linux type of a machine and not a gaming console. So that's the real decision here."

Claude laid out three ways: the Amiga's (the game is its own operating system), the PC's (the game is just another
task), and the way today's consoles work. A PlayStation or an Xbox runs an operating system all the time, but while
a game plays, the game owns the screen and almost all the machine, talks to the hardware through very thin layers,
and the system comes back when you press the home button. The Amiga's reasons for taking over were a 7 MHz CPU, effects
that needed the CPU at exact moments, 512 KB of memory and chip registers the OS could write but never read back.
With an 800 MHz CPU, chips that keep their own time (a copper, display lists, a GPU fed with command lists) and
registers that can be read and restored, those reasons mostly go away. And our hardware is far more complicated
than a floppy drive: a game that replaced the OS would have to bring its own USB, SD card and file system code.

I chose the console way, and kept the old way open: "There are situations where we can still do the old style
complete takeover. If somebody wants to code something that way, then that's up to them to do it. Otherwise, a game
would most likely be in console mode." And the most important part for me: "I just want to make sure that we can
still have a true operating system so we can write productivity apps and all sorts of other things also."

That decision reaches all the way down into the hardware: every chip register readable, timing done by the chips,
memory protection so a crashing game can't take the system with it, and a "home" key with its own interrupt.

## Where we stand

No code yet, and that's deliberate. By the end of the evening we had an inventory of the board, a roadmap with every
decision and its reasons ([ROADMAP.md](../ROADMAP.md)), a first sketch of the chips (a system controller, a display
chip, a copper, a blitter, a GPU, a sound chip, an I/O chip, each with an Amiga ancestor except the GPU), and the
list of decisions still ahead, in the order we need them.

## Next time

The destination, the display (what resolution a 32-bit Amiga-spirited machine should have), how to stand in for a
CPU we can't simulate, and the operating system. Then Phase 0: the lab bench comes over from the Mirage 64.
