// ============================================================================
// Mirage 2000 — drawbench: how fast can the CPU draw? (sw/drawbench/drawbench.c)
// ============================================================================
// Before the blitter: what does a pixel cost the A25? A tiny "Kickstart" that
// times plain loops over chip RAM (where screens live: never cached) and over the
// DDR3 (cached), with the picture off, at 16 and at 32 bits a pixel (Iris reads
// the same memory 60 times a second), and prints them on the serial port:
//     name    MB/s    ns for one access
// For the board: the simulator's memory times aren't the real ones.
//   make build/sw/drawbench.kick; sw/tools/sendkick.py build/sw/drawbench.kick 20
// ============================================================================
#include <stdint.h>
#include "mirage2000.h"

static void putch(char c) { while (!(UART_STATUS & UART_TX_READY)) {} UART_DATA = (uint8_t)c; }
static void puts_(const char *s) { for (; *s; s++) { if (*s == '\n') putch('\r'); putch(*s); } }
static void dec(uint32_t v, int width) {
    char b[12]; int n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (int i = n; i < width; i++) putch(' ');
    while (n) putch(b[--n]);
}

#define CHIP   0xE8000000u
#define SCREEN (CHIP)                       // what Iris shows
#define WORK   (CHIP + 0x00800000u)         // 8 MB on: other rows of the same banks, as windows and bitmaps are
#define FAST   0x02000000u
static uint32_t BYTES = 128u * 1024;         // (four times the data cache; half the board's second one)

// One loop: 32 accesses a turn, no loop cost to speak of
#define X8(s)  s(0) s(1) s(2) s(3) s(4) s(5) s(6) s(7)
#define LOOP(size, body) \
    for (uint32_t end = d + BYTES; d < end; d += 8 * (size), s += 8 * (size)) __asm__ volatile(body \
        :: [d]"r"(d), [s]"r"(s), [v]"r"(0x00336699u) : "t0", "t1", "t2", "t3", "t4", "t5", "t6", "a7", "ft0", "ft1", "ft2", "ft3", "memory")
#define SW(n) "sw %[v], 4*" #n "(%[d])\n"
#define SH(n) "sh %[v], 2*" #n "(%[d])\n"
#define SB(n) "sb %[v], " #n "(%[d])\n"
#define LW(n) "lw t0, 4*" #n "(%[s])\n"
#define LH(n) "lhu t0, 2*" #n "(%[s])\n"
#define LB(n) "lbu t0, " #n "(%[s])\n"
#define SD(n) "fsd ft0, 8*" #n "(%[d])\n"
#define LD(n) "fld ft0, 8*" #n "(%[s])\n"
#define CW(n) "lw t0, 4*" #n "(%[s])\n sw t0, 4*" #n "(%[d])\n"
#define CD(n) "fld ft0, 8*" #n "(%[s])\n fsd ft0, 8*" #n "(%[d])\n"
#define RMW(n) "lw t0, 4*" #n "(%[d])\n xor t0, t0, %[v]\n sw t0, 4*" #n "(%[d])\n"

typedef void (*test_fn)(uint32_t d, uint32_t s);
static void fill32(uint32_t d, uint32_t s) { LOOP(4, X8(SW)); }
static void fill16(uint32_t d, uint32_t s) { LOOP(2, X8(SH)); }
static void fill8 (uint32_t d, uint32_t s) { LOOP(1, X8(SB)); }
static void fill64(uint32_t d, uint32_t s) { LOOP(8, X8(SD)); }
static void read32(uint32_t d, uint32_t s) { LOOP(4, X8(LW)); }
static void read16(uint32_t d, uint32_t s) { LOOP(2, X8(LH)); }
static void read8 (uint32_t d, uint32_t s) { LOOP(1, X8(LB)); }
static void read64(uint32_t d, uint32_t s) { LOOP(8, X8(LD)); }
static void copy32(uint32_t d, uint32_t s) { LOOP(4, X8(CW)); }
static void copy64(uint32_t d, uint32_t s) { LOOP(8, X8(CD)); }
static void rmw32 (uint32_t d, uint32_t s) { LOOP(4, X8(RMW)); }

