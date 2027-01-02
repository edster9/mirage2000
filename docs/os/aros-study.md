# OS-1: The AROS study — preliminary findings

*Our AROS fork: **<https://github.com/edster9/AROS>, branch `mirage2000`** (the board port is
`arch/riscv-mirage2000`, with its own README). Locally: `~/projects/electronics/AROS` (remotes: `origin` = AROS
upstream, `fork` = ours).*

*Started 2026-12-11 (Day 2, part 2). Source studied: a shallow clone of the AROS repository
(github.com/aros-development-team/AROS, commit `46131605`, 2026-12-11) at `~/projects/electronics/AROS`, outside our
repo. Every claim below was checked in that code unless marked **(inference)**. This is the first pass; the full
study (and its plan) continues.*

## 1. The big surprise: AROS already speaks 32-bit RISC-V

When we chose AROS this morning, we believed it had no RISC-V port. The current source has six RISC-V directories
under `arch/`. One of them is almost exactly our machine:

| Directory | What it is | Lines | State |
|---|---|---|---|
| `riscv-all` | code shared by 32- and 64-bit RISC-V: context layout, `asm/csr.h`, setjmp, fenv, disassembler, FDT library | 3,908 | complete for what it is |
| `riscv-native` | the firmware-independent kernel core: `traps.S`, trap dispatch, context switch with lazy FPU, scheduler, SMP, idle. **M-mode or S-mode** by a configure switch | 3,962 | complete |
| **`riscv-virt`** | **QEMU's `virt` machine, 32-bit, kernel in M-mode, no MMU, physical addresses**, `rv32imafdc` / `ilp32d`, linked at `0x8000_0000`, polled 16550 console, CLINT timer at 100 Hz | 1,235 | **early bring-up:** kernel, exec, task and utility run; it prints `[virt] early startup complete - halting`; self-tests for the scheduler, FPU (double), Disable, cache, pre-emption |
| `riscv-esp32p4` | Espressif's ESP32-P4 board, 32-bit (RV32IMAFC, F only), M-mode, 2 cores, its own interrupt controller (CLIC) | 10,473 | exec, `timer.device` and SMP run; no DOS shell yet; no display, SD or USB drivers |
| `riscv64-all`, `riscv64-sbi` | 64-bit, S-mode under OpenSBI with an Sv39 MMU, PLIC, UEFI framebuffer | 1,851 + 16,523 | **the complete one:** its package includes DOS, the shell, Intuition, graphics, filesystems, USB; CI builds it |

`riscv-virt` matches us closely:
- **The instruction set and ABI:** AROS's default for 32-bit RISC-V is `rv32imafdc` with `ilp32d` and `-mcmodel=medany` (`configure.in:1411-1420`). That's exactly what we compile our boot ROM and Kickstart with.
- **M-mode with no MMU,** like our boot ROM and Kickstart today.
- **Linked at `0x8000_0000`,** the address our CPU starts at.

**So the "port" is a new *board*, not a new CPU.** `riscv-all` and `riscv-native` are reused unchanged. A
`riscv-mirage2000` board directory, modelled on `riscv-virt` (about 1,200 lines), provides the rest.

## 2. What a `riscv-mirage2000` board must provide

From `riscv-virt/kernel/*` and `riscv-esp32p4/kernel/kernel_native.c`:

| Piece | What it is | Our hardware |
|---|---|---|
| `startup.S`, `ldscript.lds` | mask interrupts, gp/sp, `mtvec`, FPU on, clear .bss, call `kernel_cstart` | the same steps as our Kickstart's `start.S` |
| `kernel_cstart()` | fill the `RVI_*` hooks (timebase, timer tick, read time, external IRQ), make the memory list, `krnPrepareExecBase`, `InitCode(RTF_SINGLETASK / RTF_COLDSTART)` | memory: **128 MB fast** (`MEMF_FAST`) + **chip RAM** (`MEMF_CHIP`) |
| a timer | `krnTimerInit` / `krnTimerTick` on a machine timer (mtime / mtimecmp) | the A25's **PLMT** (AE350) |
| an interrupt controller | `ictl_enable_irq` / `ictl_disable_irq`, an M-mode PLIC (port it from `riscv64-sbi/kernel/kernel_plic.c`, which already matches Andes' `nceplic100`) | the A25's **PLIC**, with our chips on its 16 `EXT_INT` lines |
| a console | `krnPutC`, `maygetchar` | **our UART** (0xA001_0000) |
| exec overrides | cache clearing (`fence.i`), `ColdReboot`, alerts | (Andes cache operations, if DMA needs them: **inference**) |
| SMP | none: one hart | leave the SMP hooks empty, as `virt` does |
| `configure.in` | a `mirage2000)` case copied from `virt)` | |

Nothing in the tree knows the A25, the AE350 or its PLMT: we'll write the timer and adapt the PLIC. **That makes
Gowin's AE350 documents (the memory map, PLIC and PLMT addresses) important now.** They have been "still to get"
since Day 2's morning.

## 3. What AROS needs from our chips (the rest of the machine)

**Graphics: a "HIDD" driver for Iris.** AROS draws through `graphics.library` → display drivers ("HIDDs", objects of
`oop.library` classes). The native Amiga chipset path (planar bitmaps, copper lists, the Amiga blitter) exists only
for `m68k-amiga`. Every other port uses drivers (RTG). A driver subclasses three classes: Gfx, Display and a
bitmap class. The base classes do every drawing operation in software, so a first driver needs very little:

- **The smallest model:** `arch/aarch64-raspi/hidd/fbgfx/` (13 files, ~1,200 lines): a plain framebuffer.
- **The best model for Iris:** `arch/m68k-amiga/hidd/sagagfx/`, the driver for the Vampire's FPGA chunky chipset,
  a close cousin of Iris. It has 4 pixel formats (**LUT8**, **RGB16**, BGR24, BGRA32), accelerated `CopyBox`, and a
  **hardware mouse cursor**.

Consequences for Iris:
- AROS's formats that match Iris: **LUT8** (our 8-bit through the palette) and **RGB16_LE** (our little-endian
  5:6:5). AROS has **no chunky format below 8 bits** (its 1/2/4-bit modes are planar), so Iris's 1/2/4-bit modes
  stay for games and bare-metal programs, and the desktop uses 8 or 16 bits. A 32-bit mode would be welcome later.
- **The mouse pointer** is a display method (`SetCursorShape/Pos/Visible`): Iris's sprites should be able to show
  one. (Without it AROS draws a software cursor.)
- **The blitter** plugs in by overriding `CopyBox`, `FillRect`, `PutTemplate` (text!), `PutPattern`, `DrawLine`.
  That's a ready-made list of what our blitter should do first.

**Input:** keyboard and mouse drivers subclass `CLID_Hidd_Kbd` / mouse and report events through a callback (the
m68k-amiga ones are ~885 lines together). A direct driver for our USB hardware (Ida) is simpler than plugging into
the Poseidon USB stack **(inference)**.

**Storage:** `rom/devs/sdcard` drives **SDHCI** controllers. It has an `AF_Bus_SPI` flag but no SPI-mode code, so we
write that part, through AROS's SPI driver class (`rom/hidds/spi`) or directly. The partition table and **FAT**
(`rom/filesys/fat`, ~9,000 lines) already exist.

## 4. Fonts (your question from this afternoon, answered from the code)

- **The ROM font:** `topaz.font`, size 8 (`rom/graphics/default_font.c`). It's AROS's own redrawn Topaz under the
  AROS licence, not Commodore's data, so we can use it freely.
- **Disk fonts:** `diskfont.library` loads Amiga bitmap fonts from `FONTS:`.
- **Outline fonts:** `freetype2.library` (`workbench/libs/freetype2`) builds FreeType 2.15 and serves it through the
  Amiga's "bullet" outline-font interface. **TrueType works on AROS.** The fonts that come with AROS need a licence
  check before we ship them: one says "personal use only".
