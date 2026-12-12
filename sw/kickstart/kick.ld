/* ============================================================================
 * Mirage 2000 — Kickstart's memory layout (sw/kickstart/kick.ld)
 * ============================================================================
 * Everything in the top 8 MB of the 128 MB of fast RAM (sw/include/mirage2000.h): the image
 * (header, code, constants, variables), then .bss, then the stack at the top.
 * ============================================================================ */
OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY {
    KICK (rwx) : ORIGIN = 0x07800000, LENGTH = 8M    /* = M2K_KICK_BASE */
}

SECTIONS {
    .kickhdr : {
        __kick_start = .;
        KEEP(*(.kickhdr))             /* the header: the image's first 32 bytes */
    } > KICK
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > KICK
    .rodata : { *(.rodata .rodata.* .srodata .srodata.*) } > KICK
    .data : ALIGN(4) {
        __kick_data = .;              /* from here on the image changes as Kickstart runs (its variables) */
        *(.data .data.*)
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.*)
        . = ALIGN(4);
    } > KICK
    __kick_end = .;                   /* the image ends here: what the boot ROM loads */
    __kick_size = __kick_end - __kick_start;

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.sbss .sbss.* .bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > KICK

    __stack_top = ORIGIN(KICK) + LENGTH(KICK);
}
