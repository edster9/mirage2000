# Lesson 9 — The Workbench

*Day 4 of the Mirage 2000 (Sunday 2026-12-13), morning. AROS's whole system goes onto a card of its own, and the
Mirage 2000 boots to a desktop: Wanderer, AROS's Workbench, with its icons, a drawer window opened by a
double-click and dragged by its title bar. Most of the morning went into a black screen, and into the hunt that
explained it.*

![AROS's Workbench on the Mirage 2000: the RAM Disk and the SD card on the desktop, the card's drawer open](img/phase-09-drawer.png)

## 1. What "the Workbench" is

On the Amiga, the Workbench was two things: the disk you booted from (the system's files) and the desktop program
on it (icons, drawers, windows). AROS keeps both ideas:

- **the system**: the folders an Amiga user knows: `C:` (commands), `Libs:`, `Devs:`, `Fonts:`, `Prefs:`,
  `Locale:`, `System:`, `Tools:`, `Utilities:`, plus `Classes:` for **Zune**, AROS's version of MUI (the GUI toolkit
  most Amiga programs of the late 1990s were written with);
- **the desktop**: **Wanderer** (`SYS:System/Wanderer/Wanderer`), itself a Zune program.

The boot goes like this: the Kickstart (from the flash) mounts the card as `SYS:` and runs `S:Startup-Sequence`.
AROS's standard script sets up the assigns (`FONTS:`, `LOCALE:`, `ENV:`), copies the saved preferences to `ENV:`,
loads the datatypes (the code that reads pictures and sounds), starts **IPrefs** (it applies the preferences: fonts,
pointer, palette, screen mode), and ends with Wanderer. Until Day 3 our card had only the commands and a few
libraries, and our own short script; now it has everything.

## 2. Building AROS's whole system

Our AROS build (`../aros-build/mirage2000-riscv`) had built the kernel, the commands and some libraries. The whole
Workbench is one target, `make workbench-complete`: a few minutes a run on the PC's 22 cores, built for 32-bit
RISC-V for what may well be the first time. Three things stopped it on the way:

1. **Mesa needs Python's `mako`.** AROS builds Mesa (OpenGL) as part of the Workbench, and Mesa's code generators
   are Python scripts. The system's Python has `mako`; the shell's PATH put another Python first (a version manager's
   3.12) that hasn't. Building with `/usr/bin` first on the PATH settled it.
2. **A new Zune class didn't compile for us.** `Ruler.mcc`, merged into AROS the day before, called
   `DoSuperMethod(..., (IPTR)(struct TagItem[]){ {A, b}, {TAG_DONE, 0} }, ...)`. On our CPU `DoSuperMethod` is a
   macro (AROS defines it as one where `AROS_SLOWSTACKMETHODS` is set), and the C preprocessor splits a macro's
   arguments at every comma that isn't inside **parentheses**: commas inside braces don't count. Naming the array
   first fixes it on every target. It's a general fix, committed on its own in our fork: a candidate for a
   pull request to AROS.
3. **`posixc.library` was missing.** IPrefs needs it, and it isn't part of `workbench-complete`: it belongs to the
   top-level `AROS` target, with the C libraries (`compiler-posixc`, `compiler-stdcio`). Built those too.

## 3. The card

`make aros-workbench-card` puts the system on a 512 MB card (205 MB of it used, 6,125 files): everything the build
installs, all but `Developer/` (headers and link libraries, 260 MB, for building programs, not for running them).
It's FAT32, written by mtools from the PC, like Day 3's card. Two files are left out on purpose:

- **`Devs/DOSDrivers/AUX`**, AROS's serial-port shell. `AUX` is one of MS-DOS's reserved device names (with `CON`,
  `PRN`, `NUL`, `COM1`-`9`, `LPT1`-`9`): a FAT card can't have a file called that on a PC, and mtools refused it,
  silently (an exit code of 1, no message). The rule now stages the files (hard links, so nothing is copied) and
  leaves out any such name, saying so.
- **The theme** (`Prefs/Env-Archive/SYS/theme.var`): that's section 4.

Day 3's small card stays: `make test-aros` uses it (its tests expect a shell prompt on the screen).

## 4. A black screen, and the hunt

The first boot from the new card showed nothing: black, for a whole minute of machine time. Nothing on the serial
port either, after `[sdspi] SD card: 512 MB`. The hunt, step by step, because each step is a tool worth knowing:

1. **Is it hung?** Booted with the serial-shell Kickstart, the boot console is the UART, so everything a script
   prints arrives in the lab bench's log. `set echo on` makes the AmigaDOS shell print each script line before it
   runs it: the whole Startup-Sequence ran, to the last line, in 25 seconds. Not a hang: **AROS's standard script
   prints nothing when all goes well**, and AROS opens its boot window only when something is printed. Day 3's
   window appeared because our own script said hello.
