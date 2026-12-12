# Lesson 4 — Interrupts, a mouse pointer, and AROS boots

*Day 3 of the Mirage 2000 (2026-12-12). The machine moves to the A25's real memory map, learns interrupts, gets a
hardware mouse pointer, and then runs the first piece of its real operating system: AROS's kernel, booted by our
boot ROM like any Kickstart.*

![Kickstart 0.3: an uptime clock from the timer interrupt, the interrupt report, and Iris's hardware cursor](img/phase-04-pointer.png)

## 1. The real memory map

On Day 2 we downloaded Gowin's AE350 manual, the documentation for the system around the A25. Its memory map
(Table 3-1, our notes in [docs/ae350-notes.md](../ae350-notes.md)) showed that the A25 only passes two address
ranges to our logic:
- **`0x8000_0000`–`0x8FFF_FFFF`**, its ROM region. The CPU starts there, at our boot ROM.
- **`0xE800_0000`–`0xEFFF_FFFF`**, its "extended AHB slave" window, 128 MB for our chips.

Our guesses at `0x9000_0000` and `0xA000_0000` landed on the A25's own local memories. So everything moved:
**chip RAM to `0xE800_0000`** (32 MB reserved for the SDRAM), **each chip's registers to `0xEF00_0000` + 64 KB**
(system controller, UART, flash, SD card, Iris), with every register offset unchanged. The CPU model now sends
exactly those two windows to our pins (`A25::OnOurPins`). Everything else belongs to the AE350 itself.

## 2. Interrupts: the CPU stops asking

Until now every program **polled**: "is there a byte? is there a byte?". An operating system can't work that way.
It needs to be *told* when something happens, so it can run other tasks meanwhile. That's an **interrupt**: a wire
that makes the CPU drop what it's doing, jump to a handler, and come back.

The AE350 has two parts for this, both inside it, so both live in our CPU model (`sim/common/a25.cpp`), not in our
Verilog:

**The machine timer (PLMT, `0xE600_0000`).** `mtime` is a 64-bit counter that counts at a fixed rate: we chose
**10 MHz** (the board's 50 MHz crystal divided by 5, and the rate AROS's QEMU port uses). `mtimecmp` holds a time; while
`mtime >= mtimecmp`, the timer interrupt is on. A handler that wants 100 ticks a second adds 100,000 to
`mtimecmp` each time, which also switches the interrupt off until then.

**The interrupt controller (PLIC, `0xE400_0000`).** The CPU has only one "external interrupt" input, but there are
many devices. The PLIC sits between them:

```text
 Iris (VBLANK) ── EXT_INT[0] ──▶ source 4  ─┐                        ┌─ priority > threshold?
 the UART      ── EXT_INT[1] ──▶ source 11 ─┼─ pending? enabled? ────┤
 (14 more lines: sources 12-25)            ─┘                        └─▶ the CPU's external interrupt
```

Each source has a **priority** (0 = never), an **enable** bit and a **pending** bit. When the CPU takes the external
interrupt, its handler reads **CLAIM**: the PLIC answers with the highest-priority pending source and marks it
"in service". The handler deals with it, then writes the number back (**COMPLETE**), and that source may interrupt
again. The layout is the standard RISC-V PLIC, the one AROS's own driver programs.

**Our chips' side** is one new register each: **IRQEN**. A chip's interrupt line is on while any STATUS bit enabled
in IRQEN is 1. Iris raises its line on VBLANK; the UART on "a byte is waiting" (or Ctrl-C). The handler clears the
cause (reads the bytes, clears VBLANK), the line drops, and the handler writes COMPLETE.

**Kickstart 0.3** uses all of it (`sw/kickstart/irq.c`):
- a trap handler (GCC's `interrupt("machine")` attribute saves the registers and returns with `mret`)
- the 100 Hz tick
- VBLANK
- serial input into a ring buffer

The main loop sleeps with `wfi` until something happens. The uptime clock in the title bar counts timer ticks. The
serial test checks **10 ticks and about 6 VBLANKs in 0.1 s, and zero exceptions** among the hundreds of
interrupts.

## 3. A mouse pointer: Iris's hardware cursor

AROS asks a display driver for a mouse pointer with `SetCursorShape`, `SetCursorPos` and `SetCursorVisible`, in one
of two kinds. "3 plus 1" is the Amiga's own: 2 bits a pixel, colour 0 transparent, three colours. "Direct colour"
is a true-colour image. Iris v1 has the first, a little bigger than the Amiga's:
- **32 × 32 pixels**, three 24-bit colours
- **its own whole-number scale**, so it matches a doubled desktop
- **placed anywhere** on the 1080p picture
- **drawn over everything**, the border included

Moving the pointer changes one register and never touches the screen's memory. That's why computers have hardware
pointers.

It's built like the screen: a row counter decided as each line starts, a column counter in step with the beam, and
the pointer's pixel joining the pipeline at stage 3. `make test-iris` puts a random shape over a random screen and
checks every pixel, at ×2, at ×1 running off the screen's edges, and switched off.

## 4. Building AROS (study step A)

AROS builds its **own cross-compiler**: GCC 16.2 and binutils 2.47 patched for AROS. That took **11 minutes** on
16 cores. Then the `virt-riscv` kernel took 24 seconds. Three things weren't obvious:
- **configure picked the wrong Python.** It found the version-fox Python, which doesn't have the `mako` library apt
  installed. `PYTHON=/usr/bin/python3` points it at the system one.
- **`--with-aros-toolchain=yes` means "use a toolchain that's already built".** Without it, configure builds one.
- **QEMU 8.2 fooled AROS's vector-unit probe.** AROS writes `mstatus.VS` and reads it back to see whether the CPU
  has a vector unit. QEMU's default 32-bit CPU lets the bits stick without having one, so AROS read a vector
  register and crashed. `-cpu rv32,v=true` works around it. **Our CPU model does it right**: `VS` isn't writable,
  so it reads back 0, as on a CPU without vectors.

In QEMU, AROS's `virt` port ran Exec, allocated memory, opened a library, and passed its five kernel self-tests.

## 5. The board port (study step C)

`arch/riscv-mirage2000` in our AROS fork is `riscv-virt` with its board parts swapped. The kernel core
(`riscv-native`: traps, context switches, the scheduler) is reused untouched.

| QEMU's virt | the Mirage 2000 |
|---|---|
| QEMU jumps in, `a0` = the hart | our boot ROM calls it, `a0` = the boot source |
| CLINT timer, `rdtime` | the AE350's PLMT, through AROS's `RVI_ReadTime` hook (the A25 has no `time` register) |
| a 16550 serial chip | our UART |
| RAM at `0x8000_0000` | fast RAM from `0x1000` up to Kickstart at `0x0780_0000` |
| test results through QEMU's exit device | printed, then halt |

To boot it like any Kickstart, `sw/tools/elf2kick.py` wraps AROS's `core.elf` in our 32-byte KICK header with the
Amiga checksum. One surprise: AROS's code asks for 64-byte alignment, so the linker started it at `0x0780_0040`, not
right after the header. The tool now puts the header at `0x0780_0000` and fills the gap with zeros, whatever the
alignment.

## 6. AROS boots

```text
Mirage 2000 boot ROM 0.2
  Kickstart 51.0 from the flash: 145,428 bytes at 0x07800000, checksum OK
Starting Kickstart at 0x07800040...

AROS/riscv mirage2000-riscv (the Mirage 2000: A25, M-mode, no MMU)
booted:    from the flash by the Mirage 2000 boot ROM
exec:      ThisTask = Exec Bootstrap Task
exec:      AvailMem(MEMF_ANY) = 122737 KiB free
[testsched] PASS - signal received, context switching works
[testfpu] PASS - FPU state preserved across switches
[testdisable] PASS - Disable() masks the tick
[testcache] PASS - CacheClearU/E make stores runnable
[testpreempt] PASS - the tick preempts busy tasks
[mirage2000] PASS
```

The scheduler switches tasks on our CPU model. The FPU keeps each task's numbers. Our timer pre-empts busy tasks
at 100 Hz. **The OS track's trial port is done: AROS it is.** The fallback, writing our own kernel, won't be needed.

## 7. DOS and a shell (study step D)

Later the same day: AROS's DOS, on our serial port. No display driver and no disk yet, so DOS uses AROS's
**emergency console**, `econsole`, which turns the kernel's raw debug channel (our UART) into a DOS console,
`ECON:`. It even presents itself as a boot volume of last resort: with no disk, DOS boots from `ECON:` and runs
its shell there.

All the modules DOS needs go into the one Kickstart image, the way the classic Amiga ROM was built: DOS,
`timer.device`, the shell and its ROM commands, expansion.library and a dozen more, 371 KB in all. Four
problems on the way:
- **Missing strings.** AROS keeps its translations in git submodules, and our quick clone hadn't fetched them.
- **Modules exec couldn't find.** exec finds modules by scanning for their "romtags", and jumps from each to the
  end it names. One module's end pointed at its second romtag, which the linker had put after *all* the code, so
  the jump skipped 14 modules. Our linker script now keeps each module in one piece, as on an Amiga ROM.
- **The tick rate.** `timer.device` counts our tick, so it has to be told it's 100 Hz.
- **A bug in AROS itself.** Starting the shell begins by copying the current directory's lock (`DupLock`), and
  `econsole` didn't know that request. Twelve lines fixed it. It's committed on its own, as a fix we could offer
  back to AROS.

```text
Copyright (c) 1995-2026, The AROS Development Team.
Licensed under the AROS Public License.
1> set machine Mirage 2000
1> echo $machine is running AROS
Mirage 2000 is running AROS
```

![The lab bench running AROS: the shell's prompt in the serial terminal (the monitor shows the test pattern: AROS doesn't drive Iris yet)](img/phase-04-aros-shell.png)

The prompt arrives 0.18 s after reset. `make test-aros` types commands and checks the answers. Disk commands
(`Version`, `Dir`...) still say "object not found": they live on a disk we don't have yet.

## The numbers

- AROS's toolchain: 11 minutes, once. The Mirage 2000 kernel: about a minute to rebuild.
- The KICK images: 145,460 bytes (the kernel and its self-tests: 1.43 s of machine time) and 370,628 bytes
  (with DOS and the shell: the prompt after 0.18 s).
- `make test`: all six suites PASS. `make test-aros`: PASS.

## Try it

```sh
make run          # Kickstart 0.3: the uptime clock, the pointer, typing by interrupt
make test-aros    # AROS on the Mirage 2000 (after building it: docs/os/aros-study.md)
make run-aros     # the same in the lab bench window: watch the serial terminal
```

## What's next

AROS's drivers for our chips: Iris
(through the display-driver model, with the pointer from today), keyboard and mouse, the SD card. Together those
are the road to the first big goal: the Workbench, and a window moved with the mouse.

The first of them came the same afternoon: [Lesson 4b, AROS draws on Iris](phase-04b-aros-display.md).
