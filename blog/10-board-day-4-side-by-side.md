---
title: "Board day 4: Side by side"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2027-01-01
chapter: 10
phases: "6: Bella version 2 (blending, side by side with the CPU, lines, small jobs); MirageMarkZune; sizing drawers; a grey bar; what a fence does on the A25"
summary: "New Year's Day. The blitter learns to mix colours and to work while the CPU works. I break a window by being impatient, and the fault turns out to be older than our computer. Then, late in the day, one small instruction that we thought we understood turns out to do something worse."
cover: images/10-see-through.png
---

# Board day 4: Side by side

*The year began with a score of 282 and ended its first day with 428. The most interesting part of the difference is a
mistake in our own understanding, found because a small box took too long to draw.*

![Hundreds of see-through pictures on top of each other in a window on the Workbench](images/10-see-through.png)

*See-through pictures, drawn on top of each other by Bella. In the morning the CPU still had to do this.*

## Mixing colours

Bella is our blitter, the chip that fills and copies blocks of picture so the CPU doesn't have to. On Wednesday she
learned to fill, copy and cut out. For New Year's Day we had a list for her second version: mix colours, work at
the same time as the CPU, and draw lines.

Mixing came first. A modern desktop is full of it. Smooth letters are a mix of the letter's colour and whatever is behind
it, and so are icons with soft edges. For every single pixel, somebody has to work out "a bit of this, a bit of that".
The CPU did it at 9 million pixels a second. Bella does 57 million.

While that was being tested I looked over at the monitor and wrote that "the window itself looked like garbage drawing,
unless that was the intent." It was. The test paints a thousand random see-through scraps and checks each one against the
formula AROS uses. It isn't pretty, but it was right a thousand times out of a thousand.

I also asked for a second benchmark. Zune is the toolkit that AROS programs build their windows from: buttons, lists,
sliders. The big programs I want to see on this machine one day will all stand on it. So there's **MirageMarkZune** now, with
14 tests and a score of its own.

## Two of them at once

Until this morning the CPU gave Bella a job and then stood next to her, waiting. That's a waste of a good helper. Now it
hands over the job and goes on.

It sounds like a small change. It's the kind of change that breaks things once a week, in a way nobody can repeat. If
the CPU touches a pixel that Bella is just about to paint, one of them wins, and it's not always the right one.

So Claude wrote a test where four programs draw at once and each keeps its own account of every pixel. Then it tested the test:
five versions of the driver, each with a mistake put in on purpose. **The test found none of them.** It was too slow with its
own bookkeeping, so Bella had always finished before anything could go wrong. After a rewrite it caught all five within seconds,
and only then did its "0 wrong" for the real driver mean something.

## The impatient mouse

Sizing a drawer window had been the last thing that still felt slow. The reason was almost funny. For every new size, the
Workbench threw all its icons away and loaded them again from the SD card. Now it keeps them, and a step that
took 137 thousandths of a second takes 60.

I tried it, and it was clearly faster. So of course I pulled the window narrow and wide as fast as I could, and "it
basically leaves a little gray vertical bar."

![The same window twice: on the left as it should be, on the right with a wide grey bar at its left side](images/10-grey-bar.png)

*Left: as it should be. Right: what an impatient mouse gets.*

Claude wrote a program that pulls a window about the way I did, and it had the fault in the first round. The explanation took longer.
Its first theory was the icon list: wrong. Then it suspected the new side-by-side drawing, but the version from before had
the bar, too. In the end it set a trap in the driver: who is painting grey *there*?

It was AROS itself. When a window reaches past the right edge of the screen, the system has to clear a piece of the saved
picture. It cleared the right amount at the wrong end. That's in the system we built on, not in our code, and you'd
have to be very fast or very unlucky to notice it. We fixed it in our copy.

Later I sat down and just used the machine for a while, and wrote: "I am testing overall performance and its the best it has
ever been so far."

## The line that didn't need a blitter

Lines were supposed to be Bella's as well. But she works on 16 bytes at a time, side by side, and the pixels of a slanted line
lie far apart in memory. She'd fetch 16 bytes to change four of them.

So we looked at why lines were slow to begin with. AROS made two separate calls for every single pixel. The driver now walks
along the line and writes the pixels itself. A line of 200 pixels went from 43 millionths of a second to 6, with no new
hardware at all. MirageMark: 366.

## What a fence really does

The last job for the day was small things. A desktop is made of little boxes and short words, and a box of 32 by 32 pixels
took 39 millionths of a second. Bella needs fewer than nine. Where was the rest?

In the last chapter I told you about `fence`, the little instruction that means "make sure everybody can see what I've
written". On our CPU it sends the whole cache back to memory, and we had taken it out everywhere but
in one place, where it's needed: before Bella starts. One per job. That seemed fair.

Then Claude measured what happens *after* one. Reading eight kilobytes that the CPU has just used takes 1.3 millionths of a
second. After a `fence`: 45. It doesn't only send the cache back. **It empties it.** With every little box, the
CPU forgot everything it had been working on and had to read it all again.

There's a cheaper way to be sure. Claude had an idea, was confident about it, and built a test, with a version that does
nothing at all as a comparison. More than half of the copies came out wrong. With the clever idea: also more than half.

That was worth some detective work, because it turned out there were two faults, and the `fence` had been hiding both. The CPU has
a command that says "write this line back and forget it". Under some conditions it just doesn't, about once in 35 times. We didn't find
that in the manual. And the last thing the CPU writes can sit in its pocket for a microsecond or more before it leaves.

Now the lines are written back first and forgotten in a second step. Then comes one extra line of our own, which we read back:
once that one has arrived, all the others have. In 40,000 copies at the worst possible moment, none was wrong. Without that
last step, 344 were.

The same measurement showed something else that had nothing to do with drawing. AROS has two tiny functions, Forbid and
Permit, that keep other programs out for a moment. They're called all the time. Each one put 16 numbers aside, added one, and fetched
all 16 back. Now they just add one.

| | This morning | Tonight |
|---|---|---|
| Small boxes | 34,000 a second | 109,000 |
| Single pixels | 131,000 a second | 241,000 |
| See-through pictures | 9 million pixels/s | 57 million |
| Moving a window | 549 steps/s | 772 |
| **MirageMark** | **282** | **428** |
| **MirageMarkZune** | **97** | **138** |

Not everything went up. "Copies on the screen" dropped from 100 to 87 million pixels a second. That one waits for the
monitor's beam, and it now waits at a different moment. And anything the CPU does completely alone is a few percent slower, a price we
paid so that the chip with the new Bella meets its timing.

## Next time

Bella moves around 900 megabytes a second when she fills. The memory could do 3,200 on paper. I'd like to know where the rest goes before
we give her four times as many pixels, so that research comes first, and then the desktop in full 1920 by 1080.

There's one more wish on the list. At the moment this computer forgets what it is when I pull the plug, and my PC has to tell it
again. "At some point we should also make the board boot directly into our OS on power-on." Switch it on, and the Workbench comes.
Like a real one.

Deep dive: [the benchmark, build by build](../bench/README.md), [the Zune one](../bench/zune/README.md),
[the tests on the board](../sw/boardtests/README.md), and [our notes on the processor](../docs/ae350-notes.md).