2. **What happened to Wanderer?** Typed by hand at the prompt, `WANDERER:Wanderer` returned 0 at once, and `TaskList`
   (every task, not just the shell's) showed no Wanderer five seconds later. Wanderer is built to **detach**: the
   shell's "0" was the launcher's, not Wanderer's. Wanderer had quit.
3. **What did Iris see?** A logic analyzer on the bus: the CPU model gained `M2K_TRACE_WRITES=lo-hi`, which prints
   every write the CPU makes in that address range. On Iris's control registers, a whole boot showed two writes: the
   border black, Iris on, 8-bit. No screen address, no size: **no screen was ever shown**.
4. **Four experiments at once.** Each boot is several minutes, but the PC has 22 cores and each lab bench uses one.
   Three variants of the card ran side by side, one with the theme left out, one with the compositor's preferences
   left out, one with both; a fourth ran Wanderer rebuilt with its debug messages on. Without the theme the
   Workbench screen came up. With it, Wanderer's own words: `CreateDrawerWindow: Couldn't lock screen!`.

![The first Workbench screen (theme left out): Wanderer's title bar, and IPrefs asking for posixc.library](img/phase-09-first-screen.png)

The cause, in AROS's source: the theme's decorations (the pictures for window borders and gadgets) declare
themselves **true-colour only**, and Intuition never asks. It builds the themed decoration for every new screen;
on our 256-colour screen that fails, so the screen fails to open, and Wanderer, finding no screen, quits quietly.
AROS on a PC is always true colour, so nobody had met it. For an 8-bit Workbench the card leaves the theme out and
Intuition draws its plain built-in look. The theme comes back when Iris shows 16- and 32-bit screens; and Intuition
could fall back to the plain look by itself (one function, `int_LoadDecorator`): another candidate for AROS.

That first screen also asked for `posixc.library` (section 2). With both fixed:

![The Workbench, 18 s after power-on: the backdrop in 20 colours, the RAM Disk and the card](img/phase-09-desktop.png)

The backdrop picture is true colour; the datatype remaps it to the few pens a 256-colour Workbench screen leaves it
(it shares the palette with the icons and the windows), hence its 20 colours.

## 5. The test, and a click too quick

`make test-workbench` boots the card and checks the Day 4 goal: the desktop comes up and holds still, Wanderer's
title bar and its text are there, a **double-click** on the Mirage2000 icon opens its drawer, and dragged by its
title bar the window moves exactly as far as the mouse did. The lab bench's tablet points, Ida's buttons click.

Its first run double-clicked and nothing happened. AROS's mouse driver reads Ida's `BUTTONS` register 100 times a
second: a button that goes down and up within one hundredth of a second is never seen. The test pressed and
released within a millisecond. A hand holds a click for about a tenth of a second, so on real hardware this can't
happen; but at the lab bench's few percent of real speed, your real click lasts only a few *machine* milliseconds,
and can. So the lab bench now holds every button change on Ida's pins for at least 20 ms of machine time (two of
AROS's looks): it's the lab bench that compresses your hand, so it's the lab bench that makes up for it.

The second run found something nicer. The test worked out "the window" as everything that changed on the screen,
which included the screen's own title bar (its memory figure had gone from 8M to 7.99M); it grabbed that title bar,
and the **whole screen slid down** 60 lines, the Amiga's screen dragging, on Iris. The third run grabbed the window's.

## The numbers

- The card: 512 MB, 205 MB used, 6,125 files. The theme and `AUX` left out.
- The desktop holds still **17.7 s** after reset (machine time; about 6 minutes at the lab bench's speed). Most of
  it is the SD card: `sdspi.device` waits for the SPI bus by spinning, 24 s of CPU time by the end of a boot. An
  interrupt would give that time back (later).
- Free memory at the desktop: 103 MB of fast RAM, 8 MB of "chip" (the Day 3 stand-in: graphics.library's MEMF_CHIP
  pool, which Iris can't see; Iris's real chip RAM is 512 KB of block RAM, and the 960 x 540 screen fills it).
- `make test-workbench`: PASS, 25.5 s of machine time, about 8 minutes.

## Try it

```sh
make run-workbench        # wait for the desktop (black for the first ~18 machine seconds: a silent boot)
make test-workbench       # the desktop, the drawer, the drag (pictures in build/aros/workbench-*.ppm)

# The hunt's tools:
AROS_PART=6 AROS_FRAMES=1800 AROS_SNAP=300 ./build/test/aros/test           # just run, a picture every 5 s
AROS_PART=6 AROS_FRAMES=1500 AROS_FLASH=build/aros/flash-shell.bin \
  AROS_SEND="set echo on|execute S:Startup-Sequence" ./build/test/aros/test   # the script, line by line
M2K_TRACE_WRITES=EF040000-EF04003F make run-workbench                         # every write to Iris's registers
```

## What's next

The Workbench is limited by one thing: **chip RAM**. Iris's 512 KB holds exactly one 960 x 540 screen at 256 colours,
so no 16-bit Workbench, no theme. The real chip RAM was always the SDRAM module (32 MB), behind **Mira**, the memory
controller; the Mirage 64 already has an SDRAM controller and a model of the chip for the lab bench. That's Day 5:
Mira and the SDRAM on the lab bench, and then the Workbench in thousands, and millions, of colours.
