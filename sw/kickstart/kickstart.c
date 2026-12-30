/* ============================================================================
 * Mirage 2000 — Kickstart 0.1 (sw/kickstart/kickstart.c)
 * ============================================================================
 * Kickstart is the operating system's core, loaded by the boot ROM from the
 * flash or the SD card (Phase 2). For now it is a PLACEHOLDER for the real one
 * (AROS, the OS track): it switches Iris on with a console screen (Phase 3:
 * everything printed goes to the screen and the serial port), says where it
 * came from, checks the machine (the Phase 1 program, moved here), turns on
 * interrupts (Day 3: the timer, Iris's VBLANK and the UART, the way AROS will
 * use them), and echoes what you type, with an uptime clock in the title bar. The kernel (Exec: tasks, memory, messages) grows here
 * from Phase 4, or comes from AROS (the OS track).
 * ============================================================================ */
#include <stdint.h>

#include "console.h"
#include "mirage2000.h"
#include "irq.h"
#include "screen.h"

#define W_MID 480                                 /* the middle of the 960 x 540 screen */
#define H_MID 270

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
    screen_pointer(W_MID, H_MID);                 /* the mouse pointer (no mouse yet: Ida, later) */

    con_puts("\nHello from the Mirage 2000!\n");
    con_puts("Kickstart " KICK_VERSION_STRING ", booted from ");
    con_puts(boot_source == BOOT_FROM_SD ? "the SD card" : boot_source == BOOT_FROM_FLASH ? "the flash" : boot_source == BOOT_FROM_SERIAL ? "the serial port" : "?");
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

    /* Interrupts on. Then a tenth of a second by the timer: how many ticks and
     * pictures arrived in it (10 and about 6 if all is well). */
    irq_init();
    const uint32_t v0 = irq_vblanks;
    while (irq_ticks < TICK_HZ / 10) __asm__ volatile ("wfi");
    con_puts("Interrupt: timer ");
    con_dec(TICK_HZ);
    con_puts(" Hz, Iris VBLANK, UART input (in 0.1 s: ");
    con_dec(irq_ticks);
    con_puts(" timer ticks, ");
    con_dec(irq_vblanks - v0);
    con_puts(" VBLANKs)\n");

    con_puts("\nType something: it comes back (the LEDs show each byte).\n> ");
    uint32_t shown = 0xFFFFFFFFu;
    for (;;) {
        /* The uptime clock, from the timer interrupt's count. */
        const uint32_t secs = irq_ticks / TICK_HZ;
        if (secs != shown) {
            shown = secs;
            char t[16] = "Up 0:00:00";
            t[3] = (char)('0' + secs / 3600 % 10);
            t[5] = (char)('0' + secs / 600 % 6);
            t[6] = (char)('0' + secs / 60 % 10);
            t[8] = (char)('0' + secs / 10 % 6);
            t[9] = (char)('0' + secs % 10);
            screen_status(t);
        }
        const int c = irq_getc();
        if (c < 0) {
            __asm__ volatile ("wfi");          /* sleep until the next interrupt */
            continue;
        }
        SYS_LEDS = (uint8_t)c;
        if (c == '\r') con_puts("\n> ");
        else if (c == 8 || c == 127) con_puts("\b \b");     /* backspace: back, blank, back */
        else con_putc((char)c);
    }
}