- **The GUI toolkit** (Zune, AROS's MUI) uses fonts from its preferences, falling back to the screen font and then
  Topaz 8.

So the Mirage 2000's desktop can have Amiga bitmap fonts *and* smooth TrueType text. The VGA font in today's
placeholder Kickstart goes away when AROS arrives.

## 5. How AROS boots on other machines (and how it fits ours)

Native ports load a small **core** (kernel, exec, task: `core.elf`) plus a **package** of the other ROM modules
(`aros-bsp.pkg`: DOS, graphics, Intuition, drivers ...), built by `%make_package` (`config/make.tmpl`).
`riscv64-sbi` loads the package as an initrd; the ESP32-P4 keeps it in its own flash partition and checks its SHA-256.
The classic Amiga port links one big ROM image.

For us: **our boot path already does this job.** The core becomes a KICK image (our header, the Amiga checksum,
loaded to the top of fast RAM), and the package is either appended to it or loaded as a second file (a `BSP` file
next to `KICK` on the card, and a second region in the flash) **(to design in OS-2)**. Our boot ROM and image
format stay; what's *inside* Kickstart becomes AROS.

## 6. The build

- `configure --target=virt-riscv` (the naming is board-cpu), then `make`, driven by MetaMake (`mmakefile.src`
  files).
- AROS builds **its own cross compiler**, `riscv-aros-gcc`: **GCC 16.2 + binutils 2.47**, patched
  (`tools/crosstools/gnu/`). Our xPack GCC 15.2 builds our boot ROM, but not AROS.
- Host packages it needs (from its CI): gawk, bison, flex, netpbm, automake, cmake, meson, ninja, python3-mako,
  python3-yaml, libpng-dev, gperf, gcc-multilib, mtools, xorriso, nasm, and more. **Some need sudo: yours to
  install.**
- No build time is stated. CI allows 6 hours per stage. Expect the toolchain to take a while the first time
  **(inference)**.

## 7. The licence

The **AROS Public License 1.1** (based on the Mozilla Public License). We may fork, modify and redistribute (binaries
too). In return: keep the licence headers in every file, publish the source of our changes when we distribute
binaries, document our changes with dates, and say it's derived from AROS. Our own files (hardware, tools) can keep
their own terms ("Larger Work", §3.7). Some components are GPL or LGPL (listed in `LEGAL`). **For an open teaching
project this fits easily.** Our repo is private today; when we publish AROS binaries, the AROS source changes go
public too.

## 8. A first plan (to refine)

| Step | What | Done when |
|---|---|---|
| **A** ✔️ | Build AROS's own `virt-riscv` target on the PC (its toolchain, its build) and run it in QEMU (`qemu-system-riscv32 -M virt -bios none`) | `[virt] early startup complete` in QEMU: we can build AROS (done Day 3, self-tests PASS) |
| **B** ✔️ | Our lab bench's CPU model gets what AROS's kernel needs from the A25: the **PLMT timer** and the **PLIC** (from Gowin's AE350 documents) | interrupts work in Kickstart 0.3 (done Day 3) |
| **C** ✔️ | `arch/riscv-mirage2000`: startup, our UART, the PLMT, the PLIC, memory (128 MB fast + chip), packed as a KICK image | **Exec's first words on our serial terminal**: OS-2's goal |
| **D** ✔️ | `timer.device`, DOS, a shell on the serial port; the package (BSP) loaded by our boot ROM | a prompt from AROS's shell (done Day 3: every module linked into one image instead of a package) |
| **E** | Drivers: **Iris** (LUT8, RGB16_LE: from sagagfx/fbgfx), keyboard and mouse, SD over SPI | the Workbench on the screen, a window moved with the mouse: **the first big goal** |

A port of a *board* onto a working 32-bit RISC-V kernel is far smaller than writing an Amiga-style kernel ourselves.
**The AROS fork is confirmed as the path.** Our own kernel stays the fallback, and looks unlikely to be needed.

## Step A, done (Day 3, 2026-12-12): AROS built here, running in QEMU

```sh
mkdir -p ~/projects/electronics/aros-build/virt-riscv && cd ~/projects/electronics/aros-build/virt-riscv
PYTHON=/usr/bin/python3 ~/projects/electronics/AROS/configure --target=virt-riscv \
    --with-aros-toolchain-install=$HOME/projects/electronics/aros-toolchain
export PATH=/usr/bin:$PATH
make -j16 crosstools-toolchain     # binutils 2.47 + GCC 16.2 for AROS: 11 minutes on 16 cores
make -j16 crosstools               # its libraries: 45 s
make -j16 kernel-virt-riscv        # bin/virt-riscv/gen/rom/boot/core.elf (214 KB): 24 s
qemu-system-riscv32 -M virt -cpu rv32,v=true,vlen=128 -bios none -m 128M -nographic \
    -kernel bin/virt-riscv/gen/rom/boot/core.elf [-append "testsched testfpu testdisable testcache testpreempt"]
```

Three things that weren't obvious:
- **`PYTHON=/usr/bin/python3`**: configure found the user's version-fox Python, which lacks the `mako` library that
  apt installed into the system Python. (The build also needs the system Python first on the `PATH`.)
- **No `--with-aros-toolchain=yes`**: that option means "use a toolchain that's already built", so the first try
  skipped building one and failed checking it. Without it, configure says "build crosstools... yes".
- **QEMU 8.2's default 32-bit CPU fools AROS's vector probe.** `cpu_Init` sets `mstatus.VS` and reads it back to
  see whether there's a vector unit; QEMU lets the bits stick without having one, so AROS reads `vlenb` and traps
  (illegal instruction). `-cpu rv32,v=true,vlen=128` gives QEMU a real vector unit, and the probe answers right.
  **Our CPU model keeps `mstatus.VS` at 0** (not in its writable mask), as the A25, which has no vector unit,
  should: no workaround needed there.

The result: banner, the resident modules (kernel.resource, exec.library, utility.library, task.resource),
ExecBase, **Exec's bootstrap task, `AllocMem`, `AvailMem` (125 MB free), `OpenLibrary(utility)`**, then
`[virt] early startup complete - halting`. And the port's own kernel self-tests **all PASS**: the scheduler (a
second task runs and signals), the FPU across task switches, `Disable()` masking the tick, `CacheClearU/E` making
stored code runnable, and pre-emption by the 100 Hz tick. Those are the checks our own board port must pass next.

## Step B, done (Day 3): what AROS's kernel needs, in our CPU model

The A25 model has the AE350's machine timer (PLMT, `0xE600_0000`, 10 MHz) and interrupt controller (PLIC,
`0xE400_0000`, the standard layout AROS programs), our chips raise interrupts on `EXT_INT[0]` (Iris VBLANK) and
`EXT_INT[1]` (the UART), and Kickstart 0.3 uses them exactly as AROS will (a 100 Hz tick, claim/complete). `make
test-serial` checks 10 ticks and about 6 VBLANKs in 0.1 s, and 0 exceptions.

