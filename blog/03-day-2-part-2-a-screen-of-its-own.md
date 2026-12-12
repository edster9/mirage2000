---
title: "Day 2, part 2: A screen of its own"
series: "How I Used Claude to Build the Amiga That Never Was (working title)"
date: 2026-12-11
chapter: 3
phases: "Phase 0b (1080p), Phase 2 (the boot), the chips' names, Phase 3 (Iris v1), the memory, OS-1 begun"
summary: "We had closed the day in the late morning. A question about the screen resolution reopened it, and by the end of the afternoon the Mirage 2000 booted Kickstart from an SD card, had named chips, drew its own screen, and turned out to have an operating system port waiting for it."
cover: images/03-console.png
---

# Day 2, part 2: A screen of its own

*I had closed Day 2 in the late morning, pushed everything to GitHub and cleared Claude's working memory. Then I asked one
small question about the screen, and the day started again. By late afternoon the machine booted the way an Amiga
did, its chips had names, it drew its own screen in Workbench blue, and a 30-year-old operating system turned out to
be closer than we thought.*

![Kickstart 0.2 on the Mirage 2000's own screen: 960 x 540 in 16 colors, doubled to 1920 x 1080](images/03-console.png)

*The first picture the Mirage 2000 draws from its own memory: Kickstart's console, white on Workbench blue, with an
orange cursor.*

## The pixels the monitor actually has

My question was simple: "what is our screen resolution? was it 1280x720? or was it something else?" It was 720p,
chosen in the morning. Claude checked the product page I linked for my monitor: a 15.6-inch portable LCD, **1920 x
1080 native**.

That changed things. An LCD has a fixed grid of pixels, and anything else you send it goes through the monitor's own
scaler. 720p on a 1080p panel is scaled by 1.5: one of our pixels becomes one panel pixel, the next becomes two,
blended. I mentioned the Mirage 64: "Right now for the Mirage 64 it is showing 640x480 at 59 Hz
and it looks good but I can't tell if scaling is taking place or not". It is: 2.25 times, which big chunky pixels
hide well and thin lines don't.

So the Mirage 2000 now always sends **1920 x 1080 at 60 Hz** and does all the scaling itself, in whole numbers. The
main game mode, 640 x 360, simply goes from x2 to x3. The desktop becomes 960 x 540, doubled.

One honest correction along the way. Claude first said 1080p needs 742.5 Mbit/s on each HDMI wire, then caught its
own mistake before changing anything: it's **1.485 Gbit/s**, twice that, and above the 1.25 Gbit/s figure that made
us pick 720p in the morning. Gowin lists HDMI 1080p60 for its own kit with a chip of the same family, so we're
betting on it, with 720p as the fallback. Board day will tell.

I also said something about the GPU, because performance is going to be the question for everything: "There's plenty
of room on this 138K fabric to build a very powerful GPU with multiple cores. Now, we also have to keep the spirit of
the design respectful for a computer of that generation." No desk in 2000 had an 8-core GPU. If we build one, that's
the what-if beyond the what-if, and this blog will say so.

![The geometry pattern at 1920 x 1080: 16 x 9 squares of 120 pixels](images/03-geometry-1080p.png)

*The test pattern redrawn for 1080p: still exactly 16 x 9 squares, a circle that's only round if the monitor keeps
the shape.*

## A Kickstart disk, reborn

The Amiga 1000 had a tiny boot ROM whose only job was to load Kickstart, the core of the operating system, from a
floppy into memory. Phase 2 gives the Mirage 2000 the same idea. The boot ROM looks for a file called `KICK` on the SD
card first, so a new Kickstart can be tried by copying one file. Then it looks in the flash chip. If it finds
neither, it says "No Kickstart found. Insert an SD card with a KICK file." and waits.

Every image is checked with **the Amiga's own Kickstart checksum**: add up every 32-bit word, carry any overflow back
into the sum, and a good image comes to exactly `0xFFFFFFFF`. It felt right to borrow that one.

The new boot test runs eight boots, including a damaged card and an erased flash, and one of them found a real bug.
In that case the flash is damaged, the boot ROM prints its "insert a card" message, and the test pushes a card in as
soon as it sees the words. The boot ROM never noticed. It had printed first and checked the card-detect switch
second, and the card arrived while the end of the message was still going out of the serial port. It saw "a card is
in", waited for that to change, and waited forever. Now it remembers what the switch said when it looked.

![The lab bench after booting from the SD card: the boot ROM's report, then Kickstart's own words](images/03-sd-boot.png)

*Booting from a card: the boot ROM finds FAT32 and the KICK file, checks it, and starts it.*

## Mira, Iris, Morgana, Aria, Ida

Before building the first real chip, I asked whether we should name them all first. The Amiga's chips had women's
names: Agnus, Denise and Paula, then Alice and Lisa, then AAA's Andrea, Monica, Mary and Linda. Claude suggested
names that also spell what each chip does: **Mira** (Memory Interface and Request Arbiter, and the start of *Mirage*),
**Iris** (Image Raster and Integer Scaler), **Morgana** for the 3D chip (from *Fata Morgana*, the mirage that paints
castles in the sky), **Aria** (Audio Rendering and Interpolating Array) and **Ida** (Input Devices Adapter). The
copper and the blitter keep their Amiga names. "I like option A the best. I think that's a good set."

## A screen of its own

Phase 3 built Iris, version 1: one screen from "chip RAM", any size, anywhere on the picture, scaled up by whole
numbers, with 1 to 16 bits a pixel. Chip RAM is the Amiga's name for the memory the custom chips can see. Ours will
be the SDRAM module; for now it's 512 KB of the FPGA's own memory, which happens to be what an Amiga 500 had.

Kickstart got a console on it: 960 x 540 in 16 colors, with white text on the Workbench blue every Amiga owner
remembers and an orange cursor. Then the bugs. Every line on the screen lost its first letter, because the cursor
moved back to the start of the line and erased the letter it landed on. A test that changed Iris's settings in the
middle of a picture produced a screen that never ended: Iris was waiting for a line count to be *equal* to a number it
had already passed. And the video test noticed the test pattern was now one pixel late, a single pixel at every
color-bar edge on every line. All three are fixed, and each one is a check in a test now.

## So what is Kickstart, really?

Then I stopped and asked about something I was confused by: "we have not ported over the open source AROS
project yet. So, what exactly is running right now in our Kickstart ROM, or is it more of a placeholder?"

It's a placeholder, and Claude said so plainly. There's no kernel yet: no tasks, no memory management, no
interrupts. What's real is everything around it: the boot path, the image format, the checksum, the chips. When the
operating system arrives, it goes into the same slot.

I asked about fonts too. On the Amiga, Kickstart carried one font in ROM, Topaz (in two sizes), so text worked before any disk was
read. Other fonts were hand-drawn bitmaps loaded from disk, one file per size; scalable outline fonts came later, with
AmigaOS 2. The font on our screen today is the PC's VGA font, borrowed from the Mirage 64 for the placeholder.

And memory. The board has 1 GB, which would have been absurd in 2000. "In my days, an Amiga computer, if it had 4
megabytes of RAM, that was a lot... people who had 16 megabytes worth of RAM in their Amigas were considered elite."
We settled on a well-equipped machine of its time: **32 MB of chip RAM and 128 MB of fast RAM, 256 MB maxed out**. "I
think that would have been an awesome computer of that generation."

## The port that already existed

Then we started the AROS study, the reading that should decide how the operating system gets here. Claude downloaded
AROS's source and found, in its `arch/` folder, six directories with `riscv` in the name. This morning we had written
that AROS has no RISC-V port. The current code says otherwise.

One of them, `riscv-virt`, is a 32-bit port for QEMU's standard virtual RISC-V machine. It runs in the CPU's machine
mode with no memory management unit, it's built for `rv32imafdc` with the `ilp32d` calling convention, and it starts
at address `0x8000_0000`. That's our CPU's instruction set, our compiler settings and our boot address. It's only at
early bring-up (it starts the kernel, runs its self-tests and halts), but it means our port is a new *board* for an
existing CPU port, modelled on that one's 1,200 lines, not a new kernel. AROS's display drivers also include one
for the Vampire's FPGA chipset, a close cousin of Iris, and AROS's built-in font is its own redrawn Topaz, free to
use.

The study's first notes are in [docs/os/aros-study.md](../docs/os/aros-study.md). Writing our own kernel stays the
fallback, and it looks less likely than it did this morning.

## Next time

Building AROS itself: its own cross-compiler, its `virt-riscv` target, and that first "early startup complete" in
QEMU. Then a timer and an interrupt controller for our CPU model, so AROS can say its first words on the Mirage 2000.

Deep dive: [Lesson 2: the boot](../docs/lessons/phase-02-boot.md), [Lesson 3: Iris](../docs/lessons/phase-03-iris.md),
and Lesson 0, section 9, on [native resolution](../docs/lessons/phase-00-workbench.md).
