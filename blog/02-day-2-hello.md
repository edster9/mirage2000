---
title: "Day 2: Wide screens, an old OS, and a CPU that isn't there"
series: "How I Used Claude to Build the Amiga That Never Was (working title)"
date: 2026-12-11
chapter: 2
phases: "the remaining decisions (memory, display, the CPU's stand-in, the OS, sound), the what-if story, Phase 0, Phase 1, Phase 1b"
summary: "A morning of decisions, then the machine came to life: a 720p test picture, and a RISC-V CPU that exists only as a C++ stand-in saying hello through our own serial port."
cover: images/02-hello.png
---

# Day 2: Wide screens, an old OS, and a CPU that isn't there

*Friday began with a list of decisions still open from the night before, and ended with a machine that runs C.
In between: why the Mirage 2000 has no 4:3 picture, why its operating system may be 30 years old already, how a CPU
we can't simulate still runs our code, and one typed word that came back wrong.*

![The lab bench at the end of the day: the geometry pattern on the monitor, the CPU's greeting in the terminal](images/02-hello.png)

*The lab bench at the end of Day 2: the test picture on the left, the RISC-V CPU's report on the right.*

## Two kinds of memory

Before going down the list, I had a question about a part I'd already bought twice. On the Primer 25K, the Mirage
64 needed a plug-in SDRAM module because the board had no memory of its own. The Tang Console has 1 GB of DDR3. So
what is the SDRAM module still for?

Claude's answer was about two different kinds of fast. The DDR3 is a motorway with a long on-ramp: enormous
throughput once data flows, but every trip starts with a wait. The SDRAM is the road outside your door: slower at
its top speed, but you're moving at once, and every trip takes the same time. A CPU with caches barely notices the
DDR3's wait. A blitter or a 3D chip, picking scattered pixels and textures, pays it on every access.

That sounded familiar. "So maybe the SDRAM is much better suited for our video memory, while the DDR RAM could be
used for other purposes." It's the Amiga's own split: chip RAM for the custom chips, fast RAM for the CPU.

## No more black bars

Then the display. The Mirage 64 sends 640 x 480, the old 4:3 shape, and every monitor I own shows it between two
black bars. "There truly is no more 4:3 displays left out there." And a desktop needs more than 480 lines: "In the
Amiga days, it was kind of acceptable, but today, no."

Claude worked out the numbers. The board's HDMI pins are driven straight from the FPGA, rated at about 1.25 Gbit/s
each. 1080p at 60 Hz needs 1.485, so it's out; 720p needs 742.5 Mbit/s and is a native mode of every TV and monitor.
The proposal: **one output signal, always 1280 x 720 at 60 Hz**, and every other mode scaled up by a whole number
inside the machine. The desktop runs at the full 1280 x 720; games get 640 x 360 (each pixel doubled, the successor
of the Amiga's 320-wide modes), down to 320 x 180, or a 4:3 window for games that want the old shape. Colors in 8,
16 or 32 bits, per layer. It also computed what each mode costs in memory bandwidth, and showed that 3D at 640 x 360
fits one SDRAM module only if the GPU draws the screen in small tiles kept inside the chip, the way the Dreamcast's
did in 1998.

That settled the era too. This is the machine Commodore might have built after AAA and Hombre: "right on target for
a 2000 computer". I told Claude the blog should tell it that way, as a what-if: that same morning I'd had the Mirage
64's story retold the same way. It became this series' prologue. I'd like the what-ifs to become a family: "we will take
a lot of popular computers that died at some point and what if they kept going".

## A CPU that isn't there

The CPU we chose on Day 1, the A25 inside the FPGA, can't be simulated: it's silicon, and Gowin's files for it are
encrypted. But those files, sitting in my Gowin installation, showed exactly how it connects to the rest of the chip:
an AHB bus port (ARM's on-chip bus), 16 interrupt lines, its own DDR3 controller. So the lab bench would get a
stand-in, a RISC-V CPU written in C++ that drives the same pins. "Obviously, it would run a lot slower, but that
doesn't matter."

## Which operating system?

The biggest question of the morning. Write our own kernel in the Amiga's style, port an existing one, or use Linux?
Linux went first: "We're not going to be original by doing something Linux-wise." What I wanted instead was the
Amiga's own way of writing programs, so that the software people wrote for it, even after Commodore died, could come
along: "if there was a lot of good open source software out there on the GitHub, we can actually port them, with
very little tweaks from the source code".

There is exactly one open-source AmigaOS: **AROS**, a re-implementation of the AmigaOS 3.1 programming interface that
volunteers have built since 1995. It runs on x86, ARM, PowerPC and the 68000, but it has no official RISC-V port. So
that's the plan, with a test first: a study of its source, then a trial port onto our CPU. If it works, we fork it and
take it to our level; if not, we write our own kernel in the Amiga's style. Either way, the Mirage 2000's operating
system will speak the Amiga's language.

The sound chip got settled last, because of a memory. Amiga music lived in MOD files, made for Paula's four
channels, and I remembered people squeezing in eight, then sixteen, by mixing them in software. Claude found that OctaMED's last
version reached 64. The Mirage 2000's sound chip will have **64 voices**, so a 64-channel MOD plays with every channel
on its own hardware voice, and the Mirage 64's SID chip comes along as a guest.

## Color bars at 720p

By 7:48 the decisions and the new prologue were committed, and Phase 0 began: the Mirage 64's lab bench moved into the new project,
trimmed to a machine that was nothing but a video output. Claude wrote a 720p beam counter (1650 clocks a line, 750
lines a frame, a 74.25 MHz pixel clock) and eight test patterns meant for checking a real monitor when the board
arrives. One is a geometry chart: a one-pixel frame on the very edge, to see whether the monitor cuts anything off,
an 80-pixel grid that makes exactly 16 x 9 squares, and a circle that is only round if the monitor keeps the shape.

![The geometry test pattern: a dark blue grid of 16 x 9 squares, a white circle and a cross](images/02-geometry.png)

*Test pattern 2: the circle is round, and the grid has exactly 16 x 9 squares.*

The first test run showed NO SIGNAL and an LED that never blinked. The clock wasn't running at all. The Mirage 64 had
a speed trick that skips Verilator's work on the clock's falling edge by resetting its memory of the clock by hand,
and the copy had reset one of the two places Verilator keeps it, not both. With both, the test passed: every pixel of
every pattern, 921,600 of them, matched a reference worked out separately in C++. The finished picture ran at 41% of
real time, 24 pictures a second in the simulator. By 8:07 Phase 0 was committed. When I opened it myself later: "ok
great I see the color bars".

## Hello, and "HH!"

Phase 1 went in half an hour: the CPU stand-in, a 16 KB boot ROM where it starts, a system controller with the
machine's ID card, the Mirage 64's serial port grown to 32 bits, and a first program in C, compiled with the new RISC-V
compiler Claude had installed that morning. The CPU model was checked against **riscv-tests**, the official RISC-V
test suite: all 78 tests passed on the first run. That was suspicious enough that Claude broke the model on purpose
(subtraction adding instead), and the subtraction test failed. The tests were real.

Then the serial test, which plays a terminal at the other end of the cable. The greeting came out perfectly:

```text
Hello from the Mirage 2000!

CPU      : RV32ACIMSU
Machine  : 0x4D324B30 (M2K0: a Mirage 2000)
Built by : the lab bench
Clock    : 74250000 Hz
Memory   : 4 KB of DDR3 tested: OK
```

The test then typed "Hi!", and the machine echoed back **"HH!"**. The LEDs showed the last byte correctly, so the
characters had arrived; the second one was being *read* wrong. The serial port's receive queue shows a newly arrived
byte one clock late, and a read on exactly that clock got the previous byte while taking the new one. The Mirage 64's
6502 could never read that fast; a RISC-V polling in a loop could. One flip-flop fixed it, and the test now types 200
characters back to back and checks every one.

![The CPU panel, stopped at a breakpoint on main](images/02-cpu-panel.png)

*The new RISC-V CPU panel: registers, the code around the program counter, and a breakpoint on `main`.*

I tried it myself: typed into the terminal, paused the CPU, stepped through instructions one by one. "ok I validated
both... terminal and the stepping". I also admitted something: "I always forget the way to make the env active". I'd
just had the Mirage 64's Makefile changed to load the tools by itself, and asked for the same here, so now `make run` works in
any fresh terminal.

## Floating point, and the end of the day

The last job was the A25's floating-point unit. The model lets the PC's own FPU do the arithmetic, since both follow
the same IEEE 754 standard, and follows RISC-V's rules by hand where x86 differs (what a "not a number" result looks
like, how a too-large number converts to an integer). The 21 floating-point tests passed, 99 of 99 in all. The boot
program now reports RV32ACDFIMSU and adds a line computed by a single `fsqrt.d` instruction:
`sqrt(2) = 1.41421356`.

By 10:56 the CPU was complete. No board yet, and still no picture drawn by the CPU, but a machine that boots, talks
and does arithmetic, with every byte crossing the same pins the real A25 will use.

## Next time

The AROS study: how much of a 30-year-old operating system has to change for a CPU it has never seen. Then the boot:
the flash, the SD card, and the first Kickstart.

Deep dive: [Lesson 0: the workbench](../docs/lessons/phase-00-workbench.md), [Lesson 1: the CPU on a bus](../docs/lessons/phase-01-cpu.md),
[Lesson 1b: floating point](../docs/lessons/phase-01b-fpu.md).
