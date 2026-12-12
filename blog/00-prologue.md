---
title: "Prologue: What if the Amiga had kept going?"
series: "How I Used Claude to Build the Amiga That Never Was (working title)"
date: 2026-12-10
chapter: 0
phases: "the history, the idea"
summary: "The Amiga amazed the world in 1985, slowed down in the early 90s, and died with Commodore in 1994, its next two chipsets never finished. What if it had kept going? A former Amiga owner and Claude set out to build the answer: the Mirage 2000."
---

# How I Used Claude to Build the Amiga That Never Was

## Prologue: What if the Amiga had kept going?

*Let me take you back in time first. In 1985 a computer came out that could do things no home computer had done:
thousands of colors, real sampled sound, several programs running at once, and chips of its own that moved graphics
around while the CPU did something else. It was the Amiga. I owned one. Eight years later its makers were working
on chipsets that would have taken it much further, and in 1994 the company went bankrupt before any of them shipped.
This series is the true story of how I built, together with Claude, the machine that could have come next: the
Mirage 2000.*

## Back to 1985

On 23 July 1985, at a gala in New York's Lincoln Center, Commodore unveiled the **Amiga 1000**, at about $1,300.
Inside was a Motorola 68000, a 32-bit design on a 16-bit bus, running at about 7 MHz. Around it sat three custom
chips, and they were the real reason the Amiga felt like magic:

- **Agnus** ran the memory traffic for everyone else. It held the **copper**, a tiny processor that follows the
  picture as it's drawn and changes the chips' settings at any line, and the **blitter**, which copies and fills
  blocks of graphics without the CPU.
- **Denise** made the picture: up to 32 colors from a palette of 4,096 at 320 pixels across (16 at 640), sprites,
  two playfields, and a trick mode called HAM that could show all 4,096 at once.
- **Paula** played sound: **four channels of 8-bit samples**, fetched from memory by the chip itself.

And the operating system was years ahead: **preemptive multitasking** on a home computer. Several programs ran at
once, each with its own windows, on the Workbench desktop. The kernel, Exec, and most of the system lived in a ROM
called **Kickstart** (the very first Amigas loaded it from a floppy).

The **Amiga 500** followed in October 1987 for $699, and it became the best-selling model of the line. Estimates
for every Amiga ever sold come to around five million. The same year, Karsten Obarski's **Ultimate Soundtracker**
introduced the **MOD** file: four channels of samples, exactly what Paula could play, and the start of a whole
music scene. People pushed past Paula's four channels by mixing sounds in software: **OctaMED** played eight
channels by putting two through each of Paula's four, and its last version reached sixty-four.

## What came after, and what never did

**1990: ECS.** A modest update of the chips (the Amiga 3000, the Amiga 500+): more video modes, little more.

**1992: AGA.** The Amiga 1200 and 4000 brought **256 colors from 16.8 million**, and a HAM mode with 262,144.
It was an incremental step. Commodore had begun something much bigger in 1988, a chipset called **AAA**, and when it
fell behind, the smaller AGA was rushed out instead. Paula stayed as she was: four channels of 8-bit sound.

**1993: the CD32**, a game console built on the Amiga 1200. It came too late to save anyone.

**AAA, the Advanced Amiga Architecture**, was talked about in the trade press for years, and it was what Amiga owners
like me were waiting for. Its new sound chip, Mary, was described as **eight voices of 16-bit sound at up to 100 kHz**.
Fully working AAA chips were never produced. In 1993 Commodore set it aside: by the time it shipped, ordinary PCs
were expected to catch up with it, so a bigger jump was needed.

**Hombre** was that jump, on paper: a new 3D chipset built around a RISC processor from Hewlett-Packard (PA-RISC),
meant for a successor to the Amiga 1200, a game console called the CD64, and a 3D accelerator card. It dropped
compatibility with the old Amiga chips and the 68000 entirely.

