---
title: "Day 5: Ready for the board"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2026-12-14
chapter: 6
phases: "Mira and 32 MB of chip RAM; the Workbench in true colour; board prep (the Tang Console's wrapper, a bitstream, timing closure); the pause for the hardware"
summary: "The Mirage 2000 got its real chip RAM and a Workbench in 16.7 million colours. Then, with the board still on its way, we built for it anyway: Gowin's tools turned the design into a bitstream for the Tang Console, and ten more bitstreams later it met timing at 148.5 MHz. The project now pauses until the hardware arrives."
cover: images/06-truecolour.png
---

# Day 5: Ready for the board

*Day 5 began with one stopgap to remove: our chip RAM, 512 KB of the FPGA's own memory, was never meant to stay.
By breakfast the Workbench was running in true colour on 32 MB of it. By noon the whole computer had been built for
the real board by Gowin's own tools, and had been made fast enough to run on it. Then we stopped, on purpose.*

![AROS's Workbench on the Mirage 2000 in true colour, with its theme, on 32 MB of chip RAM](images/06-truecolour.png)

*The Workbench in 16.7 million colours: AROS's theme back on, the backdrop's gradients smooth, 29.99M of chip RAM
free in the title bar.*

## Mira and the real chip RAM

On the Amiga, "chip RAM" is the memory the custom chips can see: screens, sounds, sprites. Ours was decided on Day
2: the SDRAM module, 32 MB of it. Until today a stand-in did the job, 512 KB of block RAM inside the FPGA, exactly
enough for one 960 by 540 screen at 256 colours. That was the wall Day 4's Workbench hit.

Mira, the memory controller, went in first. Her job is to share the chip RAM: the CPU and Iris each ask for words,
and Mira decides whose turn it is. Iris goes first, because a picture can't wait, but the CPU gets every fifth turn
when it's waiting, so it's never shut out.

Two decisions came with it, and Claude asked me both. The first: where does our simulated lab bench meet the
SDRAM? We chose a "plug" at Mira's edge, the way the Mirage 64 did it, with a model of the module's timing behind
it on the lab bench (open rows, refresh, CAS latency) and the real controller only on the board. The second: what
does AROS's MEMF_CHIP mean now? The real chip RAM, the Amiga's meaning, so screens and later the blitter's work
all come from one 32 MB pool.

## The Workbench in colour

With 32 MB, the Workbench went to 16-bit colour at once, and AROS's theme, which had broken Day 4's 8-bit screen,
simply worked.

![The first 16-bit Workbench: gradients again, the theme still off](images/06-16bit.png)

*The first 16-bit Workbench, before the theme went back on: the backdrop's gradients back after Day 4's 20 colours.*

True colour needed more. Iris, the display chip, fetches each line of the screen during the line before it's
shown, and at 32 bits a 960-pixel line is about as much as one SDRAM module can deliver in that time. The fix was
to fetch earlier: as soon as a line buffer is free, which for a screen doubled in size gives two line times
instead of one. Iris's test found a bug in Claude's first version (a screen changed in the middle of a picture lost its
first fetch, and the whole next picture came from the wrong place), and then passed with every pixel right.

I chose true colour as the Workbench's default. Claude's measurement came with a warning I'm glad we have: if the
board's SDRAM ends up running at 74 MHz, true colour stops fitting while the CPU is busy in chip RAM too. That's now on board day's list.

## Building for a board that isn't here

The plan from Day 3 was to stop and decide whether the lab bench had taken us far enough. Claude suggested a middle
step first: build the real thing anyway. Gowin's tools don't need the board to tell us how much of the chip we use
and whether our logic is fast enough.

So we wrote the board around the computer: the CPU block (Gowin's AE350, with the hard A25 inside), five clocks,
the SDRAM controller, HDMI, the two USB ports, the pins taken from projects that already run on this board. Every
step taught us something the lab bench couldn't. The CPU starts from a separate bus, not the one our chips use. You
can't make 148.5 MHz from the board's 50 MHz in one PLL, so it goes through 27 MHz, the classic video clock.
Gowin's manual says the CPU block's two buses must share one clock. And the new SDRAM controller had a real bug: it
drove the data lines while the chip was answering a read. Its new test caught that, a model of the memory chip that
checks every rule in the datasheet, before any hardware could suffer from it.

The first bitstream came out at 6% of the chip, which leaves a lot of room for the copper, the blitter, the sound
chip and the GPU. But our logic ran at **86 MHz**, and the picture needs 148.5.

## 86 MHz

A simulation computes each clock's logic, however deep, in no time at all. A chip can't: between two clock edges,
6.7 nanoseconds at 148.5 MHz, a signal has to get through the logic and the wires. Our Verilog had passed every
test for five days and had never once been asked to be fast.

The cure is old: don't do everything in one clock. If a decision's inputs are ready early, make it early and keep
the answer in a flip-flop; if a result can wait a clock, let it. Claude went through the slow paths family by
family, rebuilt (four minutes each), and ran the whole lab-bench test suite, AROS included, after every change.
Ten more bitstreams later: **148.7 MHz**, with 10 picoseconds to spare.

Two of the findings stood out. The CPU block sits in a corner of the chip, and the wire from our logic to it alone
takes 3.8 nanoseconds, more than half a clock. And one of its signals turned out to loop back through ours inside
the block, a loop no amount of tuning could make fast enough. Claude found a way around it: decode the address
ourselves instead of using that signal. The other finding was a bug in our own lab bench, in the C++ model of the
CPU. It had been holding its write data on the bus for one clock instead of the whole transfer. The old design
happened to read it on that one clock; the faster design read it a clock later, and got zeros.

## Pausing for the hardware

At noon the question we'd been carrying since Day 3 was finally easy. The design builds for the real board and
meets timing. What's left can only be learned on the hardware: whether HDMI runs at 1.485 gigabits a second on
these pins, how fast the SDRAM runs over its header, whether the CPU boots from our ROM. Every new chip we added on
the lab bench now would have to fit a design with 10 picoseconds of slack that we can't yet check on real silicon.

So I made the call: "I think we take a break until hardware arrives." The board is on its way from China. The
SDRAM module is already on my desk.

## Next time

The hardware has arrived: board day. The checklist is waiting in the repository: the chip's version, every pin,
HDMI at 1080p, the SDRAM's speed, the CPU's first instructions from our boot ROM. Then everything we've built on the
lab bench, for real.

Deep dive: [Lesson 9b: Mira and the Workbench in true colour](../docs/lessons/phase-09b-mira.md) and
[Lesson B0: board prep](../docs/lessons/phase-b0-board-prep.md).
