# Lesson 9b — Mira: 32 MB of chip RAM, and the Workbench in true colour

*Day 5 of the Mirage 2000 (Monday 2026-12-14), early morning. The 512 KB of block RAM that stood in for chip RAM
goes: Mira, the memory controller, gets 32 MB on the SDRAM module, and the lab bench learns how that memory waits.
Then Iris learns to fetch earlier and to show 32-bit pixels, and AROS's Workbench comes up in 16.7 million colours,
with its theme.*

![The Workbench in true colour: AROS's theme, the backdrop's gradients, 29.99M of chip RAM free](img/phase-09b-truecolour.png)

## 1. Why chip RAM had to grow

Chip RAM is the Amiga's name for the memory the custom chips can see: screens, sounds, sprites. The Mirage 2000's
chip RAM was decided on Day 2: the SDRAM module (Sipeed's Tang SDRAM, two Winbond W9825G6KH chips), 32 MB of it.
Until today a stand-in did the job: 512 KB of the FPGA's own block RAM, enough for exactly one 960 x 540 screen at
256 colours (518,400 bytes). Day 4's Workbench ran into that wall: no 16-bit screen (a megabyte), so no theme.

The SDRAM module has arrived; the board hasn't. But the memory controller can be built now.

## 2. Mira, version 1

Mira ("Memory Interface and Request Arbiter", `rtl/mira/mira.v`) owns the chip RAM. The chips and the CPU don't
touch it themselves: each is a **customer**, and Mira decides whose turn it is.

- **The CPU**, through the register bus (0xE800_0000 to 0xE9FF_FFFF): one access at a time, `ready` when done.
  Its writes are **posted**: it goes on as soon as Mira has handed the write on (the memory keeps the order, so a
  later read sees it).
- **Iris**, through a read stream: it asks for words, the answers come back in order, whenever they come.

Whose turn: **Iris first**, because a picture can't wait: a line not fetched in time shows old pixels. But a busy
screen can ask for words most of a line, so when the CPU is waiting it gets **every fifth turn**. Each read in
flight carries a one-bit tag ("whose?") in a small queue, so its answer goes back to whoever asked.

Mira has one way out: the **chip RAM plug** at the edge of `system_top`:

| Signal | |
|---|---|
| `cr_req`, `cr_we`, `cr_addr` (23 bits: a word address, 32 MB), `cr_wdata`, `cr_wstrb` | Mira's request, held until taken |
| `cr_ready` | the memory takes a request at this clock edge |
| `cr_rvalid`, `cr_rdata` | a read's answer, any number of clocks later, in the order the reads were taken |

What's on the other side isn't Mira's business. That's the decision of the day: **where the lab bench meets the
SDRAM**. We chose the plug, the Mirage 64's way. On the board, the other side will be an SDRAM controller in the
board's wrapper, driving the module's pins: the Mirage 64's `sdram16.v`, proven on the same module. On the lab
bench it's a model.

## 3. The SDRAM on the lab bench

`sim/common/sdram.cpp` answers the plug with the module's **timing**, so the chips meet the same waits they will
meet on the board:

- an SDRAM is organised in **banks of rows**: to read a word, its row must be open. Rows stay open after an access,
  and the next word in the same row is quick. A word in another row costs closing the old one (tRP, 15 ns) and
  opening the new (tRCD, 15 ns);
- the module is 16 bits wide, so a 32-bit word is **two transfers**: two of its clocks (at 133 MHz, Sipeed's figure
  on this carrier, 15 ns a word: about 266 MB/s at best);
- a read's answer comes CAS latency (2 clocks) plus the transfers plus the controller's own clocks later;
- every 7.8 microseconds all rows close for a **refresh** (an SDRAM forgets what it holds unless rewritten).

`M2K_SDRAM_MHZ` tries other speeds: the board decides the real one.

## 4. Iris waits, counts, and fetches earlier

Iris was built on Day 2 to be "latency-tolerant": it asks for words and takes the answers whenever they come. Three
things were new:

1. **It waits when told** (`m_ready`): Mira may not take a request at once (a refresh, a row change, the CPU's turn).
2. **It counts underruns**: a new register, `UNDERRUNS` (+0x2C), counts lines that began to show before all their
   words had come. Bandwidth trouble now shows up in the hardware, not just in a test.
3. **It fetches as soon as a buffer is free.** Iris has two line buffers: one being shown, one being filled. Until
   today a source line was fetched during the one line before it showed: 2,200 clocks at any scale. But a 960 x 540
   screen is shown x2: each source line shows on two output lines, and the *other* buffer is free from the moment
   the current source line begins. Now the next fetch starts right then, so a x2 screen has two line times per
   fetch, x3 three. The screen's first line is fetched two lines ahead (the lines above the screen use neither
   buffer).

The third change was needed for **32-bit pixels** (`DEPTH` 5: a word a pixel, 0x00RRGGBB, the colour itself, no
palette): a 960-pixel line at 32 bits is 960 words, about 2,140 clocks from one SDRAM module. In one line time it
didn't fit; in two it does.

It also had a bug, found by the test: after the screen's registers change in the middle of a picture (the test
changes them for every screen), the old screen's line counting can run on past the bottom, and the early first
fetch never happened: the whole next picture came from the wrong place. The fix keeps the old rule as a fallback:
if the lines above weren't clear, the first line is fetched one line ahead, as it always was.

