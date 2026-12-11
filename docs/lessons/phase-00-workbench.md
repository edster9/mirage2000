# Lesson 0 — The workbench, and a 720p picture (then 1080p)

*Phase 0 of the Mirage 2000 (2026-12-11, Day 2). The Mirage 64's lab bench moves into the new project, and the new
machine's first hardware draws test patterns at 1280 x 720, 60 times a second, through the pins.*

> **Later the same day (Phase 0b) the machine moved to 1920 x 1080.** Sections 1 to 8 describe the 720p first
> version as it was built; [section 9](#9-phase-0b-from-720p-to-1080p-native-resolution) explains why it changed and
> what changed.

![The lab bench: the monitor showing the geometry pattern, the board panel beside it](img/phase-00-lab-bench.png)

## 1. What Phase 0 is

The Mirage 64's Phase 0 and 1 were "an empty window", then "color bars". The Mirage 2000 starts with a working lab
bench, so both happen at once: a machine that is nothing but a video output, and the bench to watch it on.

```text
┌──────────── rtl/: the hardware (synthesizable Verilog) ────────────┐
│  system_top.v ── video_timing.v (the beam counter)                 │
│               └─ test_pattern.v (what color is pixel x, y?)        │
│               heartbeat LED, 3 switches                            │
└────── pins: clk, reset, sw[2:0], led, vid_r/g/b[7:0], vid_hsync, ──┘
                vid_vsync, vid_de
┌──────────── sim/: the lab bench (C++, never synthesized) ──────────┐
│  Machine (machine.h): the Verilated hardware + what's on its pins  │
│  Monitor (monitor.h): watches the video pins like a real monitor   │
│  SimHost: the simulation on its own thread; panels in the window   │
└────────────────────────────────────────────────────────────────────┘
```

The one rule from the Mirage 64 still holds: **the lab bench talks to the computer only through its pins.**

## 2. 720p: the numbers behind the picture

The Mirage 64 sent 640 x 480 at 60 Hz, the VGA mode, from a 25.175 MHz pixel clock. The Mirage 2000 sends
**1280 x 720 at 60 Hz** ("720p"), the HD mode that every monitor and TV understands, defined in the CEA-861 standard as
video mode 4. One pixel per clock tick:

| | Visible | Front porch | Sync pulse | Back porch | Total |
|---|---|---|---|---|---|
| Across a line (pixels) | 1280 | 110 | 40 | 220 | **1650** |
| Down a frame (lines) | 720 | 5 | 5 | 20 | **750** |

1650 x 750 = 1,237,500 clock ticks a frame. At 60 frames a second that is **74,250,000 ticks a second: the 74.25 MHz
pixel clock**, three times the Mirage 64's. The numbers come out exact: 45,000 lines a second, 60.000 frames
(VGA's 640 x 480 runs at 59.94).

The **porches** and **sync pulses** are a legacy of CRT monitors, which needed time to swing the electron beam back.
Digital monitors still expect the exact numbers: they use them to recognize the mode. One detail differs from VGA:
the HD modes' sync pulses are **positive**: the sync wire is normally low and goes high for the pulse. VGA's are
negative. Our monitor model detects the polarity rather than assuming it, as real monitors do.

`rtl/video/video_timing.v` is the Mirage 64's beam counter with wider counters (x up to 1649 needs 11 bits) and new
numbers. Everything else in the video system reads its `x` and `y` and decides a color.

## 3. The pins: the picture before HDMI

`system_top` sends the picture the way it exists *before* any cable encoding: 8 bits each of red, green and blue
(16.7 million colors, as HDMI carries them; the Mirage 64 had 4 bits each), the two syncs, and **DE** ("data
enable": 1 for a visible pixel). On the board, an HDMI encoder (the Mirage 64's, at 720p speed) will turn these
into the HDMI signal. In the lab bench, the virtual monitor reads them directly. The computer itself never knows the
difference: that's the point of keeping the board-specific part outside `system_top`.

A small but real hardware detail: the test pattern decides a pixel's color **one clock after** it sees (x, y), because
its output is a register. So the syncs and DE pass through one register too, and all of them reach the pins on the
same clock. Every stage added to a video pipeline needs the same treatment, or the picture shifts against the syncs.

## 4. Test patterns for a real monitor

The three switches choose a pattern. Each one is there to check something on your LCD when the board arrives:

| SW | Pattern | What it checks |
|---|---|---|
| 0 | **Color bars** | the colors arrive; the picture is the right way round |
| 1 | **Ramps**: red, green, blue, gray in 256 steps of 4 pixels | all 8 bits of each color: smooth, no bands |
| 2 | **Geometry**: a 1-pixel white frame on the very edge, a cross, an 80-pixel grid, a circle | the frame: is any pixel cut off at an edge (and are there black bars)? The grid: **exactly 16 x 9 squares**. The circle: round only if the monitor keeps the shape |
| 3 | **Fine detail**: a 1-pixel checkerboard and 1-pixel lines | crisp only if the monitor shows each pixel as exactly one of its own (no rescaling); otherwise moiré |
| 4 | **Animated** | frames keep coming |
| 5-7 | **Solid red, green, blue** | dead or stuck pixels |

![Color bars](img/phase-00-pattern0.png) ![Ramps](img/phase-00-pattern1.png)

Two pieces of hardware thinking are worth a look in `test_pattern.v`:

- **Dividing without a divider.** The bars are 160 pixels wide, and dividing by 160 is expensive in hardware. Seven
  comparisons (x >= 160, x >= 320, ...) added together give the bar number instead. The ramps need (x - 128) / 4, and
  dividing by 4 is free: it is just taking the wires from bit 2 up.
- **A multiple of 80.** 80 = 16 x 5, so x is a multiple of 80 when its low 4 bits are 0 and x / 16 (the wires from bit
  4 up) is a multiple of 5. The circle uses two multipliers (dx² + dy²), the job the FPGA's DSP blocks are made for.

## 5. A bug the test found: when to count frames

The animated pattern uses a frame counter. It first counted at pixel (0, 0), the start of each frame. But the test
pattern decides pixel (0, 0)'s color on that same clock, so the first pixel of every frame belonged to the *previous*
frame's animation. One pixel in 921,600, and the test caught it.

The fix is what real video chips do: change anything that shapes the picture **during the vertical blank**, when no
pixel is being drawn. `video_timing.v` now signals `vblank_start` (x = 0, y = 720) and the counter steps there. The
same moment will matter later for raster interrupts and the copper.

## 6. The lab bench, brought over

From the Mirage 64 (`sim/common`, `sim/native`), trimmed to what this machine has so far:

- **The monitor panel** (scale Fit / 1x / 2x, whole-number scales for crisp pixels; the mode on its display; when
  paused, the half-drawn frame with a crosshair at the beam) and the **Computer view** (just the screen).
- **The board panel**: the heartbeat LED, the switches (and a list of the patterns), the clock (run, reset, step a
  clock, a line or a frame), the simulation's speed.
- Docking, the dark style, interface size, and the layout remembered in `~/.config/mirage2000/layout.ini`.
- `SimHost`: the simulation on its own thread, exchanging controls, a snapshot and the picture with the window 60
  times a second.
- **The monitor model** (`monitor.cpp`): the Mirage 64's VGA monitor, now an HD monitor: its mode table knows 720p,
  1080p30 and 640 x 480, colors are 8 bits.

Left behind for now: the CPU panel, the debugger, the terminal, the logic analyzer, the schematic. They return with
the parts of the machine they show.

![The Computer view](img/phase-00-computer-view.png)

### Another bug, in a trick we copied

The Mirage 64's performance pass found a shortcut: skip Verilator's evaluation on the clock's falling edge (nothing
happens there) by resetting Verilator's memory of the clock's last value by hand. Copied over in a hurry, it reset
only one of the **two** copies Verilator keeps, and the clock stopped altogether: the first test run showed NO SIGNAL
and an LED that never blinked. With both copies reset, everything ran. The Mirage 64 had done it right; the lesson is
in `machine.h` now, as a comment.

## 7. The test: two descriptions of one picture

`make test-video` checks the hardware through its pins, as a monitor would see it:

- the monitor locks onto 1280 x 720 at 60.000 Hz (45.000 kHz lines), 1650 x 750 clocks, sync +/+;
- **every pixel of every pattern** (921,600 each) equals a reference worked out in C++ from the patterns'
  *descriptions* (`sim/test/video_test.cpp`), not from the Verilog. Two independent descriptions of the same picture
  agreeing is strong evidence both are right. The animated pattern must be exactly one frame of the animation, and
  the next picture exactly the next frame;
- the heartbeat LED changes every half second.

## 8. Speed

`make bench`: **30.4 MHz simulated, 41% of real time: 24.5 pictures a second** (the real machine: 60). The Mirage 64
simulated its 640 x 480 picture at about 20 MHz at the same stage. Speed isn't a goal this time ("even if it runs really
slow, it's okay"), and it will drop as chips arrive, but a lab bench that shows a live 720p picture is a good start.

## 9. Phase 0b: from 720p to 1080p (native resolution)

Later on Day 2 we looked at the monitor the Mirage 2000 will actually use: a 15.6" portable LCD, **1920 x 1080
native**. That changed the decision.

**An LCD has a fixed grid of pixels.** A CRT could draw any number of lines; an LCD panel has exactly 1920 x 1080
little cells, and that's its **native resolution**. When a signal arrives at any other size, the monitor's own
**scaler** stretches it to fit:

| Signal | Scale onto a 1080p panel | What happens to one source pixel |
|---|---|---|
| 1920 x 1080 | x1 | exactly one panel pixel: perfectly sharp |
| 1280 x 720 (our first choice) | **x1.5** | 1, then 2, then 1, then 2 panel pixels, blended: soft, uneven |
| 640 x 480 (the Mirage 64) | **x2.25** (and 4:3, so bars or stretching) | 2, 2, 2, 3 panel pixels, blended |

Big chunky pixels hide the unevenness (that's why the Mirage 64 still looks good); thin lines and small text show it.
Test pattern 3 (1-pixel detail) is exactly the check: on a scaled picture it turns into grey smears and moiré waves.

**The fix: send the panel its native resolution, and do all the scaling ourselves, by whole numbers.** At 1080p:

| Mode | Scale | |
|---|---|---|
| 1920 x 1080 | x1 | native |
| 960 x 540 | x2 | the desktop's default (16-bit) |
| **640 x 360** | **x3** | **the main game mode** (it was x2 at 720p: unchanged for games) |
| 480 x 270 | x4 | |
| 384 x 216 | x5 | |
| 320 x 180 | x6 | |

(426 x 240 and the 320 x 240 window from the 720p list are gone: 1080 isn't a multiple of 240.)

**1080p's numbers** (CEA-861 video mode 16):

| | Visible | Front porch | Sync pulse | Back porch | Total |
|---|---|---|---|---|---|
| Across a line (pixels) | 1920 | 88 | 44 | 148 | **2200** |
| Down a frame (lines) | 1080 | 4 | 5 | 36 | **1125** |

2200 x 1125 x 60 = **148,500,000: the 148.5 MHz pixel clock**, exactly twice 720p's. 67,500 lines a second,
60.000 frames.

**What it costs.** HDMI sends 10 bits per pixel per color wire, so each wire carries **1.485 Gbit/s**. That's above
the 1.25 Gbit/s figure that made us pick 720p in the morning. But Gowin lists HDMI 1080p60 for its own kit with a
chip of the same family, so we expect it to work and will find out on board day; the fallback is 720p. In memory, a
full 1080p desktop at 16-bit color is 249 MB/s just to show it, too much for one SDRAM module: so the desktop
starts at 960 x 540 (62 MB/s), doubled, and sharp.

**What changed in the code** (small, because everything was built from parameters and the pin boundary):

- `video_timing.v`: the new numbers; x needs 12 bits now (up to 2199), y 11 (up to 1124).
- `test_pattern.v`: bars 240 pixels wide, ramps across the middle 1024, a **120-pixel grid** (120 = 8 x 15: low 3
  bits zero and x / 8 a multiple of 15), still exactly 16 x 9 squares; the circle's radius 480.
- `system_top.v`, `sysctl.v`: `CLK_HZ` = 148,500,000. `uart.v` now works out its divisor from the clock:
  148,500,000 / 115,200 = **1289** (0.004% off: closer than before).
- The lab bench: the monitor model learned 1080p60 (and tells it apart from 1080p30, which has the *same* clocks
  per line and lines per frame, by measuring the frame rate); the CPU model now gets **5.39** cycles per clock.
- The tests: the video test's reference redrawn (2,073,600 pixels per pattern), the clock and divisor checks.

![The geometry pattern at 1920 x 1080: 16 x 9 squares of 120 pixels](img/phase-00b-geometry-1080p.png)

`make test`: all PASS. `make bench`: the same **17.4 million clocks a second**, but a frame has twice as many, so
**7 pictures a second**. Slower to watch, and it doesn't matter: the lab bench is for building.

**One more decision came with it:** the GPU. The board's fabric has room for a GPU of several cores in parallel, and
performance decides how far we go. No desk had an 8-core GPU in 2000, so if we build one, that's the what-if
*beyond* the what-if, and the blog will say so.

## Try it

```sh
git submodule update --init          # Dear ImGui (first time only)
make run                             # the lab bench: try the switches, pause, step a line
make test                            # make test-video: PASS
make bench                           # simulation speed
make screenshots                     # build/shots/pattern0..7.png
```

## What's next

Phase 1: **the CPU on a bus**. Our C++ model of the A25 RISC-V, driving the AHB pins the real one will drive, memory,
a serial port, and the first C program compiled with the new RISC-V GCC (installed in Phase 0:
`~/projects/electronics/riscv-gcc`, GCC 15.2) saying hello on the serial terminal.