On **29 April 1994**, Commodore International began liquidating its assets and filed for bankruptcy. AAA and Hombre
died with it. The Amiga lived on with other owners and a loyal community: AmigaOS 3.5 and 3.9 came out in 1999 and
2000, and in 1995 volunteers began **AROS**, an open-source re-creation of the Amiga's operating system that is still
going today. But the Amiga's hardware never took another big step.

## What if it had kept going?

Picture Commodore surviving 1994. AAA ships, then Hombre with its RISC CPU and its 3D. And around the turn of the
century, the next Amiga after those. It would have kept its soul: custom chips doing the heavy work beside the CPU (a
copper, a blitter, sound fetched from memory by its own chip), an operating system made of libraries with a Workbench
desktop, multitasking, and games that take over the whole machine. And it would have grown the way the industry did
by 2000: a fast RISC processor, a 3D graphics chip, wide screens, dozens of sound voices.

That machine is the Mirage 2000:

| | Amiga 500 (1987, OCS) | Amiga 1200 (1992, AGA) | AAA (planned, shelved 1993) | Hombre (planned, died 1994) | Mirage 2000 |
|---|---|---|---|---|---|
| CPU | 68000, about 7 MHz | 68EC020, 14 MHz | a 68000-family CPU | **PA-RISC** (HP) | **RISC-V**, built into the FPGA, 800 MHz (Sipeed's figure) |
| Colors | 32 from 4,096 (HAM: all 4,096) | 256 from 16.8 million | — | — | 256, 65,536 or 16.7 million, per layer |
| Screen | 320 x 256 / 640 x 512 (PAL) | up to 1280 across | — | — | **1280 x 720, 16:9** (game modes scaled from it) |
| Drawing help | copper, blitter | the same, unchanged | — | **3D** | copper, blitter, a **multi-core 3D GPU** |
| Sound | Paula: 4 voices, 8-bit | Paula: 4 voices, 8-bit | Mary: 8 voices, 16-bit | — | **64 voices**, 16-bit, reverb, and the Mirage 64's SID as a guest |
| What became of it | about 5 million Amigas in all | sold until the end | never produced | never left paper | being built: chapter 1 |

The Mirage 2000 is not a compatible Amiga. Old Kickstart ROMs, disks and games won't run on it, and that's not the
point. "This is more about: if I had to build a better Amiga, this is what I have built, in the spirit of the OS and
everything." If the plan works, its operating system will be a descendant of AROS, so the Amiga's way of writing
programs comes along, and so can a lot of open-source Amiga software, recompiled. And the MOD files that started
with four channels in 1987? "Now we can technically go up to a mod file that has 64 independent tracks." Every one
of them on its own hardware voice.

## Back to December 2026

I didn't put it in those words on the first evening. On Thursday 10 December 2026 I only knew I wanted a 32-bit
machine in the Amiga's spirit, built on a new FPGA board, the way my first project, the
[Mirage 64](https://github.com/edster9/mirage64/blob/main/blog/README.md), had been built. Its own story is the same question asked of the
Commodore 64.

The next day, deciding what era the machine belonged to, I said it plainly: "As an owner of the Amiga, we were
eagerly anticipating the next AAA chipset that never made it to the market." It never had a GPU. "So we're going
to pick it up from there, and we're going to build the machine they never had and add a GPU to it." Claude looked up
what came after AAA and found Hombre: a RISC CPU and 3D, almost exactly where our own decisions were already
heading. Commodore went bankrupt in 1994, AAA had been due around then, and that put the Mirage 2000, in my words,
"right on target for a 2000 computer". The Amiga of the year 2000.

That's the story this series tells, and I hope it won't be the last of its kind. Plenty of computers stopped
growing at some point. It's worth asking of each of them: what if it had kept going?

## Next time

Day 1: a new folder, a board still in the mail, and an evening of finding out exactly what we're building on, before
the first line of code.
