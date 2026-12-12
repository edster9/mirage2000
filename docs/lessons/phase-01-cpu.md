# Lesson 1 — The CPU on a bus

*Phase 1 of the Mirage 2000 (2026-12-11, Day 2). A RISC-V CPU joins the machine: it starts at our boot ROM, runs a
C program compiled with the new RISC-V GCC, and talks to us through our own serial port. Every byte crosses the
CPU's AHB port, clock by clock, as it will on the real board.*

> **Addresses moved on Day 3.** This lesson quotes the addresses we guessed at the time (chips at `0xA00x_0000`,
> chip RAM at `0x9000_0000`). Gowin's AE350 manual showed the A25 only passes `0x8000_0000`-`0x8FFF_FFFF` (the
> boot ROM) and `0xE800_0000`-`0xEFFF_FFFF` to our logic, so every chip moved: the system controller to
> `0xEF00_0000`, the UART `0xEF01_0000`, the flash `0xEF02_0000`, the SD card `0xEF03_0000`, Iris `0xEF04_0000`,
> chip RAM `0xE800_0000` (each chip's own register offsets unchanged). [docs/ae350-notes.md](../ae350-notes.md)

![The lab bench after power-on: the terminal shows what the C program found](img/phase-01-lab-bench.png)

## 1. The idea: a CPU we can't simulate

Day 1 chose the A25 inside the FPGA as the CPU. It's a **hard block**: real transistors built into the chip, not
logic we write. Gowin's files for it (in Gowin EDA, `ipcore/RiscV_AE350_SOC`) are encrypted, so there's no Verilog
of it to simulate. What those files *do* show is how it connects to the rest of the FPGA:

- an **AHB port** where the CPU reaches our chips (it's the master, we're the slave), 32 bits wide
- 16 interrupt lines from our chips into the CPU
- its own DDR3 controller, its own memory behind it

So the lab bench gets a **stand-in**: a C++ model of the A25 that drives exactly those pins. On the board, the real
A25 will drive them instead, and nothing in `rtl/` changes:

```text
┌─────────── the lab bench: A25 stand-in (sim/common/a25.cpp) ───────────┐
│  Rv32: the CPU (rv32.cpp)     DDR3: 512 MB at 0x0000_0000 (its own)    │
│  an instruction cache for code it fetches over AHB                     │
└───────────────────────────── ahb_* pins ───────────────────────────────┘
┌──────────────────── system_top.v (our Verilog) ─────────────────────────┐
│  ahb_slave ──▶ register bus ──▶ decoder ──▶ boot ROM   (0x8000_0000)    │
│                                          ├─▶ sysctl     (0xA000_0000)   │
│                                          └─▶ UART       (0xA001_0000) ──┼── uart pins ── terminal
└─────────────────────────────────────────────────────────────────────────┘
```

The pin boundary still holds: the stand-in is lab equipment clipped onto `system_top`'s pins, like the monitor and
the serial adapter.

## 2. AHB in one page

AHB is ARM's on-chip bus, and the A25 speaks it. A transfer has two phases:

```text
clock edge:      E0             E1          E2          E3          E4
address phase    HADDR, HWRITE, HSIZE
data phase                      HWDATA (a write's data) ......... HREADYOUT=1: done
```

At E0 the slave takes the address. From then on it holds **HREADYOUT** low ("wait") until its answer is ready; the
transfer ends at the first edge where HREADYOUT is high, and a read's **HRDATA** is taken there. A write's data
arrives one clock *after* its address, which is why our bridge asks the chip in the data phase, not at E0.

`rtl/bus/ahb_slave.v` turns each transfer into one request on **our own register bus**: `req` for one clock, an
address, `we`, the data with byte strobes (`wstrb`: which of the 4 bytes count), and a `ready` the chip raises when
it's done. Every chip of the Mirage 2000 will use this simple bus; only the bridge speaks AHB. A transfer takes **5
clocks of 74.25 MHz, 67 ns** (measured by `make test-bus`; since the move to 1080p in Phase 0b: 5 clocks of
148.5 MHz, 34 ns).

## 3. The memory map (provisional)

| Address | What |
|---|---|
| `0x0000_0000` - `0x1FFF_FFFF` | **DDR3**, 512 MB: the CPU's own memory, behind its own controller (never on our pins) |
| `0x8000_0000` - `0x8000_3FFF` | **boot ROM**, 16 KB of block RAM: the CPU starts here |
| `0xA000_0000` | **system controller**: ID "M2K0", BUILD, CLOCK, SWITCHES, LEDS, SCRATCH |
| `0xA001_0000` | **serial port**: DATA, STATUS, DIVISOR |

One file holds it for the software (`sw/include/mirage2000.h`). It's provisional: the A25's own map (where Gowin puts
its DDR3, its timer and interrupt controller, where it starts after reset) is in documents we haven't read yet.

Every register can be read back, as decided on Day 1. An address with no chip still answers (reads 0), so a wrong
pointer can never hang the CPU.

## 4. The first program

`sw/boot/` is what the CPU runs from the boot ROM:

- **`start.S`**, the very first instructions. C can't run yet: it needs a stack pointer, its variables' starting
  values copied from the ROM into RAM (`.data`), and its zeroed variables cleared (`.bss`). Then it calls `main`.
- **`boot.ld`**, the linker script: code and constants in the ROM at `0x8000_0000`; variables and the stack in the
  first megabyte of DDR3.
- **`boot.c`**: prints "Hello from the Mirage 2000!", reads `misa` (the CSR that lists the instruction set's
  extensions, one bit per letter: RV32**ACIMSU**), reads the system controller's ID, build and clock over the bus,
  tests 4 KB of DDR3, then echoes whatever you type and shows each byte on the LEDs.

`make sw` builds it with GCC 15.2 (`-march=rv32imac`, 981 bytes) and turns it into one hex word per line for the boot
ROM's `$readmemh`. The ROM reads that file when the model starts, so a new program needs no new Verilog build.

## 5. The CPU model

`sim/common/rv32.cpp` runs RISC-V one instruction at a time: **RV32I** (the base), **M** (multiply and divide), **A**
(atomics), **C** (compressed: common instructions in 16 bits instead of 32), the **CSRs**, and the privileged spec
with machine, supervisor and user modes, traps and interrupts. A compressed instruction is turned into its 32-bit
twin and run as that (the disassembler shows it the same way, with a `c.` in front). Floating point comes in Phase 1b.

The interesting part is how a C++ CPU waits for a Verilog bus. The model never knows where memory is: it asks an
`Rv32Bus`. For the DDR3, the answer comes at once. For our chips, the A25 stand-in starts an AHB transfer and answers
**"not yet"**. The instruction is then abandoned *without changing anything*, and run again once the transfer is
done. The stand-in remembers each answer of the current instruction, so the second run gets the byte, and every
transfer happens exactly once, even for an atomic instruction that reads and then writes.

Code fetched over AHB goes through a small **instruction cache**: the real A25 has a 32 KB one. A store to a cached
word, or a `fence.i`, throws the stale copy away.

Time: the A25 runs at 800 MHz (Sipeed's figure), our chips at 74.25, so the model gets **10.77 CPU cycles per clock**
of ours (5.39 since Phase 0b's 148.5 MHz). An instruction from the DDR3 costs one cycle (the real caches would hide most of the DDR3's delay); an access
to our chips costs a real AHB transfer.

## 6. Testing the CPU: the official test suite

The Mirage 64 proved its 6502 with Klaus Dormann's test. The RISC-V equivalent is **riscv-tests**, the suite RISC-V
itself maintains (`third_party/riscv-tests`). Each test is a small program that checks one instruction, case by case,
and reports through a memory location called `tohost`. `make test-isa` builds 78 of them with our GCC and runs them on
the model:

```text
rv32ui  the base instructions (43)     rv32um  multiply and divide (8)
rv32ua  atomics (10)                   rv32uc  compressed (1)
rv32mi  machine mode: CSRs, traps, illegal instructions, misaligned accesses, counters (16)
ISA tests: 78 passed, 0 failed: PASS
```

All 78 passed on the first run. That deserved suspicion, so the model was broken on purpose (SUB computing a + b):
the SUB test failed, the others passed. The suite really does check what it says.

## 7. A bug: "Hi!" came back as "HH!"

The first run of `make test-serial` printed the whole greeting, then typed "Hi!" and heard back **"HH!"**. The LEDs
showed the right last byte, so the bytes had arrived: the second one was being *read* wrong.

The cause was inside the UART's receive FIFO. Its output register shows the front byte **one clock after** the byte
arrives (and the next byte one clock after one is taken). A read landing on exactly that clock got the *previous*
byte, while removing the new one. The Mirage 64's 6502 could never read twice that quickly; the RISC-V, polling in a
tight loop, could.

The fix (`rtl/io/uart.v`, `rx_avail`): a byte counts as waiting only from the clock after the FIFO stopped being
empty, and not in the clock right after a byte was taken. `make test-serial` now also types 200 characters back to
back and checks every one comes back exactly.

## 8. The lab bench

- **Serial terminal** (the Mirage 64's): click it and type; the C program echoes.
- **RISC-V CPU**: the PC and the function it's in, the mode, all 32 registers with their calling-convention names
  (`sp`, `ra`, `a0` ...), the trap CSRs, and the code around the PC. **Click a line to set a breakpoint**; Step
  instruction, Step 100.
- **The board**: the 8 LEDs the CPU sets.

![The CPU panel, stopped at a breakpoint on main](img/phase-01-cpu-panel.png)

## 9. Speed

`make bench`: **17.0 MHz simulated (23% of real time, 13.8 pictures a second)**, the CPU at **6.8 million
instructions a second**. The echo loop spends nearly all its time asking the UART "anything there?" over AHB, and
every question is a real 5-clock transfer. Code that stays in the DDR3 will run faster. Simulation speed isn't a goal
this time; if it ever matters, the CPU can be allowed to run ahead of the chips while it isn't touching them.

## Try it

```sh
source ~/projects/electronics/env.sh
make run            # the terminal greets you; click it and type. Try the CPU panel: pause, step, breakpoints
make test           # test-isa, test-bus, test-video, test-serial: PASS
make sw             # rebuild the boot program (build/sw/boot.lst: the listing)
```

## What's next

**Phase 1b**: floating point (F and D) in the model, checked by riscv-tests' `rv32uf` and `rv32ud`, and the software
switches to the A25's full instruction set (`rv32imafdc`). Then **Phase 2**: the real boot, with the flash, the SD card
and a first Kickstart. And the OS track: the AROS study.
