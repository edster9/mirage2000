# Lesson 3 — Iris, the display chip (version 1), and Kickstart's screen

*Phase 3 of the Mirage 2000 (2026-12-11, Day 2 part 2). The first of the named chips: **Iris** ("Image Raster and
Integer Scaler"), Denise's successor. It shows a picture from chip RAM, and Kickstart gets a screen.*

> **Addresses moved on Day 3.** This lesson quotes the addresses we guessed at the time (chips at `0xA00x_0000`,
> chip RAM at `0x9000_0000`). Gowin's AE350 manual showed the A25 only passes `0x8000_0000`-`0x8FFF_FFFF` (the
> boot ROM) and `0xE800_0000`-`0xEFFF_FFFF` to our logic, so every chip moved: the system controller to
> `0xEF00_0000`, the UART `0xEF01_0000`, the flash `0xEF02_0000`, the SD card `0xEF03_0000`, Iris `0xEF04_0000`,
> chip RAM `0xE800_0000` (each chip's own register offsets unchanged). [docs/ae350-notes.md](../ae350-notes.md)

![Kickstart 0.2's console at 1920 x 1080: 960 x 540 in 16 colors, doubled; Workbench 1.x blue, an orange cursor](img/phase-03-console.png)

## 1. What Phase 3 is

Until now the picture came from `test_pattern.v`, logic that computes a colour from the beam's position. A real
display chip shows **memory**: the CPU writes pixels, and the chip reads them out in step with the beam, 60 times a
second. Three new pieces:

```text
 CPU ──AHB──▶ our bus ─┬─▶ chip RAM (0x9000_0000, 512 KB) ◀── read stream ──┐
                       └─▶ Iris's registers (0xA004_0000)                    │
                                                                             │
 video_timing (the beam) ──▶ test_pattern ──▶ Iris ── line buffers ◀────────┘
                                               │
                                               ▼  three clocks after the beam
                                        the video pins (HDMI)
```

## 2. Chip RAM, for now

On the Amiga, **chip RAM** is the memory the custom chips can see: screens, sounds and sprites live there. Our
memory decision gave that job to the SDRAM module(s), but the SDRAM controller is a phase of its own (with Mira, the
system controller). Until then, `rtl/mem/chip_ram.v` stands in with **512 KB of the FPGA's block RAM**, as much chip
RAM as an Amiga 500 had. It costs about three quarters of the FPGA's 340 block RAMs, which is fine for now: the
SDRAM gives them back later.

It has two ports, because two customers use it at once:

- **Port A**, the register bus: the CPU reads and writes, with byte strobes (four separate byte memories, so a
  byte write is one write).
- **Port B**, a **read stream** for the chips: "ask for a word; the answer comes later, in order". Here "later" is
  one clock. With SDRAM it will be more, and Iris won't care: it never assumes when the answer arrives. That was
  the rule in the memory decision, and this is where it starts to pay.

## 3. Iris's registers

| Register | |
|---|---|
| `+0x00` CONTROL | bit 0 ENABLE; bits 6:4 DEPTH: 1, 2, 4, 8 bits a pixel (palette) or 16 (RGB 5:6:5) |
| `+0x04` BASE | the screen's first byte, as an offset into chip RAM |
| `+0x08` STRIDE | bytes from one line to the next (may be more than a line needs: a window into a wider picture) |
| `+0x0C` SIZE | width and height, in source pixels |
| `+0x10` POS | where on the 1920 x 1080 picture the top-left pixel goes |
| `+0x14` SCALE | across and down, **separately**, x1 to x8 |
| `+0x18` BORDER | the colour around the screen |
| `+0x1C` BEAM, `+0x20` FRAME, `+0x24` STATUS | where the beam is, frames since reset, VBLANK (write 1 to clear) |
| `+0x400` PALETTE | 256 colours, 24-bit |

Every register reads back, the rule from Day 1. After reset Iris is **off** (the test patterns show through it) and
set to the main game mode, 640 x 360 x3, so switching it on shows a full screen.

**Pixel order:** left to right is rising addresses, and inside a byte the leftmost pixel is in the **high** bits,
like the Amiga, VGA and BMP files. A 16-bit pixel is a little-endian halfword, as the RISC-V CPU writes it.

## 4. How Iris draws a line

A 1080p line lasts 2200 clocks, and a 1920-pixel line at 16 bits is 960 words of memory. Fetching each pixel the
moment the beam needs it would leave no slack for slower memory. So Iris has **two line buffers** (1024 words each)
and works one line ahead:

```text
line n-1 is showing from buffer A  ──▶ meanwhile line n's source line is fetched into buffer B
line n   is showing from buffer B  ──▶ meanwhile line n+1's ... into buffer A
```

At the last clock of each line (x = 2199) Iris decides what the line after next needs. If it needs a **new** source
line, a fetch starts: one request a clock, the answers written into the free buffer as they arrive. At scale x3, a
source line is shown on three output lines and fetched **once**. The address of each source line is BASE + STRIDE
added once per new line, so no multiplier is needed.

Across the line, two small counters do the scaling: `hsub` counts output pixels up to SCALE, then `sx` (the source
pixel) moves on. Integer scaling is just counting, with no division anywhere.

The pixel itself takes **three stages**:

1. read the word holding the pixel from the line buffer (the bit position is `sx << DEPTH`);
2. take the pixel out of the word (1/2/4/8 bits from the right place, or a 16-bit half), and look it up in the
   palette, or widen RGB 5:6:5 to 8:8:8 (repeating the top bits: 31 becomes 255, not 248);
3. choose what leaves the chip: the test pattern (Iris off), the border (outside the screen) or the pixel.

Three stages after the beam means the syncs must be delayed three clocks too (`system_top.v`): the rule from Lesson
0, now with a longer pipeline.

## 5. Kickstart's screen

There's no text mode, as on the Amiga: every letter is pixels in a bitmap, drawn by the CPU (`sw/kickstart/screen.c`).
The console screen is **960 x 540 at 4 bits a pixel (16 colours), shown x2**: 259,200 bytes of chip RAM. With the
Mirage 64's 8 x 16 font (code page 437, from u_vga16, MIT-style licence) that gives **120 columns x 33 rows**: a
title bar on row 0 and the console below it. The colours are Workbench 1.x's: white on blue, with an orange cursor.

A neat fit: one row of a glyph is 8 pixels x 4 bits = **32 bits, exactly one word** of chip RAM, so a character is 16
word writes. Scrolling copies 31 rows up, about 60,000 words read and written by the CPU over the bus. That's slow,
and it's the job the blitter will take over.

Everything Kickstart prints goes to both places: `con_putc` (in `sw/lib/console.c`) sends to the serial port and,
once Kickstart sets the `con_echo` hook, to the screen. The boot ROM never sets the hook, so it doesn't need Iris.

## 6. Bugs the tests found

- **A screen that never ended.** `make test-iris` changes the registers in the middle of a frame, from a 1080-line
  screen to a 50-line one while line 600 is showing. Iris stopped when the source line *equalled* height - 1 (49);
  at 600 that never happens, so the screen ran on forever. Now every such test is "at or past" (`<`, `>=`), so a
  register change mid-frame costs at most one odd frame. That matters: the copper will change registers mid-frame
  all the time.
- **One pixel late.** With Iris off, the test pattern came out one clock late: `make test-video` counted 8,640 wrong
  pixels, one at each bar edge on every line. The test pattern already arrives a clock behind the beam, and Iris
  gave it three more stages instead of two. The Iris test hadn't noticed because it only sampled the middles of the
  bars; now it checks every pixel of a line, edges included.
- **The cursor ate letters.** Every line on the screen lost its first letter. A line ends with `\r\n`, and `\r`
  moved the cursor to column 0 of the same line, where drawing the cursor erased the letter. A cursor must show
  what's underneath it, so the console now keeps a text copy of the screen (120 x 33 characters).
- **The boot test compared too much.** It checked the whole Kickstart image in memory byte for byte, but Kickstart's
  variables live in the image and change as it runs. It now compares only the code and constants: the linker marks
  where the variables start (`__kick_data`).

## 7. The tests

- **`make test-iris`** (new). The test is the CPU: `--no-cpu` keeps the A25 model off the AHB pins, and the test
  makes the transfers itself. It checks every register and the palette, the beam, the frame counter and VBLANK.
  Then it shows **six screens** with random chip RAM and palettes, checking **every pixel** of the 1920 x 1080
  picture against a reference written from Iris's description:

  | Screen | Checks |
  |---|---|
  | 8 bits, 640 x 360 x3 | the main game mode |
  | 4 bits, 960 x 540 x2 | the desktop's size (and the console's) |
  | 16 bits, 320 x 180 x6 | RGB 5:6:5 |
  | 1 bit, 1920 x 1080 x1 | native, 1-pixel detail |
  | 2 bits, 101 x 50 at (333, 222), x5 across and x3 down, stride 32 | position, uneven scale, odd width, border |
  | 16 bits, 7 x 5 at (1910, 1075) x2 | running off the right and bottom edges |

  Last, switched off: the test pattern again, every pixel of a line.
- **`make test-serial`** now reads the **monitor** too. It draws the expected text in C++ with the same font and
  compares pixels: the title bar, "Hello from the Mirage 2000!" on row 2, the machine check, and "Hi!", backspace,
  "?" becoming "> Hi?" on the screen.
- **`make test-video`** runs with no CPU, so nothing switches Iris on and it checks the test patterns through Iris.

## 8. The numbers

- Kickstart 0.2: **6,812 bytes** (4 KB of it the font). The boot ROM: 4,247 bytes.
- Iris: two line buffers (64 Kbit), a palette, three counters and a three-stage pipeline.
- `make bench`: **8.8 MHz** simulated, 3.6 pictures a second (Iris and 512 KB of chip RAM are simulated now too).
- `make test`: **all six suites PASS** (isa 99/99, bus, video, iris, serial, boot).

## Try it

```sh
make run          # Kickstart's blue screen; type in the serial terminal and watch it appear on the monitor
make test-iris    # Iris: registers and six screens, every pixel
make screenshots  # build/shots/console.png and the eight test patterns
```

## What's next

Iris has one screen. Next come the **copper** (the register list in step with the beam), **sprites** (a mouse
pointer) and **several screens stacked** (the Amiga's screens, dragged down to reveal the one behind). Before those:
Mira and the **SDRAM**, so chip RAM grows from 512 KB to 64 MB and the block RAM is freed. And the **boot screen**: the
boot ROM can now show a picture of its own.
