---
title: "Board day: The hardware has arrived"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2026-12-29
chapter: 7
phases: "B: the Tang Console: connecting it, 1080p over HDMI, the SDRAM, the CPU's first instructions, the DDR3"
summary: "The Tang Console came, and in an hour and a half the Mirage 2000 went from a design that had only ever run in a simulator to a real 800 MHz CPU printing our boot ROM's first words. On the way: a warning nobody had read, a memory that read back rubbish, a CPU without a clock, and a wrong setting in the main memory."
cover: images/07-test-picture.png
---

# Board day: The hardware has arrived

*For two weeks the Mirage 2000 had been a computer that existed only inside another computer. On the Tuesday evening
after Christmas I typed the line the last chapter ended on: "the hardware has arrived". An hour and a half later our
own boot ROM was talking to us from a real chip.*

![Eight colour bars, three fading bands and an orange square, inside a thin white frame](images/07-test-picture.png)

*The first picture we asked the board for: the test design's colour bars, fades and gliding orange square. This is
the lab bench's rendering of that design; on the evening itself the same picture was on my monitor.*

## Two weeks of waiting, one cable

The Tang Console is a small game console with a big FPGA inside, a chip whose wiring you can define yourself. Ours is
a Gowin GW5AST-138, and it has something rare: a real RISC-V processor, an Andes A25, built into the silicon next to
all that empty logic. Our plan since Day 1 has been to run AROS on that processor and to build the Amiga-style chips
around it.

Out of the box the board runs TangCore, a menu of retro consoles. It came up at once, so the FPGA, the power and the
HDMI were fine. The PC was another matter: Windows saw an "Unknown USB Device". We suspected the sharing between
Windows and Linux, then the cable. It was neither. The board has a little helper chip that decides what it is at the
moment the power comes on: if there's a PC on its USB port, it's a programmer; if not, it's TangCore's controller
port. So: PC first, power second. Windows then recognized it, and our design could go in.

One rule for the whole evening: our designs are loaded into the FPGA's own memory only, never into the board's flash.
Switch the power off and TangCore is back.

## "I see a test pattern"

We didn't start with the computer. If you load everything at once and the screen stays black, you know nothing. So
Claude wrote a design that does one thing, sending a 1080p picture and a line of text a second, checked it on the
lab bench, and loaded it.

"I see a test pattern," I could report at 19:23, "with a square at the bottom going from left to right."

That was the biggest question on our list since Day 2. 1080p at 60 pictures a second means almost 1.5 gigabits a
second on each pair of wires, on pins that weren't made for HDMI.

It hadn't worked quite as designed, though. On Day 5 we had been proud of our clock: you can't make 148.5 MHz from the
board's 50 MHz in one step, so we went through 27 MHz. On the real chip that chain was out of bounds: the oscillators
inside ran faster than Gowin allows. The tools had even said so on Day 5, in one warning among many, and then reported
that the timing was met. Nobody had read it. Now the clock comes from the crystal in one step, at 148.75 MHz, a
sixth of a percent fast, which the monitor doesn't mind. And our build now **stops** at that warning.

## A memory that reads back rubbish

Next, the chip RAM: the 32 MB of SDRAM on a little module, plugged into a pin header. The test writes all of it with
known values and reads it back. On the first try, 40 to 100% of it came back wrong, and differently in every build.

There were two reasons, and they're both about time. At 100 MHz a signal has ten nanoseconds for everything, and on
the way to a chip on a header, the wires count.

The first was where our registers sat. A register is the last stop of a signal before it leaves the FPGA, and
Gowin's tools had placed those wherever there was room, some near the pin, some far away. So every data line arrived
at its own moment. There are registers right in the pins for exactly this purpose. You have to ask for them.

The second was the memory's own clock. It has to arrive when the data is steady, not while it changes, so we send the
memory a copy of our clock, shifted a little. How much? You can calculate it, or you can ask the hardware. Claude built
a version for each of a row of shifts and let the memory test count:

| Shift, in steps of 0.104 ns | Wrong words, in 8 or 9 passes over 32 MB |
|---|---|
| 40 | 45 |
| 46, 52, 62 | 0 |
| 70 | 4 |
| 78 | 428,815 |

We took 56, the middle of the good part: 5.8 nanoseconds. It hasn't given a wrong word since.

## The CPU that never asked

Then the whole Mirage 2000. "Right now it is color bars," I wrote at 20:02. Not the same ones: this was the
computer's own test picture, the one it shows until the CPU takes over the screen. So our chips were running, and the
CPU wasn't.

How do you debug a computer whose CPU doesn't start? It can't print anything. The answer was a small piece of
hardware that needs no CPU. It watches the insides of the machine and, when the serial port is quiet, sends a line
like this:

```
Probe locks=F run=1 ddr3=1 cpu=1 rom=0012 80000048 chips=0003 E8000004
```

All clocks running, both memories up, the CPU released, and how often the CPU has asked our ROM for an instruction.
That last number was zero. It wasn't running wrong code. It had never asked for any.

The manual had the reason, in chapter 8. The processor's 800 MHz clock reaches it through a wire inside the chip, and
that wire starts at **one** particular clock generator. We had asked for a clock generator, the tools had picked one
of the others, and nobody complained. The CPU had no heartbeat. One line in our build now pins it to the right place.

It started, sent one single character over the serial port, and froze.

## One character

That character told us a lot: the CPU was fetching from our ROM and reaching our chips. Something it needed right after
that was broken. Claude wrote a tiny monitor program, 792 bytes, that doesn't use any RAM at all and lets us read and
write addresses by hand from the PC.

The chip RAM was perfect. The DDR3, the CPU's main memory, was not: whole groups of 16 bytes came back as rubbish, and
then one read was never answered. A CPU waits for its memory, however long it takes, so it was still waiting.

Gowin's memory controller comes with timings for some memory chip. Not ours. Our chip wants a clock more here, a few
more there, and one part of the circuit has to sit in a particular spot next to the memory's pins. We compared our
setup with designs that work on this board and corrected both things at once. I'd like to tell you which of them
it was, but that's the price of changing two things at the same time: we don't know. What we do know is the result.
Thirty-two megabytes written and read back, eight million words, no errors.

A last round of small registers for the slowest paths brought the timing back to where it has to be, and at
twenty-five past eight the serial port said:

```
Mirage 2000 boot ROM 0.2
SD card : none
Flash   : JEDEC ID 0B4018 (16 MB)
  Kickstart: empty (erased)

No Kickstart found. Insert an SD card with a KICK file.
```

This is the boot ROM we wrote on Day 2, compiled from the same file, running on an 800 MHz processor whose part
had been played, until that evening, by a C++ program on my PC. It looked for an SD card and asked for a Kickstart, as an Amiga
1000 would have asked for its Kickstart disk.

And I couldn't give it one, because my microSD card was somewhere else. "I have to get it in the morning," I wrote,
"so now its a good time to call it a day."

## What the lab bench couldn't know

It's worth looking at the evening's list. A clock out of range. Registers in the wrong place. A clock generator in the
wrong corner. A memory chip with other timings than the default. None of them was a mistake in the logic of our
computer, and all of them were invisible in a simulator, where a wire has no length and a clock just is.

It's also a compliment to the lab bench. The parts we had tested there, the boot ROM, the bus, the display chip and
Mira, went onto the board and did their jobs. That evening, the hardware found the mistakes that need hardware.

## Next time

An SD card, a keyboard, a mouse, and the question of the whole project: does AROS start on it?

Deep dive: the full list of what the board told us is in the
[board's README](../boards/tang_console/README.md). A lesson about it will follow.
