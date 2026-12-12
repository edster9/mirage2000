/* ============================================================================
 * Mirage 2000 — Kickstart's header and first instructions (sw/kickstart/start.S)
 * ============================================================================
 * The image starts with the 32-byte header the boot ROM checks
 * (struct kick_header, sw/include/mirage2000.h). Its size comes from the linker
 * script (kick.ld); the checksum word is filled in after linking, by
 * sw/tools/mkkick.py (it depends on every other byte).
 *
 * The boot ROM loaded the whole image into the DDR3, so unlike the boot ROM's
 * start there is no .data to copy: it's already where C expects it. Only .bss
 * (after the image) needs clearing. The boot ROM passes the boot source in a0.
 * ============================================================================ */
    .section .kickhdr, "a"
    .word   0x4B43494B              /* "KICK" */
    .word   KICK_VERSION            /* major << 16 | minor (from the Makefile) */
    .word   __kick_start            /* load address */
    .word   _start                  /* entry point */
    .word   __kick_size             /* bytes in the image, header included */
    .word   0                       /* checksum: mkkick.py */
    .word   0, 0                    /* reserved */

    .section .text.start
    .globl _start
_start:
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop
    la      sp, __stack_top         /* Kickstart's stack: the top of its 8 MB */

    li      t0, 1 << 13             /* the FPU on (mstatus.FS = initial) */
    csrs    mstatus, t0
    csrw    fcsr, zero

    mv      s0, a0                  /* keep the boot source safe while .bss is cleared */
    la      a1, __bss_start
    la      a2, __bss_end
1:  bgeu    a1, a2, 2f
    sw      zero, 0(a1)
    addi    a1, a1, 4
    j       1b

2:  mv      a0, s0
    call    kickstart_main          /* kickstart_main(boot source): never returns */
3:  wfi
    j       3b
