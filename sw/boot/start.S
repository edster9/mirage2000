/* ============================================================================
 * Mirage 2000 — the very first instructions (sw/boot/start.S)
 * ============================================================================
 * After reset the CPU starts at the boot ROM's first byte (0x8000_0000). C
 * can't run yet: it needs a stack, its variables' starting values copied out of
 * the ROM (.data), and its zero-initialized variables cleared (.bss). This is the
 * part every C program has, usually hidden in the compiler's "crt0".
 * The addresses come from the linker script (boot.ld).
 * ============================================================================ */
    .section .text.start
    .globl _start
_start:
    /* The caches on, instructions' (bit 0) and data's (bit 1): 32 KB each, and off after a reset.
     * Without them the 800 MHz core waits for the DDR3 at every instruction (board day: 20 times
     * slower). Only the DDR3 is cached; our chips' addresses (0xE800_0000 and up) never are.
     * (0x7CA: Andes' own register, mcache_ctl.) */
    csrsi   0x7CA, 3

    /* The global pointer: the linker uses it to reach small variables with one
     * instruction. (.option norelax: this instruction must not use gp itself.) */
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop

    la      sp, __stack_top         /* the stack grows down from the top of its area */

    /* Switch the FPU on: mstatus.FS from "off" (any FP instruction is illegal) to
     * "initial". The compiler may use FP registers anywhere in C code now. */
    li      t0, 1 << 13
    csrs    mstatus, t0
    csrw    fcsr, zero              /* round to nearest, no exceptions yet */

    /* Copy .data from the ROM (its load address) to the RAM (where C expects it). */
    la      a0, __data_load
    la      a1, __data_start
    la      a2, __data_end
1:  bgeu    a1, a2, 2f
    lw      t0, 0(a0)
    sw      t0, 0(a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    j       1b

    /* Zero .bss. */
2:  la      a1, __bss_start
    la      a2, __bss_end
3:  bgeu    a1, a2, 4f
    sw      zero, 0(a1)
    addi    a1, a1, 4
    j       3b

4:  call    main

    /* main() returned: nothing else to do. Sleep, forever. */
5:  wfi
    j       5b
