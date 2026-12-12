/* ============================================================================
 * Mirage 2000 — Kickstart 0.1 (sw/kickstart/kickstart.c)
 * ============================================================================
 * Kickstart is the operating system's core, loaded by the boot ROM from the
 * flash or the SD card (Phase 2). For now it is only the beginning: it switches
 * Iris on with a console screen (Phase 3: everything printed goes to the screen
 * and the serial port), says where it came from, checks the machine (the
 * Phase 1 program, moved here) and echoes what you type. The kernel (Exec: tasks, memory, messages) grows here
 * from Phase 4, or comes from AROS (the OS track).
 * ============================================================================ */
#include <stdint.h>

#include "console.h"
#include "mirage2000.h"
#include "screen.h"

/* A double with `decimals` digits after the point (no printf: just the FPU). */
static void put_fixed(double v, int decimals) {
    if (v < 0) { con_putc('-'); v = -v; }
    const uint32_t whole = (uint32_t)v;           /* fcvt.wu.d */
    con_dec(whole);
    con_putc('.');
    double frac = v - (double)whole;
    for (int i = 0; i < decimals; ++i) {
        frac *= 10.0;
        const int d = (int)frac;
        con_putc((char)('0' + d));
        frac -= d;
    }
}

static uint32_t read_misa(void) {
    uint32_t v;
    __asm__ volatile ("csrr %0, misa" : "=r"(v));
    return v;
}

/* A small test of the DDR3, below Kickstart: write a pattern, read it back. */
static int memory_ok(void) {
    volatile uint32_t *p = (volatile uint32_t *)0x00200000u;   /* 2 MB in */
    for (uint32_t i = 0; i < 1024; ++i) p[i] = i * 0x9E3779B9u;
    for (uint32_t i = 0; i < 1024; ++i)
        if (p[i] != i * 0x9E3779B9u) return 0;
    return 1;
}

void kickstart_main(uint32_t boot_source) {
    screen_init("Mirage 2000   Kickstart " KICK_VERSION_STRING "   512 KB chip RAM   128 MB fast RAM");
    con_echo = screen_putc;                       /* from now on, everything printed shows on the screen too */

    con_puts("\nHello from the Mirage 2000!\n");
    con_puts("Kickstart " KICK_VERSION_STRING ", booted from ");
    con_puts(boot_source == BOOT_FROM_SD ? "the SD card" : boot_source == BOOT_FROM_FLASH ? "the flash" : "?");
    con_puts("\n\n");

    /* The CPU: misa lists the instruction set's extensions, one bit per letter. */
    const uint32_t misa = read_misa();
    con_puts("CPU      : RV32");
    for (int b = 0; b < 26; ++b)
        if (misa & (1u << b)) con_putc((char)('A' + b));
    con_puts("\n");

    /* The system controller: is this really a Mirage 2000? */
    const uint32_t id = SYS_ID;
    con_puts("Machine  : 0x");
    con_hex(id, 8);
    con_puts(id == SYS_ID_VALUE ? " (M2K0: a Mirage 2000)\n" : " (unknown!)\n");
    con_puts("Built by : ");
    con_puts(SYS_BUILD == 0 ? "the lab bench\n" : "the board\n");
    con_puts("Clock    : ");
    con_dec(SYS_CLOCK);
    con_puts(" Hz\n");
    /* The FPU: a square root in double precision (fsqrt.d). `volatile`, so the
     * compiler can't work it out in advance. */
    volatile double two = 2.0;
    con_puts("FPU      : sqrt(2) = ");
    put_fixed(__builtin_sqrt(two), 8);
    con_puts(" (double precision)\n");
    con_puts("Memory   : ");
    con_puts(memory_ok() ? "4 KB of DDR3 tested: OK\n" : "DDR3 test FAILED\n");

    con_puts("\nType something: it comes back (the LEDs show each byte).\n> ");
    for (;;) {
        const int c = con_getc();
        if (c < 0) continue;
        SYS_LEDS = (uint8_t)c;
        if (c == '\r') con_puts("\n> ");
        else if (c == 8 || c == 127) con_puts("\b \b");     /* backspace: back, blank, back */
        else con_putc((char)c);
    }
}
