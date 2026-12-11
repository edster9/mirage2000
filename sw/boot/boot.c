/* ============================================================================
 * Mirage 2000 — the first program (sw/boot/boot.c)
 * ============================================================================
 * Phase 1: the CPU on a bus. It says hello on the serial port, tells what it
 * found (the CPU, the system controller, its memory), then echoes whatever you
 * type. Every byte goes through the A25's AHB port, our bus and our UART.
 * ============================================================================ */
#include <stdint.h>

#include "mirage2000.h"

static void putc_uart(char c) {
    while (!(UART_STATUS & UART_TX_READY)) {}   /* wait for room in the transmit FIFO */
    UART_DATA = (uint8_t)c;
}

static void puts_uart(const char *s) {
    for (; *s; ++s) {
        if (*s == '\n') putc_uart('\r');        /* terminals want CR LF */
        putc_uart(*s);
    }
}

static void put_hex(uint32_t v) {
    puts_uart("0x");
    for (int i = 28; i >= 0; i -= 4) putc_uart("0123456789ABCDEF"[(v >> i) & 15]);
}

static void put_dec(uint32_t v) {
    char buf[11];
    int n = 0;
    do { buf[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) putc_uart(buf[--n]);
}

/* A double with `decimals` digits after the point (no printf here: just the FPU). */
static void put_fixed(double v, int decimals) {
    if (v < 0) { putc_uart('-'); v = -v; }
    const uint32_t whole = (uint32_t)v;           /* fcvt.wu.d */
    put_dec(whole);
    putc_uart('.');
    double frac = v - (double)whole;
    for (int i = 0; i < decimals; ++i) {
        frac *= 10.0;
        const int d = (int)frac;
        putc_uart((char)('0' + d));
        frac -= d;
    }
}

static uint32_t read_csr_misa(void) {
    uint32_t v;
    __asm__ volatile ("csrr %0, misa" : "=r"(v));
    return v;
}

/* A small test of the DDR3: write a pattern, read it back. */
static int memory_ok(void) {
    volatile uint32_t *p = (volatile uint32_t *)0x00080000u;   /* 512 KB in: clear of our stack */
    for (uint32_t i = 0; i < 1024; ++i) p[i] = i * 0x9E3779B9u;
    for (uint32_t i = 0; i < 1024; ++i)
        if (p[i] != i * 0x9E3779B9u) return 0;
    return 1;
}

int main(void) {
    puts_uart("\nHello from the Mirage 2000!\n\n");

    /* The CPU: misa lists the instruction set's extensions, one bit per letter. */
    const uint32_t misa = read_csr_misa();
    puts_uart("CPU      : RV32");
    for (int b = 0; b < 26; ++b)
        if (misa & (1u << b)) putc_uart((char)('A' + b));
    puts_uart("\n");

    /* The system controller: is this really a Mirage 2000? */
    const uint32_t id = SYS_ID;
    puts_uart("Machine  : ");
    put_hex(id);
    puts_uart(id == SYS_ID_VALUE ? " (M2K0: a Mirage 2000)\n" : " (unknown!)\n");
    puts_uart("Built by : ");
    puts_uart(SYS_BUILD == 0 ? "the lab bench\n" : "the board\n");
    puts_uart("Clock    : ");
    put_dec(SYS_CLOCK);
    puts_uart(" Hz\n");
    /* The FPU: a square root in double precision (fsqrt.d). `volatile`, so the
     * compiler can't work it out in advance. */
    volatile double two = 2.0;
    puts_uart("FPU      : sqrt(2) = ");
    put_fixed(__builtin_sqrt(two), 8);
    puts_uart(" (double precision)\n");
    puts_uart("Memory   : ");
    puts_uart(memory_ok() ? "4 KB of DDR3 tested: OK\n" : "DDR3 test FAILED\n");

    puts_uart("\nType something: it comes back (the LEDs show each byte).\n> ");
    for (;;) {
        const uint32_t d = UART_DATA;              /* one access: the byte, or "empty" */
        if (d & UART_EMPTY) continue;
        const char c = (char)(d & 0xFF);
        SYS_LEDS = (uint8_t)c;
        if (c == '\r') puts_uart("\n> ");
        else putc_uart(c);
    }
}