static uint32_t hz;
static void run(const char *name, test_fn f, int size, uint32_t d, uint32_t s) {
    f(d, s);                                                // (once unmeasured: the code into its cache)
    uint32_t t = PLMT_MTIME_LO; f(d, s); __asm__ volatile("fence"); t = PLMT_MTIME_LO - t;
    uint32_t mhz10 = hz / 100000;                           // clocks in 0.1 us
    puts_(name);
    dec((uint32_t)((uint64_t)BYTES * mhz10 / 10 / t), 6);   // bytes a us = MB/s
    dec((uint32_t)((uint64_t)t * 10000 * (uint32_t)size / BYTES / mhz10), 8);
    puts_("\n");
}

static void all(const char *title) {
    puts_("\n-- "); puts_(title); puts_("                     MB/s  ns each\n");
    IRIS_UNDERRUNS = 0;
    run("chip fill,  32 bits at a time ", fill32, 4, WORK, 0);
    run("chip fill,  16                ", fill16, 2, WORK, 0);
    run("chip fill,  8                 ", fill8,  1, WORK, 0);
    run("chip fill,  64 (fsd)          ", fill64, 8, WORK, 0);
    run("chip read,  32                ", read32, 4, 0, WORK);
    run("chip read,  16                ", read16, 2, 0, WORK);
    run("chip read,  8                 ", read8,  1, 0, WORK);
    run("chip read,  64 (fld)          ", read64, 8, 0, WORK);
    run("chip -> chip, 32 (scrolling)  ", copy32, 4, WORK, WORK + 0x40000);
    run("chip -> chip, 64              ", copy64, 8, WORK, WORK + 0x40000);
    run("chip changed in place, 32     ", rmw32,  4, WORK, 0);
    run("DDR3 -> chip, 32              ", copy32, 4, WORK, FAST);
    run("DDR3 -> chip, 64              ", copy64, 8, WORK, FAST);
    run("DDR3 fill,  32                ", fill32, 4, FAST, 0);
    run("DDR3 read,  32                ", read32, 4, 0, FAST);
    run("DDR3 read,  64 (fld)          ", read64, 8, 0, FAST);
    run("DDR3 -> DDR3, 32              ", copy32, 4, FAST, FAST + 0x40000);
    BYTES = 1024u * 1024;                                   // more than any cache holds
    run("DDR3 fill,  32, 1 MB          ", fill32, 4, FAST, 0);
    run("DDR3 read,  32, 1 MB          ", read32, 4, 0, FAST);
    run("DDR3 -> DDR3, 32, 1 MB        ", copy32, 4, FAST, FAST + 0x200000);
    BYTES = 128u * 1024;
    puts_("lines Iris had to show too early: "); dec(IRIS_UNDERRUNS, 0); puts_("\n");
}

// The DDR3 still gives back what was written? 8 MB, each word from its address, twice (the second time inverted)
static void check(void) {
    uint32_t bad = 0, first = 0;
    for (uint32_t inv = 0; inv < 2; inv++) {
        for (uint32_t a = FAST; a < FAST + 0x800000; a += 4) *(volatile uint32_t *)a = (a * 0x9E3779B1u) ^ (0u - inv);
        for (uint32_t a = FAST; a < FAST + 0x800000; a += 4)
            if (*(volatile uint32_t *)a != ((a * 0x9E3779B1u) ^ (0u - inv))) { if (!bad++) first = a; }
    }
    // and all over the place: bytes, halfwords and words at addresses that crowd into the same cache sets
    uint32_t x = 1;
    for (uint32_t pass = 0; pass < 2; pass++) {
        x = 1;
        for (uint32_t i = 0; i < 400000; i++) {
            x = x * 1664525u + 1013904223u;
            uint32_t slot = (x >> 8) & 0x3FFF, a = FAST + 0x1000000 + ((slot & 0xFF) << 16) + ((slot >> 8) << 5);
            if (!pass) { *(volatile uint32_t *)(a + 16) = slot * 0x01010101u; *(volatile uint8_t *)(a + 21) = (uint8_t)slot;
                         *(volatile uint16_t *)(a + 26) = (uint16_t)(slot * 7); }
            else if (*(volatile uint32_t *)(a + 16) != slot * 0x01010101u || *(volatile uint8_t *)(a + 21) != (uint8_t)slot ||
                     *(volatile uint16_t *)(a + 26) != (uint16_t)(slot * 7)) { if (!bad++) first = a; }
        }
    }
    puts_("DDR3, 8 MB written and read back twice, 400,000 scattered pieces: "); dec(bad, 0); puts_(" wrong words");
    if (bad) { puts_(", the first at "); dec(first, 0); }
    puts_("\n");
}

