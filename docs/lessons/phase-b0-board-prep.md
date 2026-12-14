# Lesson B0 — Board prep: a bitstream before the board

*Day 5 of the Mirage 2000 (Monday 2026-12-14), late morning. The Tang Console hasn't arrived, so the board came to
us as far as it could: its pins, its clocks, the CPU block's wiring, written and built with Gowin's own tools. The
first bitstream used 6% of the chip and ran our logic at 86 MHz of the 148.5 it needs; ten bitstreams later it
met timing. Along the way the tools and the manuals found things the lab bench never could.*

## 1. What "board prep" is

The lab bench simulates `rtl/system_top.v`, the computer, and stands in for everything around it: the CPU (a C++
model of the A25), the memories, the monitor, the SD card. On the board, other things stand around it, and they
live in `boards/tang_console/`:

- **The CPU block**: Gowin's RiscV_AE350_SOC, the hard Andes A25 with its timer, interrupt controller and DDR3
  controller. It's configured by a list of defines (`riscv_ae350_config.v`): which ports exist. Gowin's own files
  for it (some encrypted) come from the Gowin install at build time and never go into this public repository.
- **The clocks**: five PLLs, described in small `.mod` files that Gowin's generator turns into Verilog at build time.
- **The chip RAM**: `sdram32.v`, Mira's plug to the SDRAM module (from the Mirage 64's `sdram16.v`).
- **The picture**: `dvi_out.v`, TMDS encoders into the chip's hard serializers at 1.485 Gbit/s per pair.
- **The input**: `usb_input.v`, the two USB-A ports (nand2mario's USB host) turned into Ida's key and mouse events.
- **The pins**: `tang_console.cst`, from SNESTang's and LiteX's published files for this board.

`make board` builds it all headless (Gowin EDA on Windows, driven from WSL, as the Mirage 64 builds its board).
The first question was the licence: the free Education edition covers the GW5AST-138 and its CPU block.

## 2. What the manuals and the tools found

A build answers questions a simulation can't ask. In order of discovery:

1. **The boot ROM has its own bus.** The AE350 passes our logic two separate AHB buses: the extended slave port for
   0xE800_0000 up (our chips) and an "extended instruction memory" port for 0x8000_0000 (where the CPU starts). The
   lab bench had carried both on one; now `system_top` has both, as the real chip.
2. **148.5 MHz can't come from 50 MHz in one PLL**: its multiplier stops at 128. Video hardware's usual answer: two
   PLLs in a row through 27 MHz (x 55 / 10 = 148.5; / 2 = 742.5 for the serializers).
3. **The AHB and APB buses must be one clock** (Gowin's hardware manual, MUG1031, 4.1): "The core clock, DDR clock,
   and AHB/APB clock are asynchronous with each other. AHB clock and APB clock are synchronous with a 1:1 ratio."
   So our 148.5 MHz clock runs both, and the 800 MHz core is unrelated: allowed.
4. **The chip's dual-port block RAMs can't read while writing.** Iris's palette port read the old value on the
   clock it wrote a new one; on the lab bench fine, on this silicon not supported. Now a clock writes or reads.
5. **The microSD's card-detect pin is in a 3.3 V bank** (one source said 1.5 V; the tools refused the mix).
6. **A bus fight in the new SDRAM controller**, found by its new test (`make test-sdram32`: the controller against a
   model of the chip that checks the datasheet's rules): a write's second half was driven onto the data lines
   during a READ, while the chip was answering. On the board, corrupted reads.
7. **The CPU model held its write data for one clock only.** AHB says a master holds HWDATA for the whole data
   phase, wait states included, and the real A25 does. Our old bridge happened to read it on that one clock; the
   timing work moved the read a clock later, and the model's bug showed. Fixed in the model.

## 3. Timing: why a design can be right and too slow

Every flip-flop in our chips changes at the same moment, the clock's edge; between two edges a signal has to
leave one flip-flop, pass through logic (lookup tables, LUTs) and wires, and arrive at the next flip-flop before
the next edge, with a little to spare (setup time). At 148.5 MHz there are **6.73 ns** between edges. Gowin's tools
compute, for every path, how long it takes; a path that takes longer is a **timing failure**: on the board it
would deliver the wrong value, sometimes.

The lab bench never asks: a simulation computes each clock's logic, however deep, in zero time. So the Verilog of
Days 1 to 5, correct in every test, had never been asked to be fast. The first build:

| Clock | Needed | Reached |
|---|---|---|
| ours (the chips, the CPU's buses) | 148.5 MHz | **85.8 MHz** (2,275 paths too slow) |
| the SDRAM controller | 133.3 MHz | **83.2 MHz** |
| the CPU block, the DDR3, USB | | met |

## 4. Closing timing: pipelining, one clock at a time

The cure is old and simple: **don't do it all in one clock**. When a decision is needed at a known moment and its
inputs are ready earlier, work it out earlier into a flip-flop; when a result can wait a clock, let it. Each
change was checked by the lab bench's tests (all of them, every round), then by a rebuild. The ones that mattered:

- **The register bus decodes a clock early.** Which chip a request is for depends only on the address, which the
  bridge sets a clock before the request: the answer waits in flip-flops.
- **Iris plans each line's end a clock or two early.** The beam's line number holds still for 2,200 clocks: the
  next lines' numbers, "is the next one the screen's first?", the next fetch's address are all flip-flops by the
  time the line ends. The same for the columns where the screen and the cursor start, and for the next request's
  address (ready, with the one after it).
- **Wide memories written a clock late.** Ida's key queue and the queues between clocks wrote their memory in the
  same clock they decided to: now the decision, the place and the data wait in flip-flops, and "empty" counts an
  entry only when it's there.
- **Answers through flip-flops.** A register read now passes a flip-flop in Iris and another on the way to the
  bridge: a transfer takes 7 clocks instead of 5 (47 ns). The CPU waits for its chips anyway.
- **The SDRAM controller's answers kept ready.** Instead of comparing four timers and a 13-bit row through "which
  bank?" multiplexers, it keeps per-bank flags ("tRCD has passed", "the open row is the head's"), made from the
  timers' next values so they're exact. And it runs at **100 MHz**: enough for the true-colour Workbench (`make
  test-iris` with `M2K_SDRAM_MHZ=100`), gentler on the 40-pin header, a parameter for board day to raise.
- **The CPU block is far away.** It sits in a corner of the die: 3.8 ns of wire from our logic, more than half a
  clock. So whatever feeds it leaves a flip-flop directly (the interrupt lines). And its EXTS_HSEL, the "this
  transfer is for you" line, turned out to depend on our HREADY inside the block: a loop of 6.3 ns of wire alone.
  The board's bridge decodes the address itself instead (the extended port carries only 0xE800_0000 up).

| Bitstream | What changed | Our chips | SDRAM controller | Paths too slow |
|---|---|---|---|---|
| 1 | (the first bitstream) | 85.8 MHz | 83.2 (of 133) | 2,481 |
| 2 | the decoder early, Iris's line plan, the SDRAM queue's "ready" | 103.1 | 95.7 | 1,606 |
| 3 | the TMDS encoder in two stages, Iris's line numbers, the SDRAM controller's head register | 113.7 | 104.7 | 1,730 |
| 4 | the SDRAM controller at 100 MHz (its target from here), Mira's "full", the DDR3's clocks declared | 102.6 | 103.6 | 943 |
| 5 | the bridge's take state, the queues' full/empty in flip-flops, the USB walker in two clocks | 113.4 | 104.7 | 901 |
| 6 | the interrupt lines, Iris's column starts, Mira's turn, Ida's queue, the queues' late writes | 106.6 | 83.2 | 354 |
| 7 | the bridge's own select, the SDRAM controller's flags, Iris's fetch address and read-back | 137.1 | 109.2 | 73 |
| 8 | Mira's "full" beside its turn logic, Iris's next request address ready | 144.9 | 102.7 | 29 |
| 9 | Iris's line end, the USB compares, the late "full", Gowin's register replication | 143.8 | 100.4 | 37 |
| 10 | the bus answer, Iris's write selects, its first-line plan, Mira's queue for Iris | 147.3 | 107.4 | 10 |
| **11** | **Iris's answer and underrun count in flip-flops, its read selects early** | **148.7** | **100.9** | **0** |

(Fifteen runs of the tools in all: the first four stopped at errors: the Verilog dialect, Gowin's files for the
CPU block, the palette RAM, the card-detect pin. Placement shifts
with every change, so a clock's figure can jump back; the paths too slow tell the story better.) The margin is thin: 10 picoseconds on the worst path. Every chip added from
now on keeps this discipline: a flip-flop between any decision and anything wide or far.

## The numbers

- The whole Mirage 2000 so far: **6% of the chip's logic** (about 7,600 of 138,240 LUTs), 7% of its registers, 13%
  of its block RAM, the CPU block. Room for the copper, the blitter, Aria and Morgana's GPU cores.
- Timing met at **148.7 MHz** (ours) and **100.9 MHz** (the SDRAM controller); the CPU block, its DDR3 at 400 MHz
  and the USB hosts too.
- Gowin's figure for the A25: 1.72 DMIPS/MHz, about 1,380 DMIPS at 800 MHz.
- A build: about four minutes.

## Try it

```sh
make board            # the bitstream (needs Gowin EDA on Windows): build/board/mirage2000.fs and the reports
make test-sdram32     # the board's SDRAM controller against a model of the chip
make test             # everything else, still passing
```

## What's next

The board. `boards/tang_console/README.md` keeps the checklist for the day it arrives: the chip's version (B or
C), every pin, HDMI at 1.485 Gbit/s per pair, the SDRAM's real speed over the header, the AE350's boot from our
ROM port and its timer's rate, the DDR3. The project pauses here until it does.
