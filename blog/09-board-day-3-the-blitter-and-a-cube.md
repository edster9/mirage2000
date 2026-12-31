---
title: "Board day 3: A blitter, a cube and a lot of static"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2026-12-31
chapter: 9
phases: "7: Bella, the blitter; MirageMark and MirageMark3D; windows without tearing; HDMI's clock; the weekly AROS sync; OpenGL in software; the CPU's road to memory"
summary: "An evening and a New Year's Eve. The Mirage 2000 gets a benchmark, then its blitter, and draws almost three times as fast. Then black turns into static, a routine update makes everything slow again while every test says it's fine, and a cube turns on the Workbench, drawn by the CPU alone."
cover: images/09-cube.png
---

# Board day 3: A blitter, a cube and a lot of static

*The last day of the year began at 04:23 with "good morning... the board is plugged in again". A little after noon an
OpenGL triangle was on the Workbench. In between, black wasn't black, and a perfectly good update made the computer half as fast.*

![A coloured cube turning in a window on the Workbench, 10 frames a second](images/09-cube.png)

*OpenGL on the real board. No 3D chip yet: the CPU works out every single pixel, ten pictures a second.*

## A number first

Last time I ended with a list. We took it in order, and it starts on Wednesday evening, right after chapter 8.

The SD card went from one data wire to four, and from at most 2.8 to 7.3 megabytes a second. Then came windows that move whole instead of as an
outline. AROS can do that, but mine left "a trail of windows if I do it fast". The system
copied a window about ten times for every step of the mouse. Now it's copied once: 14 thousandths of a second instead of 131.

The next thing I wanted was the blitter, the Amiga's famous helper chip that moves blocks of picture around so the CPU
doesn't have to. But we agreed to build a benchmark first. Without one, "it feels faster" is all you ever have.

So there's now a program called **MirageMark**. It does 17 kinds of drawing, one second each, and gives a score.
The machine as it was that evening is 100, by definition.

![Two of MirageMark's tests: patterned rectangles and see-through pictures](images/09-miragemark.png)

*Two of the 17 tests.*

## Bella

The Amiga's custom chips had names: Agnus, Denise, Paula. Ours do too. Iris makes the picture, Ida listens to the
keyboard and mouse, and now there's **Bella**, the blitter. She fills, copies, cuts icons out along their edges, and
paints text and patterns. She has a door of her own to the main memory, right next to the CPU's.

That door is the dangerous part. The CPU keeps copies of memory in its caches, and if Bella changes the original, a
copy can be out of date. So she had to do 40,000 random jobs on the real board, each one checked.

| | The CPU alone | With Bella |
|---|---|---|
| Large rectangles | 18 million pixels/s | 207 million |
| Copies on the screen | 14 million pixels/s | 102 million |
| Icons cut out | 875 a second | 7,725 |
| Moving a window | 139 steps/s | 634 |
| **MirageMark** | **100** | **282** |

At 21:57 I wrote: "yeah everything feels faster." Then we stopped, and I unplugged the board for the night.

## Black isn't black

In the morning I pulled the Workbench down, and the black behind it was full of static, like an old television.

First we got rid of another flaw. A tall window that moved sideways was cut in two or three places, because it was
being copied while the picture was on its way to the monitor. Old Amiga programmers know the cure: know where the beam
is, and move things just behind it. That worked.

The static stayed. Claude put four coloured boxes on the screen, and I reported: black, blue and red fuzzy,
green and grey solid. That's a real clue. For black, blue and red the green part of the signal is zero, and on an HDMI
cable a zero is sent as the hardest pattern to read there is.

So was it the cable? I didn't think so. "I would have noticed the fuzziness in the early builds... but I never saw it."
So Claude loaded old builds and new ones, one after the other, and I sat close to the monitor and said what I saw.
It wasn't what we'd added. It was *where things had ended up*. HDMI needs a clock with 744 million ticks a second. The
tools had put the circuit that makes it at the bottom of the chip, while the HDMI pins are on the right. The clock had to
cross the whole chip, and how clean it arrived changed with every build.

Now that circuit sits next to its pins, and a build with this clock on the long road is refused. At 07:25: "looking very closely
and I don't see anything."

## The fence

Our roadmap has a 3D chip in it, Morgana. She's a long way off, but I wondered whether we shouldn't try OpenGL right now with
the CPU doing all the work. It would show us whether the software works, and it would give
Morgana a number to beat.

The first try was a grey window called GLTRI that wouldn't close, and everything around it crawled. "Something is
eating up CPU." It turned out to be more than one problem. The best one: the drawing library puts aside
some memory for every texture a program *might* use. That's 200 megabytes, before it has drawn anything. On a PC nobody notices. We
have 128 in total.

![A triangle blending from red to green to blue](images/09-triangle.png)

*OpenGL's "hello, world". This is the first one, in the lab bench.*

Before going on we kept a promise. Once a week we take in what the AROS developers have done, and this time it was 187 changes. One of
our lab tests complained, we fixed the cause, and then all of them passed. Claude told me the new system was good.

Then it ran MirageMark on the real board: **from 282 to 130.** Single pixels had gone from 186,000 a second to 6,000.

The reason was one tiny instruction called `fence`. It means "make sure everybody can see what I've written so far".
On most processors that's cheap. On ours, it sends the *entire* data cache back to memory. And the new system
said `fence` four times for every little thing it drew. The simulator had never minded, because in the simulator a fence costs
nothing. We only have one CPU core, so there's nobody who'd need to be told. We took them out: 272.

I like how honest Claude was about that one. "Good" had been said too early. There's a new rule now: no system goes onto my SD
card before the benchmark has run on the real machine.

## Slow, and that's the point

Soon the cube was turning on the real board too. We gave 3D a benchmark as well, MirageMark3D, with 13
tests. Plain triangles: 350,000 pixels a second. A turning ring with a texture on it: 3.6 pictures a second.
That's terrible, and it's what we wanted: a baseline, for the day when Morgana wakes up.

It also raised a question. In the simulator the cube turns 29 times a second; the real one does 10. The CPU was
waiting for something again. We measured, and it was memory: when the CPU copies a large block it gets 39 megabytes a second. Bella moves
over 800 in the same chips.

So the last job of the year was the road between the CPU and its memory. Our own cache sits on that road, and until today it
only answered when it was asked. Now it thinks one step ahead: whoever reads two pieces in a row will want the third as well, so it's fetched
before the CPU asks.

Again we tested the test. Claude built seven mistakes into the new cache on purpose, and one of them slipped through. So the
test got a new part aimed at exactly that gap. A little later Claude changed the design to make it fast enough for the chip,
made that very mistake for real, and the new part caught it.

At 15:21 it ran on the board:

| | Before | Now |
|---|---|---|
| The CPU reading a large block | 87 MB/s | 128 MB/s |
| The CPU copying a large block | 39 MB/s | 76 MB/s |
| MirageMark | 272 | 282 |
| MirageMark3D | 100 | 121 |

That isn't a miracle. Copying is twice as fast, 3D only by a fifth, so most of that time must go into plain
arithmetic. For that we'll need Morgana.

## Next time

Bella gets a second version: working while the CPU works, drawing lines, blending pictures. Then the desktop in the monitor's full
1080p, and after that this computer should finally make a sound.

Three weeks ago it didn't exist. Happy New Year.

Deep dive: [the benchmark, build by build](../bench/README.md), [the 3D one](../bench/3d/README.md), and
[our notes on the processor](../docs/ae350-notes.md).
