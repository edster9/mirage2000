---
title: "Day 3: A real computer"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2026-12-12
chapter: 4
phases: "The AE350 memory map, interrupts, the pointer; AROS boots (OS-1 steps A-D); going public; the first pull request; Phase 4b (Iris's driver), Phase 5 (the SD card, Ida's keyboard and mouse)"
summary: "In one Saturday, AROS went from not built to booting on the Mirage 2000: its kernel, its shell, a window on our own display chip, a disk on our SD card, a keyboard and a mouse on our I/O chip. We also went public, sent AROS a first pull request, and found two bugs that had nothing to do with the code we were writing."
cover: images/04-aros-from-sd.png
---

# Day 3: A real computer

*On Saturday morning the Mirage 2000 had a boot ROM, a display chip and a placeholder where the operating system
should be. By noon AROS, the open-source AmigaOS, was booting on it from an SD card, drawing its own
windows on our display chip, and taking commands from a keyboard. Along the way the project went public, sent its
first pull request to AROS, and turned up a bug that had been hiding in our CPU model since the morning.*

![AROS booted from the SD card on the Mirage 2000: our Startup-Sequence's hello, Version, Dir and Avail, then the prompt](images/04-aros-from-sd.png)

*AROS's boot console on Iris, the Mirage 2000's display chip: every command in it came from the SD card.*

## The machine's real addresses

On Day 2 we had downloaded Gowin's manual for the system around our CPU, the Andes A25. It showed that our chips were
at addresses the real CPU never passes to the outside, so the first job of the morning was moving everything into
the window it does pass: chip RAM to `0xE800_0000`, each chip's registers 64 KB apart from `0xEF00_0000`.

Then interrupts. Until now the CPU asked every chip "anything for me?" over and over. The A25 has a machine timer and
an interrupt controller beside it, so Claude added both to our CPU model, and our chips got interrupt lines: Iris
raises one at the end of every frame, the UART when a character arrives. Kickstart 0.3 uses them for an uptime clock
and for typing. And Iris got a hardware mouse pointer: 32 by 32 pixels, three colours and transparent, the kind AROS
calls "3 plus 1", because it's what the Amiga's own pointer was.

![Kickstart 0.3: an uptime clock from the timer interrupt, and Iris's hardware cursor](images/04-pointer.png)

*Kickstart 0.3, the last of our placeholder, with the first pointer Iris ever drew.*

## AROS says its first words

AROS builds its own cross-compiler, GCC 16.2 patched for AROS: 11 minutes, once. Its 32-bit RISC-V target passed its
self-tests in QEMU, and then Claude made a board port for us, `riscv-mirage2000`, starting from that target. Our boot
ROM loads it like any Kickstart, checks the Amiga's checksum, and jumps. On the serial terminal came AROS's first
words on the Mirage 2000, and all five of AROS's kernel self-tests passed: the scheduler, the FPU across task
switches, pre-emption.

DOS came next, with a shell. With no disk and no display driver yet, it used AROS's emergency console, which talks
through the serial port. It stopped with a "bootstrap" alert instead of a prompt. The shell starts by duplicating
its current directory, and the emergency console had never learned to do that. A dozen lines fixed it, and `1>`
appeared, 0.18 seconds after reset.

## Going public, and a first pull request

Early in the morning the Mirage 2000's repository went public, with a website built from the blog and the lessons. I wanted
my name on it: "I really want this to be known as my work". The Mirage 64 followed, and both repositories now set
up their own toolchains, "so nobody who downloads these 2 repos runs into an issue."

The econsole fix was general, so we offered it to AROS as pull request #2706. I asked why nobody had found the bug
before, and Claude went looking. The answer was in AROS's own history: until three weeks earlier, DOS didn't check
whether that duplicate worked, so a failure slipped by unnoticed. A correct fix elsewhere (#2320, on 19 November)
made the failure fatal, and that exposed econsole's gap. Claude's first version of that explanation in the pull
request rested on reading the old code. I wanted more: "We want to be 100% sure for our first pull request to gain
some good reputation here." So Claude built AROS at the commit just before #2320 and at #2320 itself. The first
reached the prompt; the second stopped with the same alert as today's AROS. Only the two files #2320 changed were
recompiled between them. The pull request now says so, with the test.

## AROS on our own chips

The rest of the morning was about AROS's drivers for the Mirage 2000's own chips.

**Iris, the display.** A driver tells AROS what the chip can do: six modes that fill the 1080p picture exactly, from
1920 x 1080 down to 320 x 180, in 8 or 16 bits. A screen lives in chip RAM and Iris shows it in place, so moving a
screen means changing a register, never copying pixels. The first test passed and saved a screenshot of Iris's colour
bars: the test couldn't tell "it worked" from "nothing happened". Then AROS asked for a 1920 x 1080 screen, four
times our chip RAM, because the driver hadn't said which mode it preferred. Then the window came up with no words in
it: AROS builds each line of text in a bit of "chip memory", and our port had none to give. When I ran it myself:
"I see it. And the window comes up. It's very interesting. We're starting to get a real computer."

![AROS's boot console on Iris: AROS's banner and the shell's prompt in an Intuition window](images/04-aros-on-iris.png)

*The first window AROS drew on the Mirage 2000: Intuition's gadgets, AROS's banner, and the red pointer on Iris's
hardware cursor.*

**The SD card.** `sdspi.device` speaks to the card the way our boot ROM does, a block at a time. Claude built AROS's
commands and libraries for our CPU, and `make aros` now makes a card image with 132 commands, 24 libraries and our own
`Startup-Sequence`. `Version`, `Dir` and `Avail` ran from the card at once. `Info` didn't: the program loader said a
file had a kind of relocation that doesn't exist. The bytes were wrong.

The hunt was the best part of the day. AROS has `Sha256Sum`, so we compared checksums of files read by AROS against
the PC's: one library didn't match. AROS copied it back onto the card and the PC compared them byte by byte: one byte
missing in one block, one doubled in another. With interrupts switched off during the reads, the checksum came out
right every time. The cause was in our CPU model, not in AROS. An instruction that talks to our chips is tried again
until its bus transfer finishes, and the model checked for interrupts before every try. An interrupt in between made
the instruction run twice, so a byte sent to the SD card went out twice. A real CPU only takes interrupts between
instructions; now ours does too, and every test run compares those checksums.

**Ida, the keyboard and the mouse.** The last chip of the day was Ida, the I/O chip, at version 1: key events and
mouse moves come in on pins, which on the board will come from USB host cores. Two small AROS drivers, adapted from
AROS's drivers for the Amiga's own keyboard and mouse, read it 100 times a second. The test types a command into
AROS's window, the shell runs it, and the file it writes ends up on the card.

![A command typed on Ida's keyboard, run by the shell in AROS's window](images/04-typed.png)

*Typed on the keyboard, through Ida: the shell wrote the file to the SD card, and the test read it back on the PC.*

## The limits of the lab bench

Then I tried it myself. "I ran the AROS one, and the keyboard works. We're down to about 3 to 4% of actual speed, so
it's really crawling." The mouse was erratic, and once I clicked into the picture I couldn't get out: the lab bench
had grabbed my mouse, and the way out, F12, was easy to miss.

Claude changed two things. The lab bench now acts as a USB tablet: it tells Ida *where* my pointer is over the
picture, not how far it moved, and AROS's pointer goes exactly there. Real tablets and touchscreens work this way.
And nothing is grabbed any more: a click on the picture gives it the keyboard, and a click anywhere else takes it
back.

The speed is another matter. Every chip is simulated one clock at a time, 148.5 million clocks for each second of
the real machine, and we haven't built the copper, the blitter, the sound or the GPU yet. As I put it: "we're
reaching the limits of software simulation because there's so much happening in the overall hardware, and we
haven't even begun yet." The board is still on its way from China.

![The lab bench running AROS: the shell on the monitor, the boot log on the serial terminal, 5% of real speed](images/04-lab-bench.png)

*The whole lab bench: AROS's shell on the monitor, the boot ROM and the kernel on the serial terminal, and the
simulation at 5% of the real machine's speed.*

## Next time

The first big goal is in reach without new hardware: the Workbench, and a window moved with the mouse. That's AROS's
own desktop and its libraries on the card. After that, we decide whether to keep building on the lab bench or wait
for the board.

Deep dive: [Lesson 4: AROS boots](../docs/lessons/phase-04-aros-boots.md),
[Lesson 4b: AROS draws on Iris](../docs/lessons/phase-04b-aros-display.md),
[Lesson 5a: AROS's first disk](../docs/lessons/phase-05a-aros-disk.md) and
[Lesson 5b: Ida](../docs/lessons/phase-05b-ida-input.md).
