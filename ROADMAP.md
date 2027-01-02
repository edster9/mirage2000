# Mirage 2000 — Roadmap

*Mirage 2000*: the Mirage 64's big sibling. A 32-bit computer in the spirit of the Amiga, with our own custom
chips, built in Verilog on a Sipeed Tang Console (Tang Mega 138K SOM).

**This is a teaching project, like the Mirage 64.** Every phase is explained step by step and gets a lesson in
`docs/lessons/`. Big design choices are discussed together when we reach them and recorded here with their date.
The story is told day by day in [`blog/`](blog/README.md).

## Next (board day 2, 2026-12-30): **the Workbench runs on the board; now make it fast**

The user, on what comes first: "we should definitely work on software and our graphic chip improvements way before we
get into the blitter... This is going to be an iterative process of constantly fixing and improving." So: measure on
the board (`core-prof.kick`, `sw/tools/profile.py`, `sw/drawbench`), fix the biggest thing, try it, repeat.

**The user's list (2026-12-30, "not in any particular order"), in a proposed order** (to decide together):

| | What | First step, and what we know |
|---|---|---|
| 1 | **A faster SD card** ✔️, then two partitions | Done 2026-12-30: the card's native mode, four data wires at 37 MHz (`rtl/io/sdhost.v`, `make test-sdhost`; AROS's `sdspi.device` tries out the best moment to read the wires). On the board a 34 MB file reads at **7.3 MB/s** (SPI mode: at most 2.8). Next, with the user's OK (it erases the card): **two partitions**, a small FAT32 one (`KICK`, files to and from a PC), a large one with an Amiga file system; on the lab bench first |
| 2 | **A graphics benchmark** ✔️ | Done 2026-12-30: **MirageMark**, a Workbench program (`Tools/MirageMark`; our AROS fork, `workbench/tools/MirageMark`): 17 kinds of drawing, a second each, a score for each and a total, 100 = the board before the blitter. `sw/tools/miragemark.py` runs it on the board and keeps the results build by build in [bench/](bench/README.md); two runs differ by 1.4 % at most. What it says about the first board: the CPU fills 18 and copies 14 million pixels a second; the slowest by far are images cut out with a mask (icons) and filled triangles |
| 3 | **Whole windows while dragging**, not an outline ✔️ | AROS's `Opaque` commodity does it, but a copy of the window trailed behind: `layers.library` copied the window about ten times for every step. Now a window on top of the others is copied once, straight to its new place, and hidden parts of windows stay in one bitmap per window. One step of a 600 x 360 window on the board: **131 ms before, 14 ms now** (`benchmarks/graphics/movewindow`), and one copy takes 13. The user: "much better now... a lot of more small glitches to fix but overall at good spot". Left for the blitter: the copy itself, and **tearing** (a picture sent during the copy has the window's upper part at the new place, the lower part still at the old one: copy in step with the picture). Partly hidden windows and themes with round corners take the longer way |
| 4 | **Bella, the blitter** (phase 7) ✔️, version 1 | Done 2026-12-30: fills, copies, cut-outs through a mask, text and patterns in main memory (`rtl/bella/bella.v`, `make test-bella`); AROS's Iris driver uses her. MirageMark: **100 -> 282**. 2026-12-31: windows move without tearing (a copy waits until the beam can't catch it). Version 2: step 6 |
| 5 | **OpenGL in software, and measured** (added 2026-12-31) | Before Morgana is designed. AROS's Mesa 26.3 with `softpipe` (the CPU draws everything) builds for our machine but has never run on it. So: AROS's own OpenGL test programs, on the lab bench and then on the board; fix what's broken; then a **3D part in MirageMark, with a score of its own** (100 = the CPU alone; the 2D score stays comparable). It shows whether the way from a program down to the driver works, and gives Morgana a number to beat and a list of what costs the most. It will be slow: that's the point of a baseline. **Measured 2026-12-31** ([bench/3d](bench/3d/README.md), `Tools/MirageMark3D`, 13 tests): plain triangles 0.35 million pixels a second, textured ones 0.20, a turning textured ring of 768 triangles 3.6 frames a second at 320 x 240; AROS's cube 10 frames a second. The lab bench says 29 for the cube, and the CPU copies memory at only 37 MB/s on the board, so **the CPU's way to the DDR3 is probably a large part of it**: measure that first in step 6. **Vulkan waits** (the user, 2026-12-31: "a different question we can visit much later down the line"; its software driver also needs LLVM, which we don't build) |
| 6 | **Faster 2D: Bella version 2, and Iris** (added 2026-12-31) | **First part done 2026-12-31: the CPU's road to memory.** The second-level cache fetches ahead (`l2cache.v`, `make test-l2`): reading a large block 87 -> 128 MB/s, copying 39 -> 76; MirageMark 272 -> 282, MirageMark3D 100 -> 121; 40,000 of Bella's random jobs on the board right. **Blending done 2027-01-01:** Bella mixes see-through pictures and smooth text with what's there, and turns other byte orders into the screen's (`make test-bella`, `sw/boardtests/mixcheck`): MirageMark 282 -> **342** (true-colour pictures 5.3x, see-through ones 6.4x; what the CPU does alone 3 to 5 % slower: the cache and the registers take a clock more to meet the timing). **The CPU and Bella side by side, done 2027-01-01:** the driver gives her a job and goes on; it waits only where the CPU could meet her pixels in its cache (`sw/boardtests/sidecheck`, tried with five sabotaged drivers): MirageMark 342 -> **356** (moving a window 1.4x, patterns 1.2x, copies from memory 1.1x; "copies on the screen" 100 -> 87 is the wait for the monitor's beam in another rhythm: with random pauses both drivers are equally fast). MirageMarkZune 97 -> 99: there the CPU works out layouts. **Lines and circles, done 2027-01-01, by the CPU after all:** AROS drew them with two method calls a pixel; the driver now writes them straight into memory (a slanted line's pixels lie far apart: nothing for Bella's 16 bytes at a time). A line of 200 pixels 43 -> 6 us; MirageMark 356 -> **366** (`sw/boardtests/linecheck`: 3,000 random ones in all drawing modes, 0 wrong). The user: worth it before the full-size desktop, and the first of many rounds. **Small jobs, done 2027-01-01:** MirageMark 366 -> **428** (small rectangles 3.5x, single pixels 1.7x), MirageMarkZune 99 -> **138**. Three findings: (1) a `fence` on the A25 doesn't only write the data cache back, it *empties* it (45 us to read 8 KB again), and the driver did one per job: now a line of our own, written back last and read again, tells that all has arrived (`sw/boardtests/barriercheck`); (2) the CPU's command "write back and forget" sometimes leaves a changed line in the cache (`sw/boardtests/stale`): now two steps; (3) AROS's Forbid() and Permit() saved 16 registers for one addition: now a few instructions. And Bella draws from 12 cache lines on (8 x 8 pixels; before: 320 pixels). (c) **Bella's road to memory, a fixed step before the full-size desktop** (the user, 2027-01-01: "we should definitely maximize the fastest throughput before we do the desktop expansion, or at least do the research to see what else is possible"): she moves about 830 MB/s both filling and copying, and the DDR3 has 3,200 on paper (`sw/boardtests/jobcost`, 2027-01-01: filling up to 940 MB/s with rows of 3,840 bytes, 600 with 128, 130 with 16; copying 450 MB/s read and 450 written). Find out where the rest goes, in the large (bursts, the controller) and in the small (what a row costs); a second Bella only makes sense if there's room. (d) Why sizing a drawer window is slow (below). Later, with the layers of step 9: Iris putting several pictures together on the way to the monitor, so that a window with a layer of its own moves without a copy (about 500 MB/s for a full 1920 x 1080 layer at 32 bits) |
| 7 | **The desktop at the monitor's full 1920 x 1080** | After 6 (c), the research into Bella's road to memory. Iris has the mode (x1). It's four times the pixels of today's 960 x 540: about 250 MB/s for Iris at 16 bits and 500 at 32, and four times the drawing for the CPU, so measure first, and best with the blitter. More than that (1920 x 1200) needs a monitor that has it and a faster pixel clock |
| 8 | **Aria, the sound chip** (phase 8) | sound over HDMI, voices by DMA, an AHI driver; a player for 4, 8 and 16 channel modules; then other sound programs. Needs nothing from the graphics: can move up whenever we like |
| 9 | **The copper, sprites, layers** (phase 6) and **the first game that takes over the machine** (phase 10) | |
| 10 | **Morgana, the multi-core GPU** (phase 11+) | OpenGL through a Gallium driver, measured against step 5's score; then 3D programs recompiled for it (RayStorm). Vulkan is a question for much later |

Alongside: m68kemu for 32-bit RISC-V; profiling again after each step.

**Switched on, and the Workbench comes** (asked for by the user 2027-01-01). Today the board forgets our design without power, and a
PC has to load it each time. With the design in the board's own flash (16 MB) it starts by itself: the FPGA reads it, our boot
ROM runs, Kickstart comes from the card, as now. To do: read out what's in the flash and keep it, check it a second time, find
out which part the board's first design and its firmware need; then write ours and compare. Loading a design for a try from the
PC stays possible, and leaves the flash alone. A Kickstart in the flash as well (from 8 MB on, the boot ROM looks there already) would
show a screen even without a card. Writing the flash only after asking the user.

**A benchmark for Zune, AROS's MUI** (added 2027-01-01, the user's idea: many Zune programs are to come, our own and ports like
RayStorm). AROS has about 40 small Zune tests and demos, none measures speed, so it becomes a third part of MirageMark with a
score of its own: a window with many gadgets opened, sized and closed, pages switched, a long list filled, sorted and scrolled,
text typed, a slider pulled, a drawer with many icons. Times the work of the whole chain (Zune, Intuition, the theme, graphics,
Bella), not only the drawing. The start of it exists: `sw/boardtests/sizewatch.c`, which found that a drawer window read every
icon from the card again at each step of sizing it.
**Built 2027-01-01** ([bench/zune](bench/zune/README.md), `Tools/MirageMarkZune`, 14 tests, 100 = that morning). Blending alone leaves it
at 97: Zune's time goes into the CPU's work, not into large areas. Its first find: rows added to a list one by one go 130
times slower than all at once, because the whole list and the scrollbar are drawn again for each row. A fix is written and has to
prove itself on a real start from the card.

**A web browser** (added 2027-01-01, the user's wish: "something more advanced ourselves to possibly handle today's
websites, although that might be a stretch... basic JavaScript and things like that, and maybe even WebGL one day"). For later;
each step is useful on its own:

1. **The network first.** AROS has the software side; our board needs a way out. The Tang Console has no Ethernet socket that
   we know of: to find out is whether its BL616 (a chip that can do Wi-Fi) can be used for it, or a USB adapter, or the serial
   cable to a PC at first.
2. **A small browser**: pages with text, pictures, links and forms, with a small existing engine (NetSurf is the candidate) in a
   Zune window. HTTPS is the hard part for an 800 MHz CPU: nearly every site needs it.
3. **Basic JavaScript**: a small engine without a compiler of its own (NetSurf brings Duktape, QuickJS is another).
4. **Today's websites**: AROS has Odyssey, a WebKit browser, on PCs. It wants several hundred MB of memory for one heavy page; the board
   has 1 GB of DDR3, of which we use 128 MB, so memory can grow. To find out: does WebKit build for a 32-bit RISC-V without
   its JavaScript compiler, and how slow is it? Big sites will stay a stretch for one 800 MHz core.
5. **WebGL**: only after Morgana, since it's OpenGL ES in a page. OpenGL in software is far too slow for it.

**A busy program must not slow the desktop** (added 2026-12-31, the user's wish; small enough to fit between two steps).
AROS's multitasking is pre-emptive, like the Amiga's: a higher priority always goes first, equal ones take turns of 4
ticks (40 ms here). An OpenGL program that draws without a pause has the desktop's own priority, and the desktop waits out
a whole turn again and again. Measured on the board with the cube running flat out: opening windows **11 a second at the
same priority, 39 with the cube one step lower**; moving a window 83 and 183 steps a second. (a) Heavy programs start one
step lower, and wait for the picture's next beginning where that makes sense; (b) try shorter turns, or a lift for the
program in front, and measure what that costs.

Noted while testing (2026-12-31): **sizing a drawer window is sluggish** when it has a picture and many icons (a shell
window sizes smoothly): its own controls follow the frame a quarter to half a second later. The window's frame isn't the
cause any more; MUI lays the whole window out again and Wanderer draws its background and every icon anew, for every
new size. To profile on the board; the same work gets bigger with the full-size desktop.

Housekeeping: the weekly AROS sync (due); AROS
without the CPU's atomic instructions (they freeze the A25 on uncached memory); the design in the board's flash, so that
it starts without a PC (only after a backup, and only when the user says so); a lesson about the board days.

**Board days 1 and 2 (Tuesday evening 2026-12-29, Wednesday 2026-12-30):** first the picture, the SDRAM, the DDR3, the
CPU's clock and the boot ROM; then AROS from the card, the Workbench, the A25's `fcsr` fault, a full-speed USB host of our
own (keyboard, mouse, wheel), a 256 KB cache in place of Gowin's DDR3 bridge, screens dragged by Iris, the SD card's
block collector, the desktop straight from main memory, AROS's FAT cache in pieces, click to front. And a way to work on the board
from the PC: a serial shell and screenshots (`sw/tools/boardshell.py`). Details:
[boards/tang_console/README.md](boards/tang_console/README.md), [docs/ae350-notes.md](docs/ae350-notes.md); the story:
chapters 7 and 8 of the blog.

**Day 5 (Monday 2026-12-14):** **Mira, the true-colour Workbench, and board prep.** AROS synced (upstream's own
Ruler.mcc fix taken). **Mira v1** (`rtl/mira/mira.v`): 32 MB of chip RAM behind a plug, the CPU and Iris as its
customers; on the lab bench a model of the SDRAM's timing answers the plug (`sim/common/sdram.cpp`). Iris waits for
Mira, reaches 32 MB, counts UNDERRUNS, fetches a line as soon as a buffer is free, and shows **32-bit pixels**. In AROS
MEMF_CHIP is the real chip RAM, and **the Workbench runs in true colour** (the theme back on). Then **board prep**:
`boards/tang_console/` (the AE350 configured by our own defines, its Gowin files from the install; five PLLs; the
SDRAM controller `sdram32.v` with `make test-sdram32`, which found a bus fight; DVI at 1080p; two USB ports to Ida),
built headless with Gowin EDA (`make board`): the Education licence covers the chip, the design is 6% of it. The
first bitstream ran our logic at 85.8 MHz; ten more bitstreams of pipelining later, **timing met at 148.7 MHz** (the
SDRAM controller at 100.9 of 100), every lab-bench suite passing throughout. Found on the way: the boot ROM's own
bus on the AE350, 148.5 MHz through 27 MHz, the AE350's AHB and APB on one clock, the GW5A's dual-port RAMs, the
card-detect pin's bank, the CPU block's HSEL loop, a CPU-model bug (HWDATA held one clock). **Lessons 9b and B0;
the project pauses for the hardware.**

**Day 4 (Sunday 2026-12-13):** **the Workbench.** Overnight our first AROS pull request (#2706, econsole's
`ACTION_COPY_DIR`) was merged upstream. AROS synced; then its whole system built for our target for the first time
(`workbench-complete`, plus the C libraries) and put on a card of its own (`make aros-workbench-card`, 512 MB; the
DOS-reserved name `AUX` left out). The first boot was a black screen, and the morning a hunt: a silent standard
Startup-Sequence (`set echo on`), Wanderer detaching, a bus-write logger in the CPU model (`M2K_TRACE_WRITES`) showing
Iris never got a screen, then four boots side by side: **AROS's theme is true-colour only** and Intuition doesn't
check, so on our 256-colour screen OpenScreen failed and Wanderer quit ("Couldn't lock screen!"). Without the theme
(and with `posixc.library`): **Wanderer's desktop at 960 x 540, 17.7 s of machine time after reset.** `make
test-workbench`: a drawer opened by double-click, its window dragged by its title bar (and, by mistake, the whole
screen dragged down by its own title bar, the Amiga way). The lab bench now holds mouse buttons 20 ms of machine
time (a real click, compressed by the lab bench's speed, fell between AROS's looks). Between the days: the software
plan (flagship programs compiled natively, RayStorm the flagship, Zune for MUI, m68kemu for old 68000 programs), the
GPU built multi-core from the start. **Phase 9 done.**

**Day 3 (Saturday 2026-12-12):** **AROS boots on the Mirage 2000.** The memory map moved to the AE350's real one
(our chips in its window at 0xE800_0000); the CPU model gained the AE350's timer (PLMT) and interrupt controller
(PLIC), our chips raise interrupts (Iris's VBLANK, the UART), Kickstart 0.3 runs on them; Iris got a hardware
mouse cursor (AROS's "3 plus 1"). AROS's own toolchain (GCC 16.2) and `virt-riscv` target built here and passed
their self-tests in QEMU; then **our board port (`arch/riscv-mirage2000`) booted from our boot ROM as "Kickstart
51.0"**: Exec's first words on our UART, and all five AROS kernel self-tests PASS on the lab bench (`make
test-aros`). The OS track's trial port succeeded: AROS it is. Then **AROS's DOS and shell**: every module linked
into one Kickstart image, DOS booting from `ECON:` (the emergency console on our UART), **a `1>` prompt that runs
commands** (one bug found and fixed in AROS's econsole along the way). Later that morning, **AROS's first driver for
one of our chips: `irisgfx.hidd`, the display driver for Iris**: the Kickstart now boots to AROS's boot console in a
window on the 960 x 540 screen, the banner and the `1>` prompt drawn by graphics.library into chip RAM, the pointer
on Iris's hardware cursor. Then **AROS's first disk**: `sdspi.device` for our SD card, and AROS boots from a FAT32
card made on the PC, its commands and libraries loaded from it, our own Startup-Sequence running in the window. A
bug in our CPU model came out on the way: it took interrupts inside an instruction, so a store to a chip could go
out twice (an SD read lost a byte). And by noon **Ida, the I/O chip, version 1**: the keyboard and the
mouse as events on pins, AROS's drivers for both, and the lab bench's "click the picture to type": a command typed
into AROS's window runs, and the pointer follows the mouse. **The machine has a screen, a disk, a keyboard and a
mouse.**

**Day 2, part 2 (Friday 2026-12-11, later the same day):** the day reopened. **The display moves to 1080p** (1920 x 1080 at
60 Hz, the native resolution of our monitors: no more scaling by the monitor), with a new set of whole-number modes
(640 x 360 stays the main game mode, now x3); the GPU's ambition settled (performance decides, past the era if need
be). Phase 0b: the hardware, the lab bench and the tests at 1080p. **Phase 2 done**: the boot ROM loads Kickstart
from a KICK file on the SD card or from the flash (the Amiga's checksum, a fallback, "insert a card"), Kickstart 0.1
says hello. The chips named (Mira, Iris, Morgana, Aria, Ida). **Phase 3 done**: Iris v1 shows a screen from chip RAM,
and Kickstart 0.2 has a Workbench-blue console at 1080p. The memory decided (32 MB chip + 128 MB fast, 256 MB max).
**OS-1 begun**: AROS already has a 32-bit RISC-V port (`riscv-virt`) that matches our CPU: our port is a new board.

**Day 2 (Friday 2026-12-11):** the remaining decisions (memory, era, display, the CPU's stand-in and the bus, the OS,
sound), the blog's what-if story, **Phase 0 done** (the lab bench shows a 720p test picture), **Phase 1 done** (a C
program on the RISC-V stand-in says "Hello from the Mirage 2000!" through the AHB port and our UART) and **Phase 1b
done** (floating point: the CPU model runs the A25's whole instruction set, riscv-tests 99/99).

**Day 1 (Thursday 2026-12-10):** the board inventoried ([docs/hardware-inventory.md](docs/hardware-inventory.md)),
the CPU chosen, the boot and the game model decided. The board is on its way (a few weeks): until it arrives we
build in software, on the lab bench, exactly as the Mirage 64 was built.

---

## The destination (draft, to be confirmed)

> A 32-bit home computer in the Amiga's spirit, on the Tang Console: its own custom chipset (display chip, copper,
> sprites, blitter, a multi-core GPU for 3D, multi-channel sound); a **true multitasking operating system** with a
> windowed desktop for productivity programs, driven by keyboard and mouse; an SD card drive; HDMI picture and sound;
> games that take over the machine **console-style**, booting straight from a card; and the Mirage 64's lab bench
> and tools for building software for it.

### The ambition: take AROS and its software to the next level (2026-12-11, the user)

**The focus is the AROS world's software.** The Mirage 2000 aims for **as much compatibility with AROS as possible**,
so the open-source productivity software written for the Amiga and AROS can be ported over: office suites, 3D
programs such as **RayStorm** (a raytracer with a MUI interface), programs scriptable through **ARexx**, and
whatever else is out there. Then we **enhance** them with what our machine adds (the GPU, our extra libraries) and
**contribute the changes back** to those projects. For example, RayStorm rendering on Morgana.

> "This is a good direction because we have decided not to be compatible with the games that take over the machine,
> but productivity software is all code that gets compiled. As long as the operating system libraries are in place,
> plus our additional stuff, and a much faster machine with better capabilities, it would take the AROS project to
> the next level. And it will also take the productivity software that exists for it to the next level when we
> create our own ports of them and enhance them. So this should be our focus." **Plus ports of the cool existing
> games** that are open source.

What AROS already offers for this (found in its source, [docs/os/aros-study.md](docs/os/aros-study.md)):
- **MUI** (AROS's Zune, `muimaster.library`) and ReAction: the GUI toolkits these programs are written with.
- **ARexx** (`rexxsyslib.library`, `rexxsupport.library`, the `RX` command): the scripting and automation system.
- **OpenGL** through Mesa (`workbench/libs/mesa`), with 3D drivers plugged in as **Gallium** drivers (the software
  one, `softpipe`, is a 536-line wrapper), plus a **Vulkan** library. **A Gallium driver for Morgana** would give
  every OpenGL program on AROS our GPU. That's the natural way in for "render on the GPU".

**The whole of AROS comes along** (the user, 2026-12-11): we are forking AROS, starting from it and taking it further,
so everything that comes with it must eventually work on the Mirage 2000: ARexx ("the scripting language that
automated everything"), MUI, the Workbench, its libraries and tools.

**Why OpenGL is the lever:** programs that draw 3D through OpenGL don't need to change. Their OpenGL calls go to
Mesa; on today's AROS machines Mesa mostly renders in software. Plug a Gallium driver for Morgana in underneath and
the same programs get faster, unchanged. The user: "not much of the original software has to really change. It will
just become faster because the OpenGL libraries will just work a lot faster." Two notes to carry forward:
(1) a **raytracer** like RayStorm usually computes its images on the CPU and uses OpenGL (if at all) only for its
editor's previews, so RayStorm-on-Morgana is the case where we'd contribute a GPU path to the program itself
(to check in its source); (2) a Gallium driver receives **shaders** (small GPU programs), so Morgana's design has to
meet what Gallium asks for, or its driver fills the gaps in software: part of Morgana's design study.

How it shapes the work: every chip stays AROS-compatible (the design rule above); the OS track keeps **AROS's
libraries and APIs intact** (our additions go beside them, never in place of them); Morgana's design looks at what
Gallium expects; porting and enhancing software is a track of its own once AROS runs (below: **Ports**).

## Decisions so far

| Date | Decision | Why |
|---|---|---|
| 2026-12-10 | **The name: Mirage 2000** | the family of the Mirage 64 |
| 2026-12-10 | **The board: Sipeed Tang Console with the Tang Mega 138K SOM** | the Primer 25K ran out of logic, block RAM, speed and connectors; this board has 6x the logic and block RAM, 1 GB of DDR3, HDMI, two USB-A ports, microSD, two PMODs, all on FPGA pins ([inventory](docs/hardware-inventory.md)) |
| 2026-12-10 | **The CPU: the hard RISC-V inside the FPGA** (Andes A25: RV32IMAFDC, MMU, 32 + 32 KB caches, 800 MHz per Sipeed, ~1,600 DMIPS estimated) | one core at 800 MHz beats four soft cores at 100 MHz in every case (4 x VexRiscv: ~480 DMIPS even if the work splits perfectly); it costs no logic, so the FPGA goes to the custom chips. **Fallback**: soft VexRiscv cores (~2,400 LUTs each, ~121 DMIPS at 100 MHz) if the A25 disappoints on the board. The "many cores" idea moves to the GPU, where the work (pixels, vertices) really splits |
| 2026-12-10 | **Software first, hardware as soon as it arrives.** Simulation speed is not a goal this time: the lab bench is for building, testing and debugging, the board for running | the Mirage 64 began software-only; once it ran on the board, the simulator mattered for writing code, not for running it |
| 2026-12-10 | **A real operating system, and games console-style** ("option C"): desktop programs share the chips through the OS's libraries; a game asks for **exclusive mode**: the OS pauses the background, hands it the chips (registers and command lists mapped straight into its memory), keeps files, input and timers available, and takes the machine back when it quits or a "home" key is pressed. A game card can boot straight into its game | the way modern consoles work. Amiga games took the whole machine because of a 7 MHz CPU, CPU-timed effects, 512 KB and write-only chip registers; at 800 MHz with timing done by the chips, an OS costs well under 1%, and our peripherals (USB, SD + FAT32, HDMI audio) are too complex for every game to bring its own drivers |
| 2026-12-11 | **The era: the machine after the Amiga's AAA chipset, with the GPU it never had.** As Amiga owners we waited for AAA (it never reached the market, and had no GPU); the Mirage 2000 picks up from there | the guide for every choice: more color and speed than the Amiga ever got (OCS/ECS: 32 colors at 320 wide, 16 at 640), 3D on top, but a machine of its time, not a modern PC |
| 2026-12-11 | **Wide screens, not 4:3**: the Mirage 2000 targets today's LCD monitors and TVs; a desktop of at least ~720 lines; several resolutions for games | the Mirage 64's 4:3 picture gets black bars on every screen there is; 640 x 480 is too little for a modern desktop |
| 2026-12-11 | **The story (the era, refined): the Amiga that made it past AAA.** AAA was developed from the late 1980s and shelved around 1993; its planned successor **Hombre** (a 3D chipset built around HP's PA-RISC CPU, for a computer and a "CD64" console) died with Commodore's bankruptcy in 1994. The Mirage 2000 is the machine that would have come after them: **the Amiga of the year 2000** (the name says it), a RISC CPU, custom chips and a 3D GPU | the blog tells it this way; every choice should feel like a high-end computer or console of that time |
| 2026-12-11 | *(Superseded later the same day by the 1080p row below.)* **The display: one output, 1280 x 720 at 60 Hz (720p, 16:9)**, always, with HDMI sound; the display chip scales other modes by whole numbers (no re-sync, crisp pixels). **Modes:** 1280 x 720 (desktop, x1), **640 x 360 (the main game mode, x2)**, 426 x 240 (x3), 320 x 180 (x4), 320 x 240 in a 4:3 window (x3). **Depths:** 8-bit (256 of 16.7 M), 16-bit (65,536), 32-bit (16.7 M + 8-bit alpha), per layer; several layers stacked (Amiga screens). **The desktop defaults to 1280 x 720 at 16-bit** (8-bit lighter) | 720p is a native mode of every monitor and TV; 1080p60 needs 1.485 Gbit/s per HDMI pin, beyond the board's ~1.25 (1080p30 is too slow). Bandwidth at 60 Hz: 720p 55 / 111 / 221 MB/s (8/16/32-bit), 640 x 360 14 / 28 / 55; one SDRAM module gives ~150-200 MB/s usable, so the 720p desktop makes the second module (or showing it from DDR3) worth it; 3D at 640 x 360 fits one module if the GPU renders in tiles (the Dreamcast's way), 720p 3D needs several GPU cores. To try on the user's monitors |
| 2026-12-11 | **Memory: two kinds, Amiga-style.** The **SDRAM module(s)** (64 MB each, 16-bit, ~266 MB/s, a short and steady wait) as **video / chip memory** for the custom chips; the **DDR3** (1 GB, up to 3.2 GB/s, a long wait per access) as **fast memory** for the CPU, the OS, programs and big assets. Planning what lives where is part of each chip's design. Every chip tolerates memory delays ("ask, the answer comes later, in order"), so moving a buffer between memories is a setting, not a redesign; the DDR3's real wait is measured on board day | the chip RAM / fast RAM split of the Amiga: chips and CPU never queue for the same memory; scattered small accesses (blitter, GPU, sprites) suit SDRAM; the CPU's caches suit DDR3's bursts. A second module is ordered |
| 2026-12-10 | **Bare-metal takeover stays possible**: a program may take everything, interrupts included, Amiga-style ("if somebody wants to code something that way, that's up to them"); reset or the home key brings the system back | demos, purists, the old way |
| 2026-12-11 | **The operating system: an Amiga-compatible kernel (the AmigaOS API) with our own extensions.** First choice: **a fork of AROS** (the only open-source AmigaOS: a re-implementation of the AmigaOS 3.1 API since 1995, AROS Public License), ported to RISC-V and taken to our level (exclusive mode, the copper and blitter, the GPU, the boot from flash). If the port proves too hard: **our own kernel in the Amiga's style**. Linux is ruled out ("we're not going to be original by doing something Linux-wise"). A trial port decides (the OS track, below) | the AmigaOS API brings Amiga open-source software along: C programs recompile with small tweaks, and run faster with our GPU (assembly games mostly won't: not the point). Not a compatible Amiga (old ROMs and games won't run): **the better Amiga, in the spirit of its OS**. AROS already works as we'd want: one shared address space, libraries with jump tables, ELF programs. Its cost: no official RISC-V port exists, so we'd do it. **Corrected the same day by the OS-1 study** ([docs/os/aros-study.md](docs/os/aros-study.md)): AROS's current source has RISC-V ports, one of them (`riscv-virt`) 32-bit, M-mode, no MMU, `rv32imafdc`/`ilp32d`: our machine's port is a new *board*, not a new CPU |
| 2026-12-11 | **The sound chip, Paula's successor: 64 voices** of sampled sound by DMA; 8-bit (Amiga MODs as they are), 16-bit and 4-bit compressed (ADPCM) samples; per voice: interpolated pitch (an "Amiga-raw" switch), loops, volume and stereo position, a hardware envelope (ADSR), a resonant filter; streaming voices (double buffers, an interrupt); a reverb/echo unit (second stage); 48 kHz stereo to HDMI and the speaker; **the Mirage 64's SID as a guest**; an AHI driver for AROS. Registers decided in its phase | the era's high end (Sound Blaster Live! and the Dreamcast: 64 voices, the PS2: 48) against Paula's 4 and AAA's planned 8; cheap in an FPGA (one engine serves every voice in turn; 64 voices of 16-bit need ~6 MB/s). The user remembered MODs growing past Paula's 4 channels by software mixing (OctaMED: 8, its last version 64): **a 64-channel MOD now plays with every channel on its own hardware voice** |
| 2026-12-11 | **The CPU in the lab bench: our own C++ RISC-V model** of the A25 (RV32IMAFDC, its interrupt controller and timer), outside the Verilog, driving the same pins the real A25 uses; tested instruction by instruction against Spike (the official RISC-V reference simulator). **The bus: AHB at the CPU's edge** (what the A25 speaks: a 32-bit port into our chips' registers, a 64-bit port for our chips into its memory, 16 interrupt lines), **our own simple buses inside** (a register bus, every register readable; "ask, the answer comes later" memory streams). **The CPU's memory starts on Gowin's built-in DDR3 controller** (16-bit: one DDR3 chip, 512 MB; side lanes let our chips use it); both chips through our own controller later if needed | the A25 is sealed (encrypted Verilog): it can't be simulated, only stood in for. A model of our own runs exactly its instruction set, gives the debugger panels full sight, and is a lesson in itself; not clock-exact, but a cached CPU isn't predictable anyway and our chips never depend on CPU timing. Facts from Gowin's own IP files ([inventory](docs/hardware-inventory.md)) |
| 2026-12-11 (part 2) | **The display, revised: one output, 1920 x 1080 at 60 Hz (1080p, 16:9)**, always, with HDMI sound; the display chip scales every mode by a whole number. **Modes:** 1920 x 1080 (x1), **960 x 540 (x2: the desktop's default, 16-bit)**, **640 x 360 (x3: the main game mode, unchanged)**, 480 x 270 (x4), 384 x 216 (x5), 320 x 180 (x6). 426 x 240 and the 320 x 240 window are dropped (1080 doesn't divide by 240). **Depths** as before (8/16/32-bit per layer, layers stacked). A full 1920 x 1080 desktop stays possible if the memory keeps up. **Fallback: 720p** (74.25 MHz; 640 x 360 is then x2) | an LCD shows only its **native resolution** sharply; anything else goes through the monitor's own scaler, by fractions. The user's monitor (a 15.6" portable LCD, like most monitors and TVs) is 1920 x 1080: 720p arrives scaled x1.5 (soft, uneven pixels), the Mirage 64's 640 x 480 x2.25. At 1080p every pixel is the panel's own and all scaling is ours, in whole numbers. Costs: a 148.5 MHz pixel clock and **1.485 Gbit/s per HDMI wire**, above the 1.25 Gbit/s LVDS figure that chose 720p this morning, but Gowin's own GW5A kit lists HDMI 1080p60, so it's for board day to show. Bandwidth at 60 Hz: 960 x 540 16-bit 62 MB/s (easy), 1920 x 1080 16-bit 249 MB/s (too much for one SDRAM module), 640 x 360 16-bit 28 MB/s. The lab bench: the same 17 MHz, so 7 pictures a second (doesn't matter: speed isn't the goal) |
| 2026-12-11 (part 2) | **The GPU: performance decides; past the era if need be.** The 138K's fabric (138,240 LUTs, 298 DSP multipliers) has room for a GPU of **several cores in parallel**; we build toward it and measure on the board. An 8-core GPU wasn't on any desk in 2000 (that came years later), so going there is the **what-if beyond the what-if**, and the blog says so when we do. Every option stays on the table | the user: "all options are on the table to create something performant", while keeping the design respectful of its generation. The era guides the style (chips, registers, command lists, an Amiga-like OS); performance guides the size |
| 2026-12-11 (part 2) | **The chips' names** (Amiga-style: women's names that spell what the chip does): **Mira** the system controller (**M**emory **I**nterface and **R**equest **A**rbiter; also the first letters of *Mirage*), **Iris** the display chip (**I**mage **R**aster and **I**nteger **S**caler), **Morgana** the GPU (from *Fata Morgana*, the mirage that paints castles in the sky), **Aria** the sound chip (**A**udio **R**endering and **I**nterpolating **A**rray), **Ida** the I/O chip (**I**nput **D**evices **A**dapter). **Copper** and **Blitter** keep the Amiga's names. Kickstart and Workbench too | the Amiga's chips were Agnus, Denise and Paula, then Alice and Lisa (AGA), then Andrea, Monica, Mary and Linda (AAA): the Mirage 2000's are the next generation of the family. The user chose this set ("option A") over a mirage/optics theme |
| 2026-12-11 (part 2) | **How much memory: a well-equipped computer of 2000.** **32 MB of chip RAM** (screens, textures, sound: the SDRAM) and **128 MB of fast RAM** (CPU, OS, programs: the DDR3), **256 MB** with the "maxed out" expansion: 160 MB in all. The DDR3 holds more, but the machine uses and reports only its fast RAM (Amiga-style: like an expansion board's setting; the lab bench may offer 64/128/256 to test the base model). Kickstart moves to the top 8 MB of the 128 MB (0x0780_0000) | 1 GB would be absurd for 2000. Then: a new PC or Mac had 64-128 MB, a top graphics card 32-64 MB, the PS2 32 + 4 + 2 MB, the Dreamcast 16 + 8 + 2 MB; a 1992 Amiga 4000 had 2 + 4 MB, 16 MB was "elite" (the user). 32 MB of chip RAM holds a 1920 x 1080 32-bit screen (8 MB) with room for textures and sound; the user: "an awesome computer of that generation for an Amiga style machine of year 2000" |
| 2026-12-11 (part 2) | **AROS compatibility is a design rule for every chip.** Each chip is designed so AROS's driver model can use it directly ([docs/os/aros-study.md](docs/os/aros-study.md)): **Iris** offers the pixel formats AROS knows (LUT8, RGB16_LE, later 32-bit) and a **hardware cursor** for its `SetCursorShape/Pos/Visible`; the **blitter** accelerates AROS's drawing hooks first (`CopyBox`, `FillRect`, `PutTemplate`, `PutPattern`, `DrawLine`); interrupts reach the CPU through the A25's **PLIC**, time through its machine timer (**PLMT**); memory is described as AROS memory lists (chip RAM `MEMF_CHIP`, fast RAM `MEMF_FAST`); storage and input fit AROS's SD card, FAT and keyboard/mouse drivers. Our extras (1/2/4-bit chunky modes, the copper, Morgana, Aria's 64 voices) are welcome **on top**, as long as the AROS path always works. Each chip's lesson says what AROS expects of it | the goal: "to be able to compile any open source projects of Amiga with relative ease into our version", not running 68000 games ("anybody who compiled AROS for RISC-V will not have been able to play any 68000 machine level games anyways"). The user: "if AROS has any hardware requirements, we make sure that our chip designs are compatible with it. This opens up the door for a lot more Amiga compatibility"; "it guides us on how to build our chips moving forward" |
| 2026-12-12 | **Our AROS fork lives on GitHub: [edster9/AROS](https://github.com/edster9/AROS), branch `mirage2000`** (public, as forks of AROS are), documented as part of the Mirage 2000 project (`arch/riscv-mirage2000/README.md` there, [docs/os/aros-study.md](docs/os/aros-study.md) here). The Mirage 2000 repository itself goes public soon | the user: our own fork, "so we share our contributions to it". General fixes (like econsole's `ACTION_COPY_DIR`) are committed on their own so they can be offered upstream; the APL asks for the source of our changes anyway |
| 2026-12-12 | **Keeping up with AROS: a standing rule.** Pull AROS's upstream changes into our fork regularly (at the start of each AROS session), while our fork is mostly AROS. Once we've built a lot of our own system on top, the merges become **selective**: we take what we want | AROS moves fast (547 commits in the month to 2026-12-12, about 4,700 in a year, ~96% of pull requests merged); months of drift would make every merge painful. The user: "it will be quite challenging until the point where we start to add a lot more on top" |
| 2026-12-12 | **Plan for 68000 compatibility through AROS's `m68kemu`**: classic, system-friendly 68k Amiga programs (its README names DPaint, LZX, SysInfo) running on the Mirage 2000 inside AROS's emulator, their library calls going to native AROS. It builds today for x86-64, 64-bit ARM and 64-bit RISC-V, **not yet 32-bit RISC-V (our A25)**: bringing it to rv32 is on our list, and our design keeps room for it (memory: it uses a 32 MB space per program; speed: an 800 MHz CPU emulating a 68000). Games that take over the machine stay out of scope | found in AROS's activity (rom/m68kemu, by metaneutrons, very active); the user: "we should definitely plan for that being part of our design" |
| 2026-12-14 | **Chip RAM is the SDRAM, behind Mira; the lab bench meets it at a plug.** Mira v1 (`rtl/mira/mira.v`, "Memory Interface and Request Arbiter") owns 32 MB of chip RAM at 0xE800_0000: its customers (the CPU through the register bus, Iris's read stream; later the copper, blitter, sound, GPU) take turns, Iris first with the CPU every 5th turn; one way out, the **chip RAM plug** (`cr_*`: requests taken on `cr_ready`, read answers later, in order). On the lab bench a C++ model of the module's timing answers it (`sim/common/sdram.cpp`: W9825G6KH at 133 MHz, rows, CAS 2, refresh); on the board, an SDRAM controller in the board's wrapper (from the Mirage 64's proven `sdram16.v`) | the Mirage 64's way (its banked RAM and video memory met the lab bench at a request/answer plug, the SDRAM controller lived in the board folder): the lab bench stays fast and doesn't guess the board's clocks and pin timing, which board day measures. The block-RAM chip RAM was always a stopgap (the user: "the Mirage 2000 was never going to be without the SD-RAM module") |
| 2026-12-14 | **MEMF_CHIP is the real chip RAM** (AROS: 32 MB at 0xE800_0000, priority -10; the Day 3 stand-in of 8 MB of fast RAM is gone); Iris's driver takes its screens from it | the Amiga's meaning: what the chips can see. Screens, and what the blitter, copper and sound will work on, come from one pool. The CPU reaches it more slowly than fast RAM, as on the Amiga (the Day 3 open question, answered) |
| 2026-12-14 | **The Workbench defaults to true colour** (960 x 540, 32 bits a pixel, Iris's new DEPTH 5; 16-bit stays selectable). *Updates the Day 2 row (16-bit desktop default)* | 16.7 million colours cost nothing visible on the lab bench (it boots as fast as at 16 bits) and Iris needs ~124 MB/s of the module's ~266 with room for the CPU (`make test-iris`). It doubles the screen's share of chip RAM bandwidth, which the blitter and sound will want: to revisit then. **It needs the SDRAM at about 100 MHz or more**: at 74.25 MHz (half our clock) the true-colour desktop underruns every line while the CPU uses chip RAM (`M2K_SDRAM_MHZ=74.25`): a board-day measurement. The user: "our Workbench will run in 256 color mode or even higher" |
| 2026-12-30 | **Iris shows screens from the CPU's main memory too** (`BASE` bit 31, a line at a time through `rtl/mira/scan.v` and the board's cache). AROS's desktop lives there; chip RAM stays for games' screens, the blitter and sound. *Updates the 2026-12-14 row: AROS's screens no longer come from MEMF_CHIP* | board day 2: the CPU draws ten times faster there, and 71-75 % of a scrolling window's time was copying the result to chip RAM (16 MB/s). A shared picture also leaves chip RAM's bandwidth to the chips |
| 2026-12-30 | **Bella, the blitter, works in the CPU's main memory** (0xEF06_0000, `rtl/bella/bella.v`), through a third port of the board's cache (`l2cache.v`), from a queue of 7 jobs; she can wait until the beam is off a rectangle. Version 1: fill, copy (overlapping too), cut-out, stencil (text), pattern. Not yet: blending, lines, chip RAM | that's where the desktop is. The CPU's own data cache is the driver's business, as with Iris: written back before she reads, forgotten before she writes |

### Follows from those (recommended, to confirm when we build them)

- **The boot, Amiga-style updated:** a small **boot ROM** in block RAM (sets up DDR3, a boot screen) loads the
  **Kickstart** (the kernel and its core libraries) from the **SPI flash**, or from a `KICK` file on the SD card if
  there is one (a new kernel tested by copying one file: the Amiga 1000's Kickstart disk, reborn), copies it into DDR3,
  write-protects it and starts it. Kickstart then looks at the SD card: a Workbench card runs its startup script and
  opens the desktop; a game card starts its game; a key held at power-on opens a boot menu.
- **Kickstart's contents:** the kernel (tasks, memory, messages, interrupts), drivers for our chips, the FAT32 file
  system, input, graphics and the GUI toolkit. Programs reach it through **library jump tables, never fixed
  addresses** (the Amiga 500+ broke games that jumped into Kickstart 1.3's ROM).
- **Chips designed for sharing and exclusive mode:** every register readable (the OS saves and restores a chip's
  state: the Amiga's write-only registers made takeover one-way); timing done in hardware (copper, display lists,
  DMA, command lists), never by counting CPU cycles; memory protection so a crashing game can't harm Kickstart; a home
  key with its own interrupt (the Mirage 64's RESTORE).
- **The lab bench boots the same way:** the flash is a file answering on the SPI pins, like the Mirage 64's SD card.
- *(Built in Phase 2, Day 2 part 2: the card first, then the flash, the Amiga's checksum, Kickstart at the top 8 MB
  of the DDR3. Still to come: write-protecting Kickstart (the A25's PMP), the boot screen, the boot menu key.)*

---

## The architecture (a first sketch, to be decided chip by chip)

```
             ┌──────────── GW5AST-138 FPGA ─────────────────────────────────────────────┐
             │  hard: Andes A25 RISC-V (AE350)                                          │
             │          │ AXI bus (in the lab bench: a C++ RISC-V model on the same pins)│
             │   ┌──────┴────────────── system bus + memory arbiter ──────────────┐     │
 DDR3 1 GB ──┼── │ DDR3 controller     DMA slots for every chip, interrupts        │     │
             │   └──┬──────┬──────┬──────┬──────┬──────┬───────────────────────────┘     │
             │   display copper blitter  GPU   sound   I/O (USB x2, pads, SD, UART,     │
             │    chip                 (3D)          flash, timers, LEDs, buttons)      │
             └──────┼──────────────────────────┼──────────┼──────────────────────────────┘
                  HDMI (picture + sound) ◄─────┘          └─► keyboard, mouse, pads, SD card
```

| Chip | Amiga ancestor | First ideas |
|---|---|---|
| **Mira** (system controller) | Agnus (DMA, memory) | DDR3 controller, arbitration between the CPU and the chips, DMA slots, interrupt lines into the A25's PLIC |
| **Iris** (display chip) | Denise | screens of different modes stacked on one display (Amiga screens), chunky pixels (8-bit palette, 16 and 32-bit color), layers with smooth scrolling, hardware sprites (the mouse pointer) |
| **Copper** | Copper | a list processor synchronized with the beam: changes any chip register at any screen position |
| **Bella** (blitter) | Blitter | **B**lock **E**ngine for **L**ines, **L**ayers and **A**reas: fills, copies, cut-outs through a mask, text, patterns, in main memory, 16 bytes at a time, from a queue of jobs (version 1); blending and lines come next. Scaling and triangles are Morgana's |
| **Morgana** (GPU) | (none: the 3D generation after the Amiga) | **several cores**: triangles, Z-buffer, texture mapping, shading, fed by command lists; the 298 DSP multipliers are its fuel; built in stages |
| **Aria** (sound chip) | Paula | many channels of sampled sound by DMA (the Amiga had 4), 48 kHz to HDMI and the speaker; maybe the Mirage 64's SID as a guest |
| **Ida** (I/O chip) | the CIAs | timers, two USB hosts (keyboard and mouse on their own ports), PlayStation pads, SD card, serial console + Mirage Link, flash |

---

## Next decisions (in the order we need them)

1. ~~The destination~~: the era is decided (above). **The first big goal (2026-12-11): boot to the Workbench and
   open a window with the mouse** (the CPU, the display chip, input, storage and the OS together: the Mirage 2000's
   "Zork"). Then exclusive mode and a game card, then the GPU.
2. ~~The display~~: decided 2026-12-11 (above), revised later the same day: **1080p**, the monitors' native resolution.
3. ~~The CPU in the lab bench and the bus~~: decided 2026-12-11 (above). Gowin's AE350 manual read at the end of
   Day 2 ([docs/ae350-notes.md](docs/ae350-notes.md)): **our chips must move into the AE350's extended AHB window,
   0xE800_0000-0xEFFF_FFFF** (0xA000_0000 is its ILM); PLIC at 0xE400_0000, machine timer at 0xE600_0000; the
   CPU starts at 0x8000_0000 (our boot ROM: right). **Moved on Day 3 (2026-12-12):** chip RAM 0xE800_0000, the
   chips' registers 0xEF00_0000 + 64 KB each (sysctl, UART, flash, SD, Iris), the CPU model passing exactly the
   AE350's two windows to our pins.
4. ~~The operating system~~: decided 2026-12-11 (above): AROS fork or our own, Amiga-compatible either way; the
   OS track settles which.
5. ~~The memory~~: decided in direction (2026-12-11, above): SDRAM = video/chip memory, DDR3 = fast memory. Still to
   plan: what lives where, chip by chip, and whether the display reads from SDRAM or DDR3 (bandwidth, item 2).
   **Open (Day 3, Lesson 4b): what AROS's MEMF_CHIP is.** Today the lowest 8 MB of fast RAM stand in (AROS needs
   some), and Iris's driver keeps the real chip RAM (512 KB of block RAM) for screens. Once the SDRAM is chip RAM,
   MEMF_CHIP could be the real thing, as on an Amiga: sprites, sound buffers and screens from the memory the chips
   see.
6. **Each chip, when its phase comes**: the sound design (channels, synthesis), the GPU's first generation (a
   PlayStation-like fixed pipeline first?). ~~The chips' names~~: decided 2026-12-11 (Mira, Iris, Morgana, Aria, Ida); 2026-12-30: Bella.
7. ~~Languages and tools~~ (2026-12-11): **GCC for RISC-V** (C, C++), the compiler AROS uses too. One day a BASIC in
   the spirit of AMOS (the Amiga's game BASIC: its source is open, MIT, but 68000 assembly, so ours would be new).

## Phases (a first draft)

Each phase ends in something you can see working. Don't move on until it does.

| Phase | What | Done when |
|---|---|---|
| 0 ✔️ | **Workbench** (done 2026-12-11, Day 2): the repo, the Makefile, the lab bench brought over from the Mirage 64 (monitor panel, board panel, Computer view, docking, remembered layout, SimHost), Dear ImGui (v1.93.1-docking), the RISC-V GCC (xPack 15.2.0, `~/projects/electronics/riscv-gcc`), `system_top` with 720p timing (74.25 MHz, 1650 x 750, sync +/+), 8 test patterns for checking a real monitor, `make test-video` (every pixel of every pattern vs. a C++ reference) PASS; 30.4 MHz simulated (41%, 24.5 pictures a second). Lesson: `docs/lessons/phase-00-workbench.md` | color bars at the chosen resolution in the lab bench |
| 0b ✔️ | **1080p** (done 2026-12-11, Day 2 part 2): `video_timing.v` at 1920 x 1080 (148.5 MHz, 2200 x 1125, sync +/+; 12- and 11-bit beam counters), the test patterns redrawn (240-pixel bars, a 120-pixel grid of 16 x 9, a circle of radius 480), the UART's divisor worked out from the clock (1289), the CPU model at 5.39 cycles per clock, the monitor model told 1080p60 from 1080p30 by frame rate. All tests PASS (video: every pixel of every pattern, 2,073,600 each; a bus transfer now 34 ns). 17.4 MHz simulated, 7 pictures a second. Lesson 0, section 9 | the test patterns at 1920 x 1080 in the lab bench |
| 1 ✔️ | **The CPU on a bus** (done 2026-12-11, Day 2): the A25's AHB port on `system_top` (`ahb_slave.v` -> our register bus -> decoder), a 16 KB boot ROM at 0x8000_0000, the system controller (0xA000_0000: ID "M2K0", BUILD, CLOCK, SWITCHES, LEDS, SCRATCH), the UART at 32 bits (0xA001_0000); the A25 stand-in (`a25.cpp` + `rv32.cpp`: RV32IMAC + Zicsr + M/S/U privilege, 512 MB DDR3 inside, AHB master clock by clock, instruction cache, 10.77 CPU cycles per clock); the boot program in C (`sw/boot`, GCC 15.2); terminal + RISC-V CPU panels (registers, disassembly, breakpoints, stepping). Tests: **riscv-tests 78/78** (rv32ui/um/ua/uc/mi), `test-bus`, `test-serial` (hello, echo, 200 characters back to back). Bug found: the UART's receive race ("HH!"). 17.0 MHz simulated, CPU 6.8 MIPS. Memory map provisional. Lesson: `docs/lessons/phase-01-cpu.md` | "Hello" from a C program on the serial terminal |
| 1b ✔️ | **Floating point** (done 2026-12-11, Day 2): F and D in the model (`rv32_fp.cpp`: the PC's FPU with the rounding mode per instruction and its flags read back; RISC-V's own rules by hand: canonical NaN, saturating conversions, fmin/fmax, NaN-boxing; mstatus.FS; fcsr), compressed FP loads/stores, FP disassembly, the FP registers in the CPU panel; the software on `rv32imafdc` / `ilp32d` (the boot program prints sqrt(2) from `fsqrt.d`). **riscv-tests 99/99** (+ rv32uf 11, rv32ud 10). Lesson: `docs/lessons/phase-01b-fpu.md` | rv32uf + rv32ud pass; the boot program built for rv32imafdc |
| 2 ✔️ | **The boot** (done 2026-12-11, Day 2 part 2): `spi.v` (the Mirage 64's, on the 32-bit bus; BUSY in DATA, a clock divider, card detect), twice: the flash at 0xA002_0000, the SD card at 0xA003_0000; the boot ROM (4,073 bytes) finds Kickstart in a KICK file on the card (SD start-up in SPI mode, a small FAT32 reader) or in the flash 8 MB in, checks a 32-byte header and **the Amiga's Kickstart checksum** (end-around carry, sum = 0xFFFFFFFF), loads it to **0x1F80_0000 (the top 8 MB of the DDR3)**, `fence.i`, jumps with the source in a0; neither found: "insert a card" and wait. Kickstart 0.1 (`sw/kickstart`, 1,496 bytes) = the Phase 1 program; `sw/lib/console.c` shared. Lab bench: a SPI flash model, the Mirage 64's SD card + FAT32, `mkcard`, `make run-card`, Kickstart's labels in the debugger, the 1080p picture shrunk properly in the panel. **make test-boot**: 8 boots (flash, card, 1 KB clusters, no KICK, damaged KICK, blank card, damaged flash then a card inserted, erased flash) PASS; it found a race (a card inserted while the message printed was never noticed). `make test-bus` plays an SPI device on the pins. 11.5 MHz simulated. Lesson: `docs/lessons/phase-02-boot.md` | Kickstart's first words, loaded from the flash or the card (the boot *screen* waits for the display chip, Phase 3) |
| 3 ✔️ | **Iris, the display chip, first version** (done 2026-12-11, Day 2 part 2): `rtl/iris/iris.v`: one screen from chip RAM, any size and place, **whole-number scaling x1-x8 across and down separately**, 1/2/4/8-bit chunky pixels through a 256-colour palette (24-bit) or 16-bit RGB 5:6:5, a border, BEAM/FRAME/VBLANK; two line buffers fetched a line ahead through a **read stream** (latency-tolerant, ready for SDRAM); three pipeline stages (syncs delayed to match); off = the test pattern. **Chip RAM**: 512 KB of block RAM at 0x9000_0000 (an Amiga 500's worth; the SDRAM replaces it). Kickstart 0.2: a console on Iris (960 x 540, 16 colours, x2, the Mirage 64's 8 x 16 font: 120 x 33, Workbench 1.x colours, orange cursor), everything printed goes to screen and serial. `--no-cpu` lets a test drive the AHB pins. **make test-iris**: registers + six screens, every pixel vs. a C++ reference; `make test-serial` reads the monitor. Found: a screen that never ended after a mid-frame change (`==` became `<`), the test pattern a pixel late, a cursor that ate letters. 8.8 MHz simulated. Lesson: `docs/lessons/phase-03-iris.md` | a prompt on the screen |
| 4 ✔️ | **The kernel**: tasks, memory, messages, interrupts, timers. **Comes from AROS** (Exec): our part is the hardware it needs: the timer and interrupts (done Day 3, 2026-12-12: AROS's kernel self-tests PASS on the lab bench, DOS and its shell run). Lesson: `docs/lessons/phase-04-aros-boots.md` | several tasks printing side by side (AROS's self-tests do: Day 3) |
| 4b ✔️ | **AROS's display driver for Iris** (done Day 3): `irisgfx.hidd` in our AROS fork: Iris's six scaled modes at 8 and 16 bits, screens in chip RAM shown in place (no copying), the pointer on Iris's hardware cursor; graphics, layers, intuition and the console devices in the Kickstart (921 KB). With no disk, AROS boots to DOS's boot console in a window on the 960 x 540 screen (0.68 s after reset). `make test-aros` part 3 checks the picture. Lesson: `docs/lessons/phase-04b-aros-display.md` | AROS's own window on the screen |
| 5 ✔️ | **Input and storage**: keyboard, mouse, pads, SD card, FAT32 (done Day 3, 2026-12-12). **Storage:** `sdspi.device` (AROS's driver for our SD card, SPI mode), partition.library and fat-handler in the Kickstart; AROS boots from a FAT32 card made on the PC (`make aros`: AROS's 132 commands, 24 libraries, our `S:Startup-Sequence`), runs `Version`, `Dir`, `Avail`, `Info` from it; a CPU-model bug found and fixed on the way (interrupts taken inside an instruction). Lesson: `docs/lessons/phase-05a-aros-disk.md`. **Input:** **Ida v1** (`rtl/ida/ida.v`, 0xEF05_0000): key events (USB codes) and mouse reports on pins, a queue of 16 key events with their modifiers, the mouse as two wrapping counters (the Amiga's JOY0DAT idea), an interrupt; AROS's `idakbd` and `idamouse` drivers (from the Amiga's, polled at VBLANK, Poseidon's USB-to-Amiga key table); a tablet's absolute position too (USB has those): the lab bench is one, your pointer's place over the picture (at a few percent of real speed a mouse's moves can't follow your hand); a click on the picture gives it the keyboard. Lesson: `docs/lessons/phase-05b-ida-input.md`. (Pads: later, with the games) | files listed, a program loaded and run; typing into AROS's window |
| 6 | **Copper, sprites, layers, screens** | a mouse pointer; screens with different modes on one display |
| 7 | **The blitter** ✔️ (version 1: Bella, 2026-12-30) | windows drawn and moved by it |
| 7b | **OpenGL in software, with a 3D score in MirageMark** (added 2026-12-31) | AROS's OpenGL test programs run on the board; the CPU's score is Morgana's baseline |
| 8 | **Sound** | music by DMA |
| 9 ✔️ | **The GUI**: windows, menus, the desktop (Workbench) (done Day 4, 2026-12-13): **from AROS**: its whole system built for our target and put on a card of its own (`make aros-workbench-card`, 512 MB, AROS's Startup-Sequence), Wanderer's desktop at 960 x 540 in 256 colours, 17.7 s of machine time after reset (`make run-workbench`). `make test-workbench`: the desktop, a drawer opened by double-click, its window dragged by its title bar. The theme left out (true-colour only; Intuition doesn't fall back on 8-bit screens: it returns with Iris's 16/32-bit screens). The lab bench holds mouse buttons 20 ms of machine time (a real click, compressed by the lab bench's speed, fell between AROS's looks). Lesson: `docs/lessons/phase-09-workbench.md` | a desktop with icons, a program in a window |
| 10 | **Exclusive mode and booting a game card** | a game boots from its card and returns to the desktop |
| 11+ | **The GPU**, in stages, each proven by a demo | a textured 3D scene |
| **OS-1** (started) | **The AROS study** (begun 2026-12-11, Day 2 part 2: preliminary findings in [docs/os/aros-study.md](docs/os/aros-study.md); AROS has a 32-bit RISC-V port to build on; a first plan A-E) (a session of its own, alongside Phase 0): the source tree, the size of its hardware layer (kernel.resource, exec's CPU parts), how the ARM port was done (the closest model), its build system and toolchain, any RISC-V attempts to learn from; a porting plan with an estimate | a written plan: what a RISC-V port takes |
| **OS-2** ✔️ (Day 3) | **The AROS trial port** (done 2026-12-12: `arch/riscv-mirage2000` in our AROS fork, booted by our boot ROM as a KICK image, Exec up, the five kernel self-tests PASS on the lab bench; `make test-aros`; [docs/os/aros-study.md](docs/os/aros-study.md) step C) (after Phase 1, when the RISC-V model runs C on the lab bench): AROS's kernel built for RISC-V, booted on our CPU model | Exec's first words on the serial terminal, **or** the decision to write our own kernel |
| **Ports** | **The software track** (once AROS boots to the Workbench): port open-source AROS/Amiga programs (productivity first: office, 3D such as RayStorm, ARexx-scriptable tools; then open-source games), then enhance them with our GPU and libraries and contribute the changes upstream | each program a demo of its own |
| **B0** ✔️ | **Board prep** (done Day 5, 2026-12-14): the Tang Console's wrapper (`boards/tang_console/`) written before the board arrived and built with Gowin's tools (`make board`): the AE350 (our `riscv_ae350_config.v`), five PLLs, `sdram32.v` (`make test-sdram32`), DVI at 1080p, the USB ports, the pins. 6% of the chip; **timing met** at 148.7 MHz (ours) and 100.9 (the SDRAM controller). Lesson: `docs/lessons/phase-b0-board-prep.md` | a bitstream that builds and meets timing |
| **B** ✔️ | **Board day** (2026-12-29 and 30: every item but CoreMark, which AROS and `sw/drawbench` replaced): CoreMark on the A25 (Sipeed's AE350 demo) and on VexRiscv (LiteX supports this board), DDR3 speed, **HDMI color bars at 1080p60** (1.485 Gbit/s per wire: if the pins can't, the fallback is 720p), a USB keyboard and mouse, the SD card. Then every finished chip moves onto the board | the CPU decision confirmed with measurements |

## What carries over from the Mirage 64

Everything that made the Mirage 64 work: the **pin boundary** (the lab bench talks to the computer only through its
pins, like lab equipment), the lab bench itself (Dear ImGui panels, the monitor, the serial terminal, the debugger,
the logic analyzer, the live schematic generated from the Verilog, the Computer view, the browser version), the
`make test-*` suites checking every chip against a C++ model, the lessons, the blog, Mirage Link and `m64`, Gowin's
tools driven headless from WSL, and Verilog for HDMI with sound, SDRAM, USB keyboards, SD cards and gamepads.