## Step C, done (Day 3): AROS on the Mirage 2000

`arch/riscv-mirage2000` on the `mirage2000` branch of our AROS clone (`~/projects/electronics/AROS`, committed with
the project's no-reply identity): `riscv-virt` (about 1,300 lines) adapted, every file keeping its AROS licence
header plus a "Modified for the Mirage 2000" line:

| From `riscv-virt` | For the Mirage 2000 |
|---|---|
| QEMU jumps to `0x8000_0000`, `a0` = the hart | our boot ROM calls the entry with `a0` = the boot source; the hart from `mhartid` |
| linked at `0x8000_0000` | linked after the KICK header (`0x0780_0020`; `.text`'s 64-byte alignment makes it `0x0780_0040`) |
| CLINT `mtimecmp` at `+0x4000`, `rdtime` | the AE350's PLMT (`0xE600_0000`, `mtimecmp` at `+0x8`), time through `RVI_ReadTime` (the A25 has no `time` register) |
| a 16550 at `0x1000_0000` | our UART (`0xEF01_0000`, 32-bit registers) |
| RAM `0x8000_0000` + 128 MB after the kernel | fast RAM from `0x1000` up to the image at `0x0780_0000` (122 MB free) |
| self-tests if asked on QEMU's command line, results through QEMU's exit device | self-tests by default (no command line), results printed, then halt |

`configure.in` and the generated `configure` got a `mirage2000)` case like `virt)`'s (edited by hand: the host has
Autoconf 2.71, AROS generated it with 2.72). Then:

```sh
cd ~/projects/electronics/aros-build/mirage2000-riscv
PYTHON=/usr/bin/python3 ~/projects/electronics/AROS/configure --target=mirage2000-riscv \
    --with-aros-toolchain=yes --with-aros-toolchain-install=$HOME/projects/electronics/aros-toolchain
make -j16 crosstools && make -j16 kernel-mirage2000-riscv          # (the toolchain is reused: 1-2 minutes)
cd ~/projects/electronics/mirage-2000 && make test-aros            # elf2kick.py -> KICK image -> flash -> boot
```

`sw/tools/elf2kick.py` wraps `core.elf` into a KICK image: our header at `0x0780_0000`, zeros up to the ELF's first
byte, the Amiga checksum. Our boot ROM reports "Kickstart 51.0 from the flash: 145,428 bytes, checksum OK" (51:
exec.library's version), and AROS takes over: its banner on our UART, Exec's bootstrap task, `AllocMem`,
`AvailMem` (122,737 KB free), `OpenLibrary(utility)`, and **all five kernel self-tests PASS**, the pre-emption
test included (1 s of mtime). 1.43 s of machine time in all.

## Step D, done (Day 3): DOS and a shell on our serial port

No display driver and no disk yet, so the shell uses AROS's **emergency console**, `econsole`: a DOS handler for
`ECON:` that talks through the kernel's raw debug channel (`RawPutChar`/`RawMayGetChar`), which on our board is
the UART. `econsole` declares itself a boot volume (`DosNode=ECON`, boot priority -127, and a synthetic
`ECON:AROS.boot`, the file that makes a volume "bootable"), so **with no disk, DOS boots from `ECON:`** when the
command line says `econsole`.

Instead of a separate module package, **every module is linked into the one Kickstart image** as a "kobj", the
way AROS builds the classic Amiga ROM: dos, dosboot, bootloader, expansion, timer.device, the shell and its ROM
commands, lddemon, FileSystem, misc, processor, aros, debug, oop, econsole, ram-handler (`core.elf`, 371 KB as a
KICK image). The kernel-only image stays for the self-tests (`core-tests.elf`). Four things had to be solved:

1. **The submodules.** AROS keeps translations and a few sources in git submodules; our shallow clone had none,
   and DOS's message strings live in one (`rom/dos/catalogs`). `git submodule update --init --depth 1`.
2. **Modules skipped by the romtag scan.** exec finds modules by scanning for romtags and jumps from each to the
   end it names (`rt_EndSkip`). dosboot has a second romtag ("DOSBoot cleanup") in its constants and its first
   romtag points there; with all constants placed after all code, that jump skipped every module in between
   (only 7 of 21 were found). Our linker script now keeps each module's code and constants together, as on an
   Amiga ROM.
3. **`timer.device`'s rate**: it counts exec's VBLANK, our 100 Hz tick: `SysBase->VBlankFrequency = 100`.
4. **A bug in AROS's `econsole`.** The boot shell starts with `SystemTagList()`, which first duplicates the
   current directory (`DupLock`): on `ECON:` that's an econsole lock, and econsole didn't answer
   `ACTION_COPY_DIR`, so DOS stopped with a "bootstrap" alert. A dozen lines added to econsole (committed on
   its own: a fix to offer upstream).

The result (`make test-aros`, part 2): AROS's banner and **the `1>` prompt after 0.18 s of machine time**; `echo`
runs; `set machine Mirage 2000` then `echo $machine is running AROS` prints "Mirage 2000 is running AROS";
`resident` lists the 29 commands built into the ROM shell; `fault 205` answers "object not found". Disk
commands (`Version`, `Avail`, `Dir` ...) answer "object not found" themselves: they live in `C:`, on a disk we
don't have yet.

## Step E, done (Day 3): a display driver for Iris

`irisgfx.hidd` (`arch/riscv-mirage2000/hidd/iris` in the fork, about 1,000 lines, modelled on AROS's driver for
the Vampire's SAGA chip): Iris's six whole-number-scaled modes (1920 x 1080 down to 320 x 180), each with 8-bit
(palette) and 16-bit (`RGB16_LE`) pixels; **screens allocated in chip RAM and shown in place** (`Show` only
programs Iris's `BASE`, `STRIDE`, `SIZE`, `POS`, `SCALE`; a dragged screen only moves `POS`); the mouse pointer on
Iris's hardware cursor ("3 plus 1", scaled like the screen). The Kickstart image now carries graphics, layers,
intuition, keymap, the console/input/gameport/keyboard devices, `con-handler`, the HIDD base classes, the keyboard
and mouse classes and the driver: 921 KB. Three images: `core.elf` (no command line: the real Kickstart),
`core-shell.elf` (`econsole`), `core-tests.elf`. With no disk, `core.elf` boots to DOS's boot console, a window on
the 960 x 540 screen with AROS's banner and the `1>` prompt (0.68 s after reset). The whole story, with the four
bugs found on the way: [Lesson 4b](../lessons/phase-04b-aros-display.md). What it taught about AROS:

- **One-image links need local symbols.** `input.device` and the input HIDD class share the base name `Input`;
  linked together they clash. As AROS's Amiga ROM does, every module's own symbols are localized
  (`objcopy --localize-symbols`) before the link, except exec, kernel and expansion.
- **A driver must answer `NominalDimensions`**, or a screen that asks for nothing gets 800 x 600's nearest
  mode, which for Iris is 1920 x 1080 (2 MB).
- **A driver without a hardware cursor gets its screens wrapped** (`CursorFB`, a software pointer): `Show` then
  receives the wrapper, not the driver's bitmap. Saying `SupportsHWCursor` (and driving it) avoids that.
- **MEMF_CHIP must exist.** `AllocRaster()` (used by `Text()`) asks for chip memory; with none, text is silently
  not drawn. The lowest 8 MB of fast RAM now answer MEMF_CHIP (priority -6), as on `riscv64-sbi`. **Open
  question for the SDRAM:** make MEMF_CHIP the real chip RAM (the memory our chips see), as on an Amiga.

## Step F, done (Day 3): AROS's first disk

`sdspi.device` (`arch/riscv-mirage2000/devs/sdspi`, about 400 lines): the SD card in SPI mode through our SPI
controller (the boot ROM's sequence: `CMD0`, `CMD8`, `ACMD41`, `CMD58`; `CMD9` for the size; `CMD17`/`CMD24` a
block at a time), the trackdisk commands (64-bit ones too), one unit. At start-up it offers the whole card as a DOS
node with no handler (`MakeDosNode`, `AddBootNode`): dosboot's partition scan (partition.library) then mounts the
FAT32 partition with fat-handler, both now in the Kickstart (990 KB). A volume is bootable when it has `AROS.boot`
naming the CPU (`riscv`). The card (`make aros`, `build/aros/card.img`): `mkcard` for the FAT32 layout, mtools for
the long names; AROS's userland built for our target in minutes (`workbench-c`: 132 commands; `workbench-libs`
and the classic libraries one by one: iffparse, datatypes, asl, icon, diskfont, workbench, commodities, gadtools,
the maths libraries, rexxsyslib, cybergraphics). The whole story, with the CPU-model bug it uncovered:
[Lesson 5a](../lessons/phase-05a-aros-disk.md).

- **Userland targets are separate.** `workbench-libs` builds only a few libraries; each classic one has its own
  target (`workbench-libs-iffparse` ...).
- **AROS's FAT handler shows 8.3 names in lower case** (`c`, `s`): cosmetic; long names keep their case.

## Step G, done (Day 3): the keyboard and the mouse

`idakbd.hidd` and `idamouse.hidd` (`arch/riscv-mirage2000/hidd/idakbd`, `idamouse`), adapted from AROS's drivers
for the Amiga's keyboard and mouse (`arch/m68k-amiga/hidd/keyboard`, `mouse`): both are VBLANK interrupt servers
(our kernel's 100 Hz tick raises `INTB_VERTB`) reading Ida (0xEF05_0000). The keyboard takes Ida's queued events
and turns USB codes into Amiga raw keys (the table from Poseidon's boot keyboard class), toggling Caps Lock as an
Amiga's locks; the mouse reports the difference of Ida's two counters since the last look (as the Amiga driver
does with `JOY0DAT`), and a tablet's place as an absolute event (extended events: `aoHidd_Mouse_Extended`, no
`vHidd_Mouse_Relative` flag), divided by Iris's scale. In the Kickstart with the generic keyboard and mouse
classes: 995 KB. A line typed on Ida's
keyboard runs in the boot console window; the pointer follows the mouse. [Lesson 5b](../lessons/phase-05b-ida-input.md).

**Step H (Day 4, 2026-12-13): the Workbench.** AROS's whole system built for our target (`workbench-complete`, plus
`compiler-posixc` and `compiler-stdcio`: they belong to the top-level `AROS` target, and IPrefs needs posixc) on a
card of its own (`make aros-workbench-card`, 512 MB, AROS's own Startup-Sequence). It boots to Wanderer's desktop
in 17.7 s of machine time; `make test-workbench` opens a drawer by double-click and drags its window. Two AROS
findings: Ruler.mcc (new upstream) didn't compile where `DoSuperMethod` is a macro (`AROS_SLOWSTACKMETHODS`):
fixed in our fork, a PR candidate; and AROS's theme is true-colour only while Intuition never checks, so on an
8-bit screen OpenScreen fails and Wanderer quits ("Couldn't lock screen!"): the card leaves the theme out until
Iris has 16/32-bit screens (a fallback in `int_LoadDecorator` is the other PR candidate). [Lesson 9](../lessons/phase-09-workbench.md).

## Working with the AROS tree: lessons (Day 3)

- **One toolchain directory per CPU.** AROS marks a finished toolchain with `.installflag-crosstools` in its
  install directory; a second target (64-bit) pointed at the same directory skipped building its own compiler.
  So: `~/projects/electronics/aros-toolchain` (32-bit, `riscv-aros-`) and `aros-toolchain-riscv64`.
- **Switching branches in the shared source tree means re-running `configure`** in each build directory that
  uses it: a newer `configure` makes `make` stop ("The configure script must be executed"). Check the result's
  timestamps before trusting a test: once, a "PASS" was the previous kernel.
- **Keeping up with AROS** (the standing rule): `git fetch origin master`, merge into `mirage2000`, `git submodule
  update --init --depth 1`, rebuild, `make test-aros`. The first sync (34 commits) brought `riscv-native/mmode`,
  machine-mode code shared by `virt` and us: our port now holds only its board files.
- **Pull requests:** one commit on a branch from current `master` (`econsole-copydir`), our branch carrying the
  identical content so later merges stay clean.

## Built without the A extension (2026-12-31)

An `amo*`, `lr` or `sc` on a DDR3 line that isn't in the A25's data cache never finishes: the CPU stops there. The
A25 has the A extension, but the locked transfer never gets an answer on our road to the DDR3 (seen on the board;
which part refuses it isn't known). AROS had already solved this for another chip, the RP2350: **`libriscvatomic`**, where an atomic operation is a function
that turns the interrupts off for a moment. On one core that's just as atomic.

So our target is now `rv32imfdc_zicsr_zifencei` (`configure.in`, the `mirage2000)` case), the C library's `libatomic`
is off, and the kernel links `-lriscvatomic`. Because the compiler carries its own libraries, this needs a **new
toolchain**, so a clean build in an empty directory:

```sh
env PYTHON=/usr/bin/python3 ac_cv_path_PYTHON=/usr/bin/python3 ~/projects/electronics/AROS/configure \
    --target=mirage2000-riscv --with-aros-toolchain-install=$HOME/projects/electronics/aros-toolchain
make -j16 crosstools-toolchain                                      # 17 minutes
make -j16 crosstools kernel-mirage2000-riscv kernel-mirage2000-riscv-tests workbench-complete   # 10 minutes
make -j16 compiler-posixc compiler-stdcio test-gl                   # 31 minutes in all
```

(Not `--with-aros-toolchain=yes` here: that means "it's already built".)

**No memory barriers in it.** As AROS made it, `libriscvatomic` puts a `fence` before and after every operation. On
the A25 a `fence` **writes the whole data cache back** (and empties it: found 2027-01-01, `docs/ae350-notes.md`; measured on the board: nothing to write 0 µs, one store 1.5 µs,
64 lines 18 µs), and nearly every drawing call has several, in `Forbid()` and `Permit()`. MirageMark fell from 282 to
130, single pixels from 186,000 a second to 6,000. The lab bench doesn't charge for a `fence`, so all its tests passed.
With one core and the interrupts off the barrier isn't needed, and our drivers clean the cache themselves where Bella or
Iris is about to read: our build defines `RISCVATOMIC_NO_FENCE`. MirageMark is back at 272.

**The rule from it:** after every AROS sync or compiler change, MirageMark runs **on the board** before the card gets it.

**The softpipe driver's module isn't linked again** when only the library inside it changed: delete
`AROS/Devs/Drivers/softpipe.hidd` in the build tree first, and check the new file's date.

## Still to study

- How `riscv-virt`'s and `riscv-native`'s trap and interrupt code expects the PLIC (M-mode context numbers).
- The A25's own interrupt and timer details (needs the AE350 documents), and whether it has a `time` CSR or
  everything reads the PLMT.
- The package format and loader (`kernel_elf.c` in the ESP32-P4 port, `%make_package`).
- `sagagfx` in detail, as the template for the Iris driver; what Zune and Intuition need for a 960 x 540 desktop.
- Build step A for real: the host packages, the toolchain's build time, QEMU.
- **For the software ambition** (ROADMAP: "The ambition"): Mesa and Gallium (`workbench/libs/mesa`, `gallium`,
  `workbench/hidds/gallium`, `softpipe`): what a Gallium driver for Morgana must implement; Zune (MUI) and ARexx
  on RISC-V (which of them the 32-bit ports already build); where RayStorm's source lives and what it needs.