## 5. What the tests measured

`make test-iris` checks every screen pixel by pixel through the SDRAM's waits, now with `UNDERRUNS` = 0 for each.
New checks for bandwidth:

| Screen | Needs | Result |
|---|---|---|
| 960 x 540 x2 at 16 bits, the CPU reading chip RAM nonstop | 62 MB/s | no underruns; the CPU's slowest read 61 clocks |
| 960 x 540 x2 at 32 bits, the CPU reading nonstop | 124 MB/s | no underruns |
| 640 x 360 x3 at 32 bits | 55 MB/s | no underruns |
| 1920 x 1080 x1 at 16 bits | 249 MB/s | 1,079 of 1,080 lines late, even alone |

The last line is the Day 2 estimate, measured: full HD at 16 bits is too much for one module (a second module, or
the DDR3, would be needed). Iris counts it, which is the point.

## 6. AROS: real chip RAM, and the Workbench in colour

Our AROS port now describes chip RAM as what it is: `MEMF_CHIP`, 32 MB at 0xE800_0000 (priority -10, so ordinary
allocations use fast RAM first). The Day 3 stand-in (8 MB of fast RAM labelled MEMF_CHIP) is gone, and Iris's
driver takes its screens from the same pool instead of a private one. Wanderer's title bar says it: "30.99M
graphics mem".

![The first 16-bit Workbench: gradients again, and the theme still off](img/phase-09b-16bit.png)

At 16 bits the backdrop's gradients came back (Day 4's was squeezed into 20 colours), and the boot was faster (no
picture remapped to a palette). Then the theme went back on the card: on a 16-bit screen AROS's "Ice" theme works,
Day 4's problem gone by itself. Then the driver offered 32-bit pixels (AROS's `BGR032`: bytes B, G, R, 0), and with
the Workbench at true colour the test's picture has 6,139 different colours where the 16-bit one had 1,473. The
user chose true colour as the default; 16-bit stays selectable.

## The numbers

- Chip RAM: 32 MB (was 512 KB). The Workbench's screen at 32 bits: about 2 MB of it.
- The SDRAM model: 133 MHz, 15 ns a word, rows, refresh every 7.8 us.
- The desktop holds still 17.9 s after reset (machine time) in true colour with the theme; 15.2 s at 16 bits without.
- `make test`, `make test-aros`, `make test-workbench`: all PASS.

## Try it

```sh
make run-workbench                    # the Workbench in true colour (wait for it: a silent boot)
make test-iris                        # every screen through the SDRAM's waits, and the bandwidth table above
M2K_SDRAM_MHZ=74.25 ./build/test/iris/test   # the same with the SDRAM at half our clock
```

That last one is a question for board day. If the board runs the SDRAM at 74.25 MHz (half our 148.5 MHz, the
simplest way to clock it), the true-colour desktop still works on its own, but with the CPU reading chip RAM
nonstop every line is late. The true-colour Workbench needs the SDRAM at about 100 MHz or more, which is what board
day has to show (Sipeed runs this module at up to 133 MHz on the Tang Console).

## What's next

Mira's other half is for board day: the SDRAM controller that drives the module's pins, from the Mirage 64's
`sdram16.v`, behind the same plug. And the plan from Day 3: a real look at whether the lab bench has taken us as far
as it should, or whether it's time to wait for the board.
