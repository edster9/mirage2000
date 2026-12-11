# Lesson 1b — Floating point

*Phase 1b of the Mirage 2000 (2026-12-11, Day 2). The CPU model gets the A25's floating-point unit: the F
(single precision) and D (double precision) extensions. The software now uses the A25's whole instruction set,
RV32IMAFDC.*

![The boot program now reports RV32ACDFIMSU and works out a square root](img/phase-01b-lab-bench.png)

## 1. What F and D add

- **32 new registers**, `f0` to `f31` (named `ft0`, `fs0`, `fa0` ... by the calling convention), 64 bits each.
- **Arithmetic**: add, subtract, multiply, divide, square root, and **fused multiply-add** (`a * b + c` rounded once,
  not twice: what 3D maths and signal processing want).
- **Conversions** between floats, doubles and integers; **comparisons**; **fclass** (what kind of number is this?);
  sign tricks (`fneg`, `fabs` are `fsgnj` instructions in disguise); moves between the integer and FP registers.
- **fcsr**, a CSR with the **rounding mode** (to nearest, toward zero, down, up, nearest-ties-away) and five
  **exception flags** that collect what happened: NV invalid (0 x infinity, square root of -1), DZ divide by zero, OF
  overflow, UF underflow, NX inexact (the result had to be rounded).
- **mstatus.FS**, the FPU's on/off switch and "dirty" bit: 0 off (every FP instruction is illegal), then initial,
  clean, dirty. An operating system leaves it off for programs that don't use floating point, and saves the 32 FP
  registers on a task switch only when they're dirty: half the work for the rest. The boot code switches it on
  before C runs (`sw/boot/start.S`).

## 2. How the model does it: the PC's FPU, with RISC-V's rules

Floating point follows one standard, IEEE 754, and so does the PC's own FPU, down to *when* it flags an underflow. So
`sim/common/rv32_fp.cpp` lets the PC do the arithmetic: it sets the rounding mode the instruction asks for, runs the
operation, and reads back which of the five flags the PC's FPU raised. The file is compiled with `-frounding-math`,
so the compiler keeps every operation exactly where it's written, between setting the mode and reading the flags.

Where RISC-V and x86 disagree, the model follows RISC-V by hand:

| Case | x86 | RISC-V (what the model does) |
|---|---|---|
| A result that is NaN ("not a number") | passes the input NaN's bits on | always **the canonical NaN** (`0x7FC00000`) |
| Float to integer, out of range or NaN | `0x80000000` for everything | **saturates**: the largest or smallest integer; NaN counts as largest |
| `fmin` / `fmax` with one NaN | depends on the operand order | **the number wins**; and -0 is smaller than +0 |
| Comparisons | | `flt`/`fle` flag *any* NaN as invalid; `feq` only a signaling one |
| A single in a 64-bit register | | **NaN-boxed**: the upper half all ones; a badly boxed value reads as NaN |

## 3. The tests

riscv-tests has 11 single-precision tests (`rv32uf`) and 10 double-precision ones (`rv32ud`): every operation,
including the corner cases (signaling NaNs, the boundaries of every conversion, all the rounding modes the tests use,
denormal numbers). **All 21 passed**; with the earlier 78, `make test-isa` now runs **99 of 99**.

As in Phase 1, the model was broken on purpose to check the tests can fail: NaNs not made canonical, and an
overflowing conversion returning the wrong end. Three tests failed (`fadd`, `fdiv`, `fcvt_w`), as they should.

One test that had passed before failed at first: `rv32mi/csr`, case 13. It checks that an FP store does nothing while
mstatus.FS is off, but only if the test itself was built *with* F; built without it, it deliberately fails on any CPU
that has F. The Makefile hadn't rebuilt the test programs after the compiler flags changed. Now they depend on the
Makefile, so a flag change rebuilds them.

The one rounding mode with no x86 twin, "nearest, ties away from zero" (`rmm`), is run as nearest-even: they differ
only on an exact tie, and neither the tests nor GCC's code use it.

## 4. The software on the whole instruction set

The boot program is now built with `-march=rv32imafdc -mabi=ilp32d`: the A25's full instruction set, and the calling
convention that passes `float` and `double` in FP registers. It prints a new line, worked out by the FPU:

```text
FPU      : sqrt(2) = 1.41421356 (double precision)
```

The square root is one `fsqrt.d` instruction (with `-fno-math-errno`: no C library here to report errors); the
digits come from `fmul.d`, `fsub.d` and `fcvt.wu.d`. The disassembler knows the FP instructions now (checked against
GCC's own `objdump` on the boot program), and the CPU panel has a folding **Floating point** section with `f0`-`f31`,
the FPU's state and fcsr.

## Try it

```sh
make test-isa      # 99 of 99, the FP suites included
make run           # the terminal's FPU line; in the CPU panel, open "Floating point"
```
