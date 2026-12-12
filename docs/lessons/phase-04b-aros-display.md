# Lesson 4b — AROS draws on Iris

*Day 3 of the Mirage 2000 (2026-12-12), mid-morning. AROS gets its first driver for one of our own chips: a display
driver for Iris. At the end, the Kickstart boots to AROS's shell in a window on the screen, with the mouse pointer
drawn by Iris's hardware cursor.*

![AROS on Iris: DOS's boot console, a window with AROS's banner and the shell's prompt, the red pointer top left](img/phase-04b-aros-on-iris.png)

## 1. What a display driver is, in AROS

On the Amiga, graphics.library drew straight into the custom chips' memory: it knew the chipset. AROS has to run on
any graphics hardware, so graphics.library talks to a **HIDD** (a "hardware-independent device driver"), an object
with a fixed set of methods. Our driver, `irisgfx.hidd`, is three small classes:

| Class | What it does |
|---|---|
| the **driver** | says what Iris can do: its modes and pixel formats |
| the **display** | shows a screen (`Show`), moves the mouse pointer, gives the mode a screen gets by default |
| the **bitmap** | a screen's pixels; AROS's ordinary chunky-bitmap class does all the drawing, we only say where the pixels live |

It's about 1,000 lines, in our AROS fork: `arch/riscv-mirage2000/hidd/iris/`. AROS's driver for the Vampire's SAGA
chip (a modern Amiga chunky-graphics chip) was the closest model.

## 2. The modes

Iris always sends 1920 x 1080 and scales the screen by whole numbers, so the modes are the sizes that fill the
picture exactly, each with 8-bit pixels (256 colours from the palette) or 16-bit ones (RGB 5:6:5, which AROS calls
`RGB16_LE`):

| Mode | Scale | 8-bit screen | 16-bit screen |
|---|---|---|---|
| 1920 x 1080 | x1 | 2 MB | 4 MB |
| **960 x 540** (the desktop) | x2 | **518,400 bytes** | 1 MB |
| 640 x 360 (the main game mode) | x3 | 230,400 bytes | 460,800 bytes |
| 480 x 270, 384 x 216, 320 x 180 | x4, x5, x6 | | |

## 3. Screens live in chip RAM, and nothing is copied

Many AROS drivers draw a screen in ordinary memory and copy what changed to a fixed frame buffer. Iris can show any
picture in chip RAM, so we do it the Amiga way: **a screen's bitmap is in chip RAM, where Iris reads it**. Showing a
screen means telling Iris where it starts (`BASE`), how wide its lines are (`STRIDE`), its size and its scale.
Dragging a screen down only changes where Iris puts it (`POS`). Nothing is copied, ever.

Chip RAM is 512 KB of block RAM today (524,288 bytes), and the desktop screen needs 518,400 of them: it fits with
5,888 bytes to spare. The driver keeps chip RAM for screens with its own list of free memory; the rest of AROS never
sees it. (The SDRAM, 32 MB, will replace the block RAM.)

## 4. Into the Kickstart

The Kickstart image now carries the display: graphics.library, layers, intuition, the console and input devices,
the keyboard and mouse classes, and our driver. Three images are built:

| Image | Command line | What it does with no disk |
|---|---|---|
| `core.elf` (the Kickstart) | none | DOS's boot console opens in a window on the screen |
| `core-shell.elf` | `econsole` | the shell on the serial port, as this morning |
| `core-tests.elf` | the self-tests | the kernel alone runs AROS's kernel self-tests |

Each image links in its own command line (a `--defsym` picks one of three strings in the kernel).

Linking it all into one image hit a name clash: `input.device` and the input HIDD class are both called `Input`, so
both define `Input_InitLib`, `Input_ROMTag` and more. Built as separate files (how most AROS machines load modules),
that doesn't matter. In one image it does. AROS's Amiga port links its ROM the same way, and it already had the
answer: before the link, every module's own symbols are made local (`objcopy --localize-symbols`). The only
exceptions are exec, the kernel and expansion, which the start-up code calls by name.

## 5. Four bugs on the way

Each one is worth remembering, because none of them crashed anything.

**1. The test that couldn't fail.** The first test ran, passed, and saved a screenshot: Iris's **test pattern**.
Until a driver switches Iris on, it shows its colour bars, and those met every condition the test had: more than one
colour, no more than 16, a still picture, every 2 x 2 block the same. *A test has to be able to tell "it worked"
from "nothing happened".* Now the first picture the monitor locks onto (the test pattern) is remembered, AROS's
screen has to be different, and the banner's text has to be there.

**2. A 1920 x 1080 screen.** The first screen asked for 2 MB of chip RAM. It asked for no size in particular, so
graphics.library asked the display for its **nominal** size. Our driver didn't answer, so the base class said
800 x 600, and the only mode at least that big is 1920 x 1080. The fix is one method, `NominalDimensions`:
960 x 540 at 8 bits, the desktop.

**3. The wrong object.** Then `Show` was given an object that wasn't our bitmap at all. AROS wraps every screen of
a driver that has no hardware cursor in a `CursorFB` object, which draws a software pointer into the screen. Iris
*has* a hardware cursor, so the fix was to say so (`SupportsHWCursor`) and drive it. AROS's pointer is a
"3 plus 1" sprite (three colours and transparent, the Amiga's own), exactly what Iris's cursor is. It's scaled like
the screen, so it's as big as the screen's pixels.

**4. A window without words.** Now the window appeared, with its frame, gadgets and cursor, but no text at all, not
even its title. A log in `Text()` showed the text arriving, and `BltTemplate()` was never called. In between,
`AllocRaster()` asks for a little **chip memory** (`MEMF_CHIP`) to build the line of characters in, and on our
machine there was none: it got NULL, and the text was silently dropped. On an Amiga, MEMF_CHIP is the memory the
custom chips can see. On machines without a chip bus, AROS marks some ordinary memory as MEMF_CHIP so these
requests succeed, and our port hadn't. Now the lowest 8 MB of fast RAM answer MEMF_CHIP requests, at a lower
priority so ordinary allocations use the rest first (AROS's 64-bit RISC-V port does the same with 16 MB).

That last one leaves a decision for later: **when the SDRAM arrives, should MEMF_CHIP be the real chip RAM**, as on
an Amiga? Then sprites, sound buffers and screens all come from the memory the chips can actually see.

## The numbers

- The Kickstart image: 921,268 bytes (it was 370,628 with DOS alone).
- AROS's prompt on the screen 0.68 s after reset (in the lab bench's machine time).
- `make test-aros`: 27 checks, all three images, PASS.

## Try it

```sh
make run-aros         # AROS on Iris, in the lab bench window
make run-aros-shell   # the shell on the serial terminal instead
make test-aros        # all three images (AROS_PART=3: just the screen; it saves build/aros/screen.ppm)
```

## What's next

The window waits for a keyboard that isn't there yet. **Input** (keyboard and mouse, through Ida's USB hosts) and
**storage** (the SD card as an AROS disk, with the commands, fonts and icons on it) are the last two pieces on the
way to the Workbench. Storage came first, the same day: [Lesson 5a, AROS's first disk](phase-05a-aros-disk.md).