// The data cache's commands (Andes: CSRs mcctlbeginaddr, mcctlcommand): what Iris needs before she
// can read what the CPU drew in main memory. Does "write back" really reach the memory? Written,
// written back, then thrown out of the cache (INVAL): what's read next came from the memory.
#define PICTURE 0x03000000u
static inline void cctl(uint32_t command, uint32_t a) { __asm__ volatile("csrw 0x7CB, %0\n csrw 0x7CC, %1" :: "r"(a), "r"(command) : "memory"); }
enum { VA_INVAL = 0, VA_WB = 1, WB_ALL = 7 };
#define P(a) (*(volatile uint32_t *)(a))
static void clean_test(void) {
    uint32_t kept[3] = {0, 0, 0};
    for (uint32_t how = 0; how < 3; how++) {                // 0: not written back, 1: line by line, 2: all at once
        for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 32) { P(a) = 1; cctl(VA_WB, a); }
        for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 32) P(a) = 0x600D0000u + a;
        if (how == 1) for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 32) cctl(VA_WB, a);
        if (how == 2) cctl(WB_ALL, 0);
        for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 32) cctl(VA_INVAL, a);
        for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 32) kept[how] += P(a) == 0x600D0000u + a;
    }
    puts_("data cache, of 512 lines written these reached the DDR3: "); dec(kept[0], 0); puts_(" (not written back), ");
    dec(kept[1], 0); puts_(" (line by line), "); dec(kept[2], 0); puts_(" (all at once)\n");
    // what it costs: 16 KB (512 lines), just written; and the same again, nothing to write
    for (uint32_t how = 0; how < 2; how++) for (uint32_t again = 0; again < 2; again++) {
        if (!again) for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 4) P(a) = a;
        uint32_t t = PLMT_MTIME_LO;
        if (how) cctl(WB_ALL, 0); else for (uint32_t a = PICTURE; a < PICTURE + 16384; a += 32) cctl(VA_WB, a);
        __asm__ volatile("fence");
        t = PLMT_MTIME_LO - t;
        puts_(how ? "  all of it, " : "  512 lines, "); puts_(again ? "nothing changed:  " : "all just written: ");
        dec((uint32_t)((uint64_t)t * 1000 / (hz / 1000)), 0); puts_(" us\n");
    }
}

static void screen(uint32_t depth, uint32_t bytes, uint32_t base) {
    IRIS_BASE = base; IRIS_STRIDE = 960 * bytes; IRIS_SIZE = 540u << 16 | 960u; IRIS_POS = 0;
    IRIS_SCALE = 2u << 16 | 2u; IRIS_CONTROL = depth ? IRIS_ENABLE | depth : 0;
    uint32_t f = IRIS_FRAME; while (IRIS_FRAME - f < 2) {}
}

void kickstart_main(void) {
    __asm__ volatile("csrs 0x7CA, %0" :: "r"(3));           // both caches on
    __asm__ volatile("csrs mstatus, %0" :: "r"(1u << 13));  // the FPU
    hz = M2K_MTIME_HZ;
    puts_("\ndrawbench: "); dec(BYTES / 1024, 0); puts_(" KB a test, our clock "); dec(hz / 1000, 0); puts_(" kHz\n");
    check();
    IRIS_BASE = IRIS_BASE_MAIN;                             // (an Iris that can't read main memory forgets this bit)
    uint32_t from_main = IRIS_BASE & IRIS_BASE_MAIN;
    if (from_main) clean_test();
    screen(0, 4, 0);              all("screen off   ");
    screen(IRIS_DEPTH_16, 2, 0);  all("screen 16-bit");
    screen(IRIS_DEPTH_32, 4, 0); all("screen 32-bit");
    if (from_main) {
        // the picture: a square grid over a slope of colours
        for (uint32_t y = 0; y < 540; y++) for (uint32_t x = 0; x < 960; x++)
            P(PICTURE + (y * 960 + x) * 4) = x % 60 == 0 || y % 60 == 0 ? 0xFFFFFF : (x / 4) << 16 | (y * 255 / 540) << 8 | 0x40;
        cctl(WB_ALL, 0);
        screen(IRIS_DEPTH_32, 4, PICTURE | IRIS_BASE_MAIN); all("screen 32-bit in main memory");
        check();                                            // (Iris reading all the while)
        puts_("lines Iris had to show too early: "); dec(IRIS_UNDERRUNS, 0); puts_("\n");
    }
    puts_("\ndrawbench: done\n");
    for (;;) {}
}
