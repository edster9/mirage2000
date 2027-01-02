# The A25's surroundings: notes from Gowin's AE350 manual

*Facts taken from Gowin's **RiscV_AE350_SOC Software Programming Manual** (MUG1029-1.3E, March 2025; the user's
download, kept outside the repo: the PDF is Gowin's copyright, these are our notes). Page numbers are the manual's
own. Read 2026-12-11, at the end of Day 2. These replace the guesses in our provisional memory map.*

## The memory map (Table 3-1, pp. 9-10)

| From | To | What |
|---|---|---|
| `0x0000_0000` | `0x7FFF_FFFF` | DDR / SRAM data memory |
| `0x8000_0000` | `0x8FFF_FFFF` | ROM / flash instruction memory: **where the CPU starts** |
| `0xA000_0000` | `0xA000_FFFF` | ILM (the CPU's local instruction memory) |
| `0xA020_0000` | `0xA020_FFFF` | DLM (local data memory) |
| `0xC000_0000` | `0xC00F_FFFF` | BMC |
| `0xE000_0000` | `0xE00F_FFFF` | AHB decoder |
| `0xE400_0000` | `0xE5FF_FFFF` | **PLIC** (the interrupt controller) |
| `0xE600_0000` | `0xE60F_FFFF` | **the machine timer (PLMT)** |
| `0xE640_0000` | `0xE67F_FFFF` | PLIC-SWINT (software interrupts) |
| `0xE680_0000` | `0xE68F_FFFF` | debug module |
| `0xE800_0000` | `0xEFFF_FFFF` | **the extended AHB slave interface: OUR chips** (128 MB) |
| `0xF000_0000` | `0xF00F_FFFF` | APB bridge |
| `0xF010_0000` | `0xF01F_FFFF` | SMU (system management: reset vector, power) |
| `0xF020_0000` / `0xF030_0000` | | UART1 / UART2 (the AE350's own) |
| `0xF040_0000` | | PIT (timers) |
| `0xF050_0000` / `0xF060_0000` / `0xF070_0000` | | WDT / RTC / GPIO |
| `0xF0A0_0000` / `0xF0C0_0000` / `0xF0F0_0000` | | I2C / DMA / SPI |
| `0xF800_0000` | `0xFBFF_FFFF` | the extended APB slave interface |

**What this changes for us** (our provisional map, `sw/include/mirage2000.h` and `rtl/system_top.v`):
- The boot ROM at `0x8000_0000` is right: the SMU's HART0_RESET_VECTOR register (`0xF010_0050`) resets to
  `0x8000_0000` (Table 16-12, p. 168).
- **Our registers at `0xA000_0000`-`0xA004_FFFF` collide with the ILM**, and the AE350 only passes
  `0xE800_0000`-`0xEFFF_FFFF` to our logic. Our chips' registers and chip RAM have to move into that 128 MB
  window (32 MB of chip RAM fits, with room for every chip's registers).
- Chip RAM at `0x9000_0000` is inside the AE350's ROM/flash region: it moves too.

## Interrupts (chapter 4, pp. 11-13)

- Local to the CPU: **mtip** (the machine timer), **msip** (software), **nmi** (the watchdog).
- Global, through the PLIC (machine and supervisor external interrupts). PLIC sources include: 1-2 RTC,
  3 PIT, 5 SPI2, 6 I2C, 7 GPIO, 8-9 UART1-2, 10 DMA, 26-27 SMU, and **16 user-defined interrupts GP0-GP15:
  sources 4 and 11-25**. Those are the `EXT_INT[15:0]` pins of Gowin's top level: **our chips' interrupt lines**
  (Iris's VBLANK, the UART, the SD card ...).
- The PLIC is Andes' (AROS's `riscv64-sbi` already recognizes Andes' `nceplic100`). Its register layout isn't in
  this manual: the standard RISC-V PLIC layout plus Andes' additions (vectored mode). Confirmed on the board
  (2026-12-31): version 0x00030001, 31 sources, 2 targets, all of them level-triggered.
- **When our lines change matters, and no manual or timing report says so.** The CPU block samples `EXT_INT` at
  some moment of the AHB clock. A line that goes up just then confuses the PLIC: it takes the source as claimed
  though the CPU got no interrupt; nobody completes it, and it never comes again. Iris's interrupt stopped after
  4, 24 and 54 pictures. Measured (20,000 times each, in one build): flip-flops on our clock 469, 818 and 0 lost
  (it depends on the wires), on its falling edge 0, on the SDRAM's, the DDR3's and the USB's clocks 0. So `top.v`
  sends them out on the SDRAM's clock. What a handler does, and in which order, makes no difference.
- A second COMPLETE frees such a source, and does nothing to one that isn't claimed. AROS's 100 Hz tick does that
  for every source it uses (`kernel_plic.c`), so a lost one comes 10 ms late at the worst. The lab's PLIC has none of this.

## The machine timer, PLMT (chapter 15, pp. 158-160)

- `mtime` (64-bit counter) at `+0x00`, `mtimecmp` for hart 0 (64-bit) at `+0x08` (harts 1-3 at `+0x10`, `+0x18`,
  `+0x20`). Base `0xE600_0000`.
- An interrupt (mtip) while `mtime >= mtimecmp`; writing `mtimecmp` clears it. `mtimecmp` resets to all ones.
- **Its clock (`mtime_clk`) is fixed-frequency, and the manual leaves its rate to the design.** Gowin's top level
  has an `RTC_CLK` input that we supply. Its rate is ours to choose; to confirm on the board whether it also drives
  `mtime`. AROS needs the rate (`RVI_TimebaseFreq`).
- (Compare QEMU's `virt`, which AROS's port uses: CLINT `mtimecmp` at `+0x4000`, `mtime` at `+0xBFF8`. Different
  offsets: exactly what the board port changes.)

## Boot options

- The program can run from the 0x8000_0000 region as ROM, or from **flash, executed in place** ("XIP" builds:
  `BUILD_XIP`, `ae350-xip.ld`). Gowin's top level has ROM and flash variants (`riscv_ae350_flash.v`). Our boot ROM (block RAM on the
  AE350's external ROM port) stays the plan; the AE350's own SPI flash controller is an alternative to look at.
- The AE350 has **its own UARTs** (16550-style, as far as their registers go: **inference**, to check in the manual's UART chapter),
  which AROS's `riscv-virt` console already speaks. Our own UART stays; worth weighing which one is the console.

## Still unknown

The PLIC's exact register layout, the rate of `mtime_clk` and `RTC_CLK`, the SDK's `ae350.h` (in Gowin's SDK
download, not in our hands). None of these block the lab bench: we choose and model them, then check on board day.

## Board day: what the board answered (2026-12-30)

- **The caches are off after a reset** (`mcache_ctl`, CSR `0x7CA`: bit 0 instructions, bit 1 data; MUG1029 table 6-3).
  2 MB written and checked: about 2 s without, 0.1 s with. The boot ROM switches both on first of all.
- **What is cached** (tried with `sw/monitor`): the DDR3 is. The chips' window (0xE800_0000) isn't: a word read with
  the cache on, changed with it off and read again comes back new (the DDR3's comes back old). So Iris always sees
  what the CPU wrote, with no flushing.
- `fence.i` writes the data cache back and forgets the instruction cache: enough after loading code.
- **A `fence` empties the data cache** (measured 2027-01-01, `sw/boardtests/fencecost`): every `fence` with a W before the comma
  writes all changed lines back and forgets the whole cache; reading 8 KB again takes 45 µs instead of 1.3. `fence r,r` and
  `fence o,o` take 30 ns and keep it.
- **"Write back and forget" for one line (command 2, L1D_VA_WBINVAL) isn't reliable**: if other changed lines are in the same
  sets, about 1 changed line in 35 stays in the cache, still changed, and lands in memory later (`sw/boardtests/stale`). Write it
  back (1), then forget it (2): none of 64,000. Only forgetting (0) works, too.
- **The last line written back can stay in the CPU** for more than a microsecond, until something pushes it out. Without a `fence`:
  write back a line of our own after it and read that line again; then all of them have arrived (`sw/boardtests/barriercheck`).
- A command for one line costs 26-30 ns, a line that has to be written 100 ns. After a command its address register goes on by 32.
- **Atomic instructions (`amo*`, `lr`/`sc`) are a trap on the DDR3** (measured by github.com/bearice/riscv-mini, not by
  us): without the line in the data cache, brought there by a load, they never finish. AROS's RISC-V port doesn't use
  them on a single CPU; code we compile for the machine shouldn't either.

## What the real A25 does (measured on the board, 2026-12-30: `sw/cpuprobe`)

- **Unaligned loads and stores**: done by the CPU itself in the DDR3 (while `mmisc_ctl`, CSR 0x7D0, has bit 6 set,
  as it does after a reset). In our chips' window (0xE8000000 and up, **chip RAM too**) they always trap, whatever
  that bit says; an 8-byte `fld`/`fsd` needs an 8-byte address there. AROS's kernel does them in pieces
  (`arch/riscv-mirage2000/kernel/kernel_unaligned.c`).
- **An invalid rounding mode** (`frm` 5 to 7) makes every floating-point instruction that rounds an illegal one.
- **Atomic instructions** (`amo*`, seen with `amoadd.w`) on a DDR3 line that isn't in the data cache never finish:
  the CPU stops for good. On a line in the cache they work.
- After a reset: `misa` 4094312D, `marchid` 80000A25, `mimpid` 160, `mmisc_ctl` 48, `mmsc_cfg` 2007F039.

`make test-cpuprobe` compares our CPU model with these answers (`sim/test/cpuprobe_board.txt`).

**A fault of the CPU (found 2026-12-30):** a write to `fcsr`, `frm` or `fflags` of a value just loaded through a pointer
that itself was just loaded or computed (`lw a4,0(a5)`, `lw a4,256(a4)`, `fscsr a4`) writes the low bits of the *pointer*.
A `nop` or two in between don't help; any instruction that uses the value does (`mv t0,a4`, `fscsr t0`). Other CSRs, and
integers going into floating-point registers (`fcvt`, `fmv`), are fine. AROS's task switch did exactly this: tasks came
back with an invalid rounding mode, and the next `fmul.d` was an "illegal instruction".

## How fast memory is (board day 2, `sw/drawbench`)

Plain loops over 128 KB (four times the data cache), with AROS's true-colour screen on (960x540, 32 bits):

| | MB/s | |
|---|---|---|
| chip RAM, fill | 16 | 26 with the picture off: Iris reads the same memory |
| chip RAM, read | 8 | never cached; `fld` is slower than two `lw` |
| chip RAM to chip RAM (scrolling) | 4 | |
| DDR3, read | 17 | 15 with `DDR_CLK` at 50 MHz, as we first had it |
| DDR3 to DDR3 | 7 | 6 |

- **A miss in the data cache costs 1.8 us** (a line of 32 bytes; ~1,400 clocks of the core). `DDR_CLK` from 50 to
  100 MHz took off only 0.34: about 34 of its clocks a line. The other ~1.4 us don't depend on it: they're
  behind it, in Gowin's bridge and DDR3 controller (`AE350_EMB_DDR3_EN`). Everything AROS does pays this.
- The other way in: `AE350_EXT_D_MEM_EN` gives the CPU's own memory bus (64 bits, AHB with bursts, on `DDR_CLK`) to
  our logic. That's what we use now: `boards/tang_console/l2cache.v`, 256 KB of cache in block RAM, straight on
  Gowin's DDR3 controller and on its clock (100 MHz), instead of the bridge:

  | MB/s | Gowin's bridge | in our cache (128 KB) | past it (1 MB) |
  |---|---|---|---|
  | DDR3, read | 17 | 168 | 98 |
  | DDR3, fill | 13 | 145 | 83 |
  | DDR3 to DDR3 | 7 | 79 | 43 |

- **No help from the CPU's own switches** (2026-12-31, tried one by one from AROS): `mcache_ctl` (0x7CA) keeps bits 0 and
  1 only. Fetching data or code ahead (bits 10, 9), "wanted word first" (12, 11) and "write around" (14:13) read back as 0
  and change nothing. With the desktop on: a line from our cache takes ~22 clocks of the 100 MHz bus (32 bytes, ~145 MB/s),
  one from the DDR3 ~57 (a far word: 457 clocks of the core). So what can be won is in `l2cache.v` and its clock.
- **So `l2cache.v` fetches ahead** (2026-12-31): after two reads in a row the next line comes in the background, into one of
  four buffers the CPU is served from directly. On the board, with the desktop on (MB/s):

  | | 1 MB: read | fill | copy | 64 KB: read | fill | copy | a far word |
  |---|---|---|---|---|---|---|---|
  | before | 87 | 76 | 39 | 145 | 141 | 75 | 457 clocks |
  | fetching ahead | 128 | 96 | 76 | 171 | 158 | 85 | 450 |

  `make test-l2` models this road ("as on the board": 14 clocks between two requests, the DDR3 after 35) and had said 128 / 109 / 68.
  Not done: writing a line without reading it first. The CPU's own cache reads a line before it writes to it, so our cache has
  the line already.
- An atomic instruction on a line that isn't in the CPU's own cache still stops the CPU with our bridge in place of
  Gowin's: it's not the memory's doing.
- With the CPU filling chip RAM as fast as it can, Iris at 32 bits missed ~500 lines in the test (none at 16 bits).
- **A screen in main memory** (Iris's `BASE` bit 31; `rtl/mira/scan.v`, through a port of `l2cache.v`): no missed lines
  under the same load, chip RAM as fast as with the picture off (26 / 12 / 7 MB/s), and the DDR3 only ~9 % slower
  for the CPU.
- Iris sees the memory, not the CPU's data cache: what was drawn has to be written back first. The A25 does it with two
  CSRs, `mcctlbeginaddr` (0x7CB: an address) and `mcctlcommand` (0x7CC: 1 = write this line back, 7 = write everything
  back); both checked on the board (`sw/drawbench`: 512 of 512 lines arrive, 0 without). 16 KB just written: 42 us either
  way; all of the cache with nothing changed: 2 us. The lab's CPU model has such a cache too, so a forgotten write-back
  shows as wrong pixels there.
