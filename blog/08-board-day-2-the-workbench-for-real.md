---
title: "Board day 2: The Workbench, for real"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2026-12-30
chapter: 8
phases: "B: AROS on the board from the microSD card; the crash inside the CPU; a USB host for the mouse; a 256 KB cache; the desktop straight from main memory; the SD card's block collector"
summary: "AROS boots to its Workbench on the real Tang Console. The first hours went into what was broken: caches that were off, a crash that turned out to be a fault of the processor itself, a mouse nobody could talk to. The rest of the day went into what was slow, always the same way: measure first, then fix what the numbers point at."
cover: images/08-on-the-board.png
---

# Board day 2: The Workbench, for real

*At 08:43 I put the SD card into the board and saw colour bars. At 08:50 I saw nothing at all. At 09:03 I wrote: "I
see the desktop now... it just booted to it." The rest of the day was about making it a computer you'd want to use.*

![The Workbench on the real board, with the disk's window and the Prefs drawer open](images/08-on-the-board.png)

*Not a simulation: the Mirage 2000's own screen, read out of the real board's memory and sent to the PC over the
serial cable.*

## Two switches

The colour bars had a simple reason. The card socket has a little contact that says "there's a card in here", and on
this board it always says no. The boot ROM now asks the card itself.

The blank screen was better. AROS was running, just unbelievably slowly, and there were two reasons.

The first: **the processor's caches were off**. A cache is a small fast memory that keeps what the CPU used last, and
without it every single instruction waits for the main memory. After a reset the A25's caches are off until the
software switches them on. Nothing of ours did. On the lab bench our simulated CPU always had its cache on, so
nobody had noticed. The boot ROM's very first instruction now does it, and a memory test ran about 20 times faster.

The second: AROS thought the CPU's timer ticks 10 million times a second. Claude measured 148,750,002. So the
operating system, which wants to be interrupted 100 times a second, was interrupted 1,487 times.

With both fixed, the Workbench was on my monitor, on a real RISC-V processor. We've been working towards that sentence
since 10 December.

It had black bars at the sides, which worried us for ten minutes. Claude put an orange square of exactly 400 by 400 pixels on
the screen, and I measured it with a ruler. It was the monitor's own 4:3 setting.

## "Software Failure!"

Then AROS showed its version of the Amiga's Guru Meditation: a "Software Failure!" dialog, at every start. Before I could
send a picture of it, it had collapsed into its title bar. So we taught AROS to report crashes over the serial cable too.

The report pointed at the program that draws the window borders, and at a floating point instruction with an invalid
rounding mode. That's a setting that says how to round, 0 to 4, and it held something else. Nobody had ever set it to that.

We'd used a lab bench until now to ask what our hardware does. This time we asked the real processor. Claude wrote a small
program, `cpuprobe`, that tries unusual things on the A25 and prints what happens. And there it was. When a program
loads a value from memory through a pointer it has only just got, and writes it straight into the floating point
control register, this chip writes the wrong thing: not the value, but the low bits of the **address** it came from.

AROS did exactly that when it switched from one task to another. So a task could wake up with a
rounding mode made from a piece of an address. The cure is one extra instruction in between:

```
lw    a4, 0(a5)     # the saved value, through a pointer
mv    t0, a4        # any instruction that uses it will do
fscsr t0            # now it's safe to write
```

This sort of thing is what I like about the project. You start with a crashed dialog box and end up inside the
silicon. The simulated CPU on the lab bench got stricter that morning too: where the real one refuses something, the
model now refuses it as well.

At 10:51: "ok I see workbench with no errors."

## A mouse from this century

The keyboard worked from the start, the mouse didn't. The USB block we'd borrowed speaks "low speed", the USB of old
keyboards and mice. My wireless mouse has a little receiver that speaks "full speed", eight times faster.

So Claude wrote a USB host of our own, in Verilog, and tested it on the lab bench against simulated mice that answer late,
send damaged packets, or get unplugged in the middle of a sentence. Every test passed, and my receiver still
didn't work. We needed to listen in: a recorder inside the FPGA that writes down every word between the port and the
receiver. The receiver took its new address politely, and then never answered to it. PCs reset a USB device twice before giving
it an address, and it turns out this receiver counts on it. Two resets, and at 11:32 I could write: "the mouse is working now."

## "Pretty slow overall"

Now I could play. I opened windows, typed in the shell, listed directories. My report: "overall working but
pretty slow overall... in drawing and refreshing screens."

My guess would have been the drawing, and the cure for that is the Amiga's own: a blitter, a chip that moves pictures so
the CPU doesn't have to. It's on our list. But we agreed to measure first, and the measurements said something else.

Every time the CPU needed something that wasn't in its cache, it waited 1.8 microseconds. That's more than a thousand of
its clock cycles. Our main memory, DDR3 that should be quick, was delivering **17 megabytes a second**. The
bottleneck was the ready-made bridge between processor and memory. No blitter would have helped with that.

So Claude replaced the bridge with one of our own, with a second cache in it: 256 KB, made from the FPGA's block RAM. It
got a test with 1.8 million memory accesses of every kind, and to test the test, Claude broke the cache in seven different ways and
checked that each one was caught. On the board: from 17 to 168 megabytes a second.

I tried it: "about twice as fast."

## The game of the day

That became the rhythm for the afternoon. I try it and say what still feels wrong. Claude measures where the time goes, with a
profiler that notes a thousand times a second what the CPU is doing. We fix the biggest thing. Repeat.

**Dragging the whole Workbench screen down by its title bar**, the famous Amiga trick, was very sluggish. On an Amiga
that costs nothing, because the display chip simply starts somewhere else. Our display chip can do that too, but AROS
didn't know, and painted all two megabytes of the picture again at every step of the mouse. Now it asks Iris to move
the picture. Me: "way faster... 10x or more."

![The Workbench screen dragged down](images/08-screen-down.png)

*The Workbench pulled down by its title bar. Iris, our display chip, just starts drawing it lower. (This one is from the lab
bench.)*

**Starting up** was 83% waiting for the SD card. The CPU was asking the card's controller "is the byte here yet?"
for every byte. Now the controller collects whole runs of blocks by itself, and the CPU picks them up in one go. AROS's file
system got a better memory for what it has already read.

**Scrolling** spent more than 70% of its time copying the finished picture into the chip RAM, where Iris could see it. So Iris
learned to look into the CPU's main memory directly. The copy is gone.

And one was just a setting. Scrolling through a drawer still flickered, because AROS keeps the drawer's wallpaper still while the icons
move, so everything has to be painted again at every step. Let the wallpaper move along: "now its very smooth".

| | In the morning | In the evening |
|---|---|---|
| The CPU reading main memory | 17 MB/s | 168 MB/s |
| Reading the SD card | 0.5 MB/s | 2.8 MB/s (in the lab bench's test) |
| Work to start the Workbench (first measured in the afternoon) | 21.5 s | 6.7 s |

In between came the small things that make a computer yours: the mouse wheel scrolls, and a click on a window brings
it to the front. The mouse also had one last prank. After some restarts it came up dragging the whole Workbench up and
down, as if its button were stuck. As far as we can tell, the receiver had refused to switch to the simple kind of
report we ask for and was sending its own, which starts with a number that we read as "left button held". The host
now makes sure.

## A photo from the inside

For this chapter I asked Claude whether it could take screenshots. In the lab bench, always. On the real board,
nobody had thought of it. So while I was away for an hour, AROS got a second shell on the serial cable, next to
the normal Workbench, and a secret key: Ctrl-P reads the picture out of memory and sends it to the PC as text.

![The first photo from the board: the Utilities drawer, with a garbled title, and the clock](images/08-first-photo.png)

*The first photo, drawer and clock opened from the PC. Look at the drawer's title. (And no, it wasn't noon: this computer
doesn't know the time yet.)*

The first photo came with a bug in it. The drawer should be called "SYS:Utilities". When another program asks AROS's
desktop to open a drawer, the name arrives in a message, and the window kept pointing at the name inside that message
after the message had been thrown away. Whatever used that memory next became the title. The window now keeps a
copy of its own; that version goes onto the SD card next.

We're not where we want to be. The SD card can be faster still, there's no blitter yet, no copper, no sound. But look at what
kind of list that is. Yesterday evening the question was whether the hardware would work at all.

## Next time

The list for the next days is long: a faster SD card, a benchmark that tells us after every change what it brought,
whole windows moving instead of outlines, the blitter, the desktop in the monitor's full 1080p, music. And further out
a game that takes over the machine, and our own GPU.

Deep dive: [what the board told us](../boards/tang_console/README.md) and
[our notes on the processor](../docs/ae350-notes.md), with the fault and the measurements.
