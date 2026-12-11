/* ============================================================================
 * Mirage 2000 — the boot program's memory layout (sw/boot/boot.ld)
 * ============================================================================
 * Code and constants in the boot ROM; variables and the stack in the DDR3.
 * (The memory map: sw/include/mirage2000.h.)
 * ============================================================================ */
OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY {
    ROM (rx)  : ORIGIN = 0x80000000, LENGTH = 16K
    RAM (rwx) : ORIGIN = 0x00000000, LENGTH = 1M     /* the first megabyte of the 512 MB of DDR3 */
}

SECTIONS {
    .text : {
        KEEP(*(.text.start))          /* _start first: the CPU begins at the ROM's first byte */
        *(.text .text.*)
    } > ROM
    .rodata : { *(.rodata .rodata.* .srodata .srodata.*) } > ROM

    .data : ALIGN(4) {
        __data_start = .;
        *(.data .data.*)
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.*)
        . = ALIGN(4);
        __data_end = .;
    } > RAM AT > ROM
    __data_load = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.sbss .sbss.* .bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM

    __stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
