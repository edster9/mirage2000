---
title: "Day 4: The Workbench"
series: "How I Used Claude to Build the Amiga That Never Was"
date: 2026-12-13
chapter: 5
phases: "Between the days: what the machine is for (flagship programs, RayStorm, 68000 programs, colours, GPU cores); Phase 9 (the Workbench)"
summary: "Our first pull request to AROS was merged overnight. Then AROS's whole system went onto a card of its own, and after a morning of chasing a black screen, the Mirage 2000 booted to a Workbench: icons, a drawer opened with a double-click, a window dragged by its title bar."
cover: images/05-drawer.png
---

# Day 4: The Workbench

*The goal we set on Day 3 was the Workbench: AROS's desktop, and a window moved with the mouse. On Sunday morning it
took a few minutes to build and a few hours to see. The screen stayed black, and finding out why turned into the
best detective work of the project so far. By late morning a drawer window was being dragged across the Mirage
2000's desktop.*

![The Workbench on the Mirage 2000: the RAM Disk and the SD card on the desktop, the card's drawer open and dragged](images/05-drawer.png)

*AROS's Workbench on Iris, at 960 by 540 in 256 colours. The drawer window was opened by a double-click and dragged
by its title bar, both by the test that checks it.*

## Between the days: what it's for

After Day 3 closed, I kept talking with Claude about where this is going. It was a conversation, not code, but it
decided what the Workbench is for.

An Amiga game took over the whole machine and talked to the custom chips directly. AROS on a PC can't run those, and
neither will we: the Mirage 2000 isn't a compatible Amiga. I compared it to the Mac's move from the 68000 to the
PowerPC in 1994, when Apple ran old programs in an emulator while the system itself became native: "this is the
Amiga that never was from the Workbench perspective ... the goal really is to get some of the big flagship products
to actually run on our hardware."

So the plan is in two parts. Programs with source code get compiled for our RISC-V CPU and run at full speed.
Older programs that only exist as 68000 code can go through AROS's 68k emulator, `m68kemu`, once it's ported to our
32-bit CPU. For the toolkit, AROS already has its own version of MUI, the GUI library most late Amiga programs used:
it's called Zune, and it comes with the Workbench. For the flagship I picked RayStorm, a 3D raytracer and modeller
from the late 1990s that became open source in 2014: "Raystorm, I think, is going to be our big flagship port with 3D
support." Its Amiga version is built on MUI, and its Windows version already has an OpenGL view, the part our GPU
could one day draw.

Two more ideas came out of that evening. The Workbench was always starved of colours: 4 on the original Amiga, and as
I remember the 1200, setting it to 32 made the whole desktop crawl. "This is one area where once we have our hardware fine-tuned, our
Workbench will run in 256 color mode or even higher." And for the GPU, when we get there: build it for several cores
from the start, "just start with 1 or 2, and then we can add more and more as our FPGA fabric allows."

## A merge, and a build

On Sunday morning our first pull request to AROS, the shell fix from Day 3, had been merged by one of AROS's core
developers, with no changes asked for. The two "failed" checks in my email had never run at all: GitHub holds the
checks of a first-time contributor until a maintainer approves them, and marks them failed when the pull request
closes first. The same checks passed on the merged code.

Then the Workbench itself. Until now our SD card held AROS's commands and a few libraries. The Workbench is
everything else: Wanderer (AROS's desktop), Zune, fonts, icons, preferences, datatypes, tools. I chose the full
standard set rather than a minimal one, so we would see every porting gap at once. AROS has a target for exactly
that, `workbench-complete`, and three things stopped it on the way. Mesa, AROS's OpenGL library, wanted a Python
package that my shell's Python didn't have (the system's did). A Zune class merged into AROS only the day before
didn't compile on our CPU: on our target `DoSuperMethod` is a macro, and the C preprocessor splits a macro's
arguments at commas inside braces. That one is a small general fix, committed on its own, a candidate for our second
pull request. And one library the Workbench needs, `posixc.library`, turned out to belong to another target.

The card got a surprise too. One of AROS's files is called `AUX`, and `AUX` is an MS-DOS reserved device name: a
FAT card made on a PC can't hold it, and the tool that writes our cards refused it without a word.

## A black screen

The first boot from the new card showed nothing. Black, for a whole minute of machine time, and nothing on the
serial port after the SD card said hello. Each experiment costs about ten minutes of real time on the lab bench, so
the morning became a hunt, one question at a time.

Was it hung? Booted with the serial-port shell, the AmigaDOS command `set echo on` makes a script print every line
before it runs it. The whole startup script ran, to the last line. AROS's standard script simply prints nothing when
all goes well, and AROS only opens its boot window when something is printed.

Then where was Wanderer? Started by hand, it answered "0" at once, and AROS's task list showed it gone five seconds
later. Wanderer detaches from the shell: that "0" was the launcher's answer, not Wanderer's.

Then what was the display chip told? Claude gave the CPU model a logic analyzer for the bus, a switch that prints
every write the CPU makes to a range of addresses. On Iris's control registers, a whole boot showed two writes: the
border black, the chip on. No screen, ever.

Around then I asked whether we should stop and switch to a bigger, more expensive model at a higher effort setting.
Claude's answer was that the hours were going into waiting, not thinking: each boot takes ten minutes, and the
decisions between boots take seconds. The better speed-up was running experiments side by side, since the PC has 22
cores and each lab bench uses one. So the next round was four boots at once: one card without AROS's theme, one
without the compositor's settings, one without either, and one with Wanderer rebuilt to report what it was doing.

![The first Workbench screen: Wanderer's title bar, and IPrefs asking for a library](images/05-first-screen.png)

*The first time the Workbench screen appeared, from the card without the theme, with a complaint from IPrefs about
the missing library.*

The cards without the theme brought up the Workbench screen. Wanderer's own messages on the card with the theme
said why the others didn't: "Couldn't lock screen!" AROS's theme decorates window borders and gadgets with pictures,
and declares itself true-colour only. Intuition never checks that. On our 256-colour screen the themed decoration
fails, so the screen fails to open, and Wanderer quits without a word. AROS on a PC always runs in true colour, so
nobody had met this before. For now our card leaves the theme out, and Intuition draws its plain look.

![The Workbench, 18 seconds after power-on](images/05-desktop.png)

*With the theme left out and the library added: AROS's backdrop, squeezed into the 20 colours a 256-colour screen
leaves it, and the RAM Disk and the SD card.*

## A click too quick

Then the test for the goal itself: `make test-workbench` boots the card, double-clicks the Mirage2000 icon, and
drags the drawer window by its title bar. Its first double-click did nothing. AROS's mouse driver looks at the
buttons 100 times a second, and the test had pressed and released between two looks. A real hand holds a click for
about a tenth of a second, so on real hardware it can't happen; but at the lab bench's few percent of real speed my
real click lasts only a few machine milliseconds, and it can. The lab bench now holds every button change for at
least 20 machine milliseconds.

The second run grabbed the wrong title bar: the screen's, not the window's. The whole Workbench screen slid down,
the way Amiga screens always could, on our own display chip. The third run grabbed the window's, and the window
moved exactly as far as the mouse did.

When I ran it myself, the desktop took several minutes to appear. "It finally came up and does work ... very slow
... but at least the code works." The slow part is mostly our SD card driver, which keeps the CPU spinning while it
waits for each byte.

## Next time

The Workbench is limited by one thing now: chip RAM. Iris's 512 KB of block RAM holds exactly one 960 by 540 screen
in 256 colours, so no 16-bit Workbench and no theme. That memory was always a stand-in. As I said today: "our Mirage
2000 was never going to be without the SD-RAM module anyways." The module itself has already arrived; the board
hasn't. So Day 5 begins with Mira, our memory controller, and the 32 MB SDRAM on the lab bench, starting from the
SDRAM controller the Mirage 64 already has. Then the Workbench in thousands of colours, and then the real question
of whether to keep going on the lab bench or wait for the board.

Deep dive: [Lesson 9: the Workbench](../docs/lessons/phase-09-workbench.md).
