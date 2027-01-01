// ============================================================================
// Mirage 2000 — bellabench: Bella and the CPU's cache on the real board (sw/bellabench/bellabench.c)
// ============================================================================
// A tiny "Kickstart" with two questions for the board:
//   1. Does it work, with the CPU's data cache in between? Thousands of random jobs on memory the CPU has
//      just written and will read next, each compared with the same job done by a plain C loop. The way
//      to do it (what AROS's driver does):
//         before GO:  the source's and the mask's cache lines written back, the rectangle's written back and forgotten
//         a BARRIER:  those lines have really arrived, before Bella reads
//         GO, wait, and read
//      The first round leaves the barrier at a `fence`, the second also reads memory again: is that needed?
//   2. What does it cost? Fills, copies, text of all sizes, against the CPU: from which size on is she faster?
//   make build/sw/bellabench.kick; sw/tools/sendkick.py build/sw/bellabench.kick 60     (the board)
//   make sim-kick KICK=build/sw/bellabench.kick UNTIL="bellabench: done" MS=3000        (the simulator)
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
static uint32_t seed = 2000;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (uint32_t)(((uint64_t)seed * n) >> 32); }

// ---- the cache ----
enum { VA_INVAL = 0, VA_WB = 1, VA_WBINVAL = 2, WBINVAL_ALL = 6, WB_ALL = 7 };
static inline void cctl(uint32_t command, uint32_t a) { __asm__ volatile("csrw 0x7CB, %0\n csrw 0x7CC, %1" :: "r"(a), "r"(command) : "memory"); }
static uint32_t own_line[16] __attribute__((aligned(64)));
static int read_back;
static void barrier(void) {
    if (read_back) { own_line[0]++; cctl(VA_WBINVAL, (uint32_t)own_line); (void)*(volatile uint32_t *)own_line; }
    __asm__ volatile("fence");
}
static void lines(uint32_t command, uint32_t a, int32_t stride, uint32_t bytes, uint32_t rows) {
    for (; rows; rows--, a += (uint32_t)stride)
        for (uint32_t l = a & ~31u; l < a + bytes; l += 32) cctl(command, l);
}

// ---- a job, for Bella and for the plain loop ----
struct job { uint32_t dst, src, mask, color, back, go, w, h, skip, blend; int32_t dstr, sstr, mstr; uint32_t pat[4]; };
static void start(const struct job *j) {
    BELLA_DST = j->dst; BELLA_STRIDES = (uint32_t)j->sstr << 16 | ((uint32_t)j->dstr & 0xFFFF); BELLA_SIZE = j->h << 16 | j->w;
    if (j->go & BELLA_GO_SOURCE) BELLA_SRC = j->src; else BELLA_COLOR = j->color;
    if (j->go & BELLA_GO_OPAQUE) BELLA_BACK = j->back;
    if (j->go & (BELLA_GO_MIX | BELLA_GO_REORDER)) BELLA_BLEND = j->blend;
    if (j->go & BELLA_GO_MASK) { BELLA_MASK = j->mask; BELLA_MASKING = j->skip << 16 | ((uint32_t)j->mstr & 0xFFFF); }
    else if (j->go & BELLA_GO_PATTERN) { BELLA_MASKING = j->skip << 16 | 3u << 24; for (int i = 0; i < 4; i++) BELLA_PATTERN(i) = j->pat[i]; }
    BELLA_GO = j->go;
}
static void wait_done(void) { while (BELLA_STATUS & BELLA_BUSY || BELLA_FREE(BELLA_STATUS) != 7) {} }
static void run(const struct job *j) {
    const uint32_t l = (j->go >> 5) & 3, bytes = j->w << l;
    if (j->go & BELLA_GO_SOURCE) lines(VA_WB, j->src, j->sstr, bytes, j->h);
    if (j->go & BELLA_GO_MASK) lines(VA_WB, j->mask, j->mstr, j->go & BELLA_GO_PATTERN ? j->w : (j->w + j->skip + 7) / 8, j->h);
    lines(VA_WBINVAL, j->dst, j->dstr, bytes, j->h);
    barrier();
    start(j);
    wait_done();
}
static inline int32_t part(int32_t a, int32_t v) { const int32_t t = a * v; return (t + (t >> 8) + 0x80) >> 8; }      // AROS's do_alpha
static void plain(const struct job *j, uint32_t off) {                  // the same, `off` bytes further on
    const uint32_t l = (j->go >> 5) & 3, b = 1u << l;
    static uint8_t row[8192];
    for (uint32_t y = 0; y < j->h; y++) {
        uint8_t *d = (uint8_t *)(j->dst + off + y * (uint32_t)j->dstr);
        const uint8_t *s = (const uint8_t *)(j->src + off + y * (uint32_t)j->sstr), *m = (const uint8_t *)(j->mask + y * (uint32_t)j->mstr);
        if (j->go & BELLA_GO_SOURCE) for (uint32_t i = 0; i < j->w * b; i++) row[i] = j->go & BELLA_GO_REORDER ? s[(i & ~3u) + (j->blend >> (16 + 2 * (i & 3)) & 3)] : s[i];
        for (uint32_t x = 0; x < j->w; x++) {
            uint32_t bit = 1, k = x + j->skip;
            const uint32_t bytes = (j->go & BELLA_GO_ALPHAMASK) == BELLA_GO_ALPHAMASK;     // a mask of bytes
            if (bytes) bit = m[x];
            else if (j->go & BELLA_GO_MASK) bit = m[k / 8] >> (7 - k % 8) & 1;
            else if (j->go & BELLA_GO_PATTERN) bit = j->pat[(y & 7) / 2] >> (15 - k % 16 + 16 * (y & 1)) & 1;
            if (j->go & BELLA_GO_INVERT && j->go & BELLA_GO_ALPHAMASK) bit ^= bytes ? 255 : 1;
            if (j->go & BELLA_GO_MIX) {
                uint32_t a = bytes ? bit : !bit ? 0 : !(j->blend & BELLA_BLEND_ALPHA) ? 255 : j->go & BELLA_GO_SOURCE ? row[4 * x + 3] : j->color >> 24;
                a = a * (j->blend & 255) + 127; a = (a + (a >> 8)) >> 8;
                if (!a && !(j->go & BELLA_GO_OPAQUE)) continue;
                for (uint32_t i = 0; i < 3; i++) {
                    const int32_t there = j->go & BELLA_GO_OPAQUE ? (uint8_t)(j->back >> 8 * i) : d[4 * x + i];
                    d[4 * x + i] = (uint8_t)(there + part((int32_t)a, (j->go & BELLA_GO_SOURCE ? row[4 * x + i] : (uint8_t)(j->color >> 8 * i)) - there));
                }
                d[4 * x + 3] = 0;
                continue;
            }
            if (!bit && !(j->go & BELLA_GO_OPAQUE)) continue;
            for (uint32_t i = 0; i < b; i++)
                d[x * b + i] = !bit ? (uint8_t)(j->back >> 8 * i) : j->go & BELLA_GO_SOURCE ? row[x * b + i] : (uint8_t)(j->color >> 8 * i);
        }
    }
}

#define WORLD  0x02000000u                      // what they draw in: 512 KB; its twin, for the plain loop, behind it
#define TWIN   0x00080000u
#define MASKS  0x02200000u
static uint32_t repeat(uint32_t c, uint32_t l) { return l == 0 ? (c & 255) * 0x01010101u : l == 1 ? (c & 0xFFFF) * 0x10001u : c; }
static uint32_t test(uint32_t n, uint32_t size) {
    uint32_t bad = 0;
    for (uint32_t a = 0; a < size; a += 4) { const uint32_t v = rnd(0xFFFFFFFFu); *(volatile uint32_t *)(WORLD + a) = v; *(volatile uint32_t *)(WORLD + TWIN + a) = v; }
    for (uint32_t i = 0; i < n; i++) {
        struct job j;
        const uint32_t kind = rnd(BELLA_CAN & 1 ? 9 : 5), l = kind > 4 ? 2 : rnd(3), stride = 64 + 4 * rnd(200);
        j.go = l << 5; j.w = 1 + rnd((stride >> l) - 4); j.h = 1 + rnd(size / 2 / stride < 40 ? size / 2 / stride : 40);
        j.dstr = j.sstr = (int32_t)stride; j.skip = 0; j.blend = 0; j.mask = MASKS + rnd(64);
        j.mstr = (int32_t)(140 + rnd(9)); j.color = repeat(rnd(0xFFFFFFFFu), l); j.back = repeat(rnd(0xFFFFFFFFu), l);
        j.dst = WORLD + (rnd(size - j.h * stride) >> l << l);
        j.src = rnd(3) ? WORLD + rnd(size - j.h * stride) : j.dst + (rnd(3) - 1) * stride + ((rnd(9) - 4) << l);
        if (j.src < WORLD + 16) j.src = WORLD;
        if (j.src + j.h * stride > WORLD + size - 16) j.src = WORLD + size - 16 - j.h * stride;
        if (kind == 1 || kind == 2) j.go |= BELLA_GO_SOURCE;
        if (kind == 2 || kind == 3) { j.go |= BELLA_GO_MASK; j.skip = rnd(8); }
        if (kind == 4) { j.go |= BELLA_GO_PATTERN; j.skip = rnd(16); for (int k = 0; k < 4; k++) j.pat[k] = rnd(0xFFFFFFFFu); }
        // 5: a see-through picture. 6: one colour, a mask of bytes. 7: a picture through a mask of bits or bytes. 8: reordered
        if (kind > 4) {
            j.go |= kind == 8 ? BELLA_GO_REORDER : BELLA_GO_MIX | (rnd(2) ? BELLA_GO_REORDER : 0);
            j.go |= kind == 6 ? BELLA_GO_ALPHAMASK : BELLA_GO_SOURCE | (kind == 7 ? rnd(2) ? BELLA_GO_ALPHAMASK : BELLA_GO_MASK : 0);
            if (kind == 6) j.go &= ~BELLA_GO_REORDER;
            j.blend = (rnd(2) ? 255 : rnd(256)) | (rnd(3) ? BELLA_BLEND_ALPHA : 0) | (rnd(2) ? BELLA_ORDER(3, 2, 1, 0) : rnd(256) << 16);
            j.mstr = (int32_t)(j.w + rnd(20));
        }
        if (kind > 1 && kind != 8) j.go |= (rnd(2) ? BELLA_GO_OPAQUE : 0) | (rnd(2) ? BELLA_GO_INVERT : 0);
        if (j.go & BELLA_GO_SOURCE && j.dst > j.src) {                      // the last row first
            j.dst += (j.h - 1) * stride; j.src += (j.h - 1) * stride; j.dstr = j.sstr = -(int32_t)stride;
        }
        // the CPU writes here and there, in both worlds; some of it right where Bella will read, or beside what she writes
        for (uint32_t k = 0; k < 200; k++) {
            uint32_t a = k & 1 ? (rnd(2) ? j.dst : j.src) - WORLD + rnd(stride) : rnd(size);
            if (a >= size) a = 0;
            const uint32_t v = rnd(0xFFFFFFFFu);
            if (k & 2) { *(volatile uint8_t *)(WORLD + a) = (uint8_t)v; *(volatile uint8_t *)(WORLD + TWIN + a) = (uint8_t)v; }
            else { *(volatile uint32_t *)(WORLD + (a & ~3u)) = v; *(volatile uint32_t *)(WORLD + TWIN + (a & ~3u)) = v; }
            *(volatile uint32_t *)(MASKS + 4 * rnd(2400)) = rnd(4) ? v : rnd(2) ? 0u : 0xFFFFFFFFu;
        }
        plain(&j, TWIN);
        run(&j);
        // read at once: the rectangle and what's around it
        uint32_t lo = j.dstr < 0 ? j.dst - (j.h - 1) * stride : j.dst, hi = lo + j.h * stride + 64;
        lo = lo > WORLD + 64 ? (lo - 64) & ~3u : WORLD; if (hi > WORLD + size) hi = WORLD + size;
        uint32_t wrong = 0;
        for (uint32_t a = lo; a < hi; a += 4) if (*(volatile uint32_t *)a != *(volatile uint32_t *)(a + TWIN)) { wrong++; *(volatile uint32_t *)a = *(volatile uint32_t *)(a + TWIN); }
        if (wrong && bad++ < 5) {
            puts_("  job "); dec(i, 0); puts_(", kind "); dec(kind, 0); puts_(", "); dec(1u << l, 0); puts_(" bytes a pixel, ");
            dec(j.w, 0); puts_(" x "); dec(j.h, 0); puts_(": "); dec(wrong, 0); puts_(" words wrong\n");
        }
    }
    uint32_t wrong = 0;
    for (uint32_t a = 0; a < size; a += 4) wrong += *(volatile uint32_t *)(WORLD + a) != *(volatile uint32_t *)(WORLD + TWIN + a);
    if (wrong) { puts_("  "); dec(wrong, 0); puts_(" words wrong elsewhere\n"); bad++; }
    return bad;
}

// ---- what it costs ----
static uint32_t hz;
static uint32_t ns(uint32_t ticks, uint32_t times) { return (uint32_t)((uint64_t)ticks * 1000000000u / hz / times); }
#define SCREEN 0x03000000u
static void cpu_fill(uint32_t d, uint32_t stride, uint32_t w, uint32_t h, uint32_t c) {
    for (; h; h--, d += stride) { volatile uint32_t *p = (volatile uint32_t *)d; for (uint32_t x = 0; x < w; x++) p[x] = c; }
    }
static void cpu_copy(uint32_t s, uint32_t d, uint32_t stride, uint32_t w, uint32_t h) {
    for (; h; h--, d += stride, s += stride) { volatile uint32_t *p = (volatile uint32_t *)d, *q = (volatile uint32_t *)s; for (uint32_t x = 0; x < w; x++) p[x] = q[x]; }
}
static void speed(uint32_t times) {
    static const uint16_t sizes[][2] = {{4, 4}, {8, 8}, {16, 8}, {16, 16}, {32, 32}, {64, 16}, {64, 64}, {200, 100}, {400, 240}, {900, 500}};
    puts_("32 bits a pixel, ns a job (million pixels a second)\n   size       fill: CPU          Bella          copy: CPU          Bella          text: Bella\n");
    for (uint32_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        const uint32_t w = sizes[i][0], h = sizes[i][1], n = w * h > 20000 ? 1 + times / 50 : times;
        dec(w, 5); puts_(" x "); dec(h, 3);
        for (uint32_t how = 0; how < 5; how++) {
            const uint32_t t = PLMT_MTIME_LO;
            for (uint32_t k = 0; k < n; k++) {
                const uint32_t d = SCREEN + ((k * 7) % (540 - h + 1)) * 3840 + ((k * 13) % (960 - w + 1)) * 4, s = SCREEN + 4 + ((k * 5) % (540 - h + 1)) * 3840;
                struct job j = {d, s, MASKS, 0x123456 + k, 0, 2u << 5, w, h, k & 7, 0, 3840, 3840, 160, {0, 0, 0, 0}};
                if (how == 0) { cpu_fill(d, 3840, w, h, k); lines(VA_WB, d, 3840, w * 4, h); }
                else if (how == 1) run(&j);
                else if (how == 2) { cpu_copy(s, d, 3840, w, h); lines(VA_WB, d, 3840, w * 4, h); }
                else if (how == 3) { j.go |= BELLA_GO_SOURCE; run(&j); }
                else { j.go |= BELLA_GO_MASK; run(&j); }
            }
            const uint32_t one = ns(PLMT_MTIME_LO - t, n);
            dec(one, 9); puts_(" ("); dec(w * h * 1000 / (one ? one : 1), 3); puts_(")");
        }
        puts_("\n");
    }
    if (BELLA_CAN & 1) {
        puts_("mixed with what's there, ns a job (million pixels a second)\n   size    picture: CPU          Bella      smooth text: CPU          Bella\n");
        for (uint32_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
            const uint32_t w = sizes[i][0], h = sizes[i][1], n = w * h > 20000 ? 1 + times / 100 : 1 + times / 4;
            dec(w, 5); puts_(" x "); dec(h, 3);
            for (uint32_t how = 0; how < 4; how++) {
                const uint32_t t = PLMT_MTIME_LO;
                for (uint32_t k = 0; k < n; k++) {
                    const uint32_t d = SCREEN + ((k * 7) % (540 - h + 1)) * 3840 + ((k * 13) % (960 - w + 1)) * 4, s = SCREEN + 0x300000 + 4 * (k & 7);
                    struct job j = {d, s, MASKS + (k & 31), 0x123456 + k, 0, 2u << 5 | BELLA_GO_MIX, w, h, 0, 255 | BELLA_BLEND_ALPHA | BELLA_ORDER(3, 2, 1, 0), 3840, 3840, 1000, {0, 0, 0, 0}};
                    if (how < 2) j.go |= BELLA_GO_SOURCE | BELLA_GO_REORDER; else { j.go |= BELLA_GO_ALPHAMASK; j.blend = 255; }
                    if (how & 1) run(&j); else { plain(&j, 0); lines(VA_WB, d, 3840, w * 4, h); }
                }
                const uint32_t one = ns(PLMT_MTIME_LO - t, n);
                dec(one, how ? 9 : 12); puts_(" ("); dec(w * h * 1000 / (one ? one : 1), 3); puts_(")");
            }
            puts_("\n");
        }
    }
    // the pieces of it
    uint32_t t = PLMT_MTIME_LO; for (uint32_t k = 0; k < 1000; k++) BELLA_COLOR = k; t = PLMT_MTIME_LO - t;
    puts_("a register written: "); dec(ns(t, 1000), 0);
    t = PLMT_MTIME_LO; for (uint32_t k = 0; k < 1000; k++) (void)BELLA_STATUS; t = PLMT_MTIME_LO - t;
    puts_(" ns, read: "); dec(ns(t, 1000), 0);
    t = PLMT_MTIME_LO; for (uint32_t k = 0; k < 1000; k++) cctl(VA_WBINVAL, SCREEN + 32 * k); t = PLMT_MTIME_LO - t;
    puts_(" ns; a cache line that isn't there: "); dec(ns(t, 1000), 0);
    t = PLMT_MTIME_LO; for (uint32_t k = 0; k < 100; k++) cctl(WBINVAL_ALL, 0); t = PLMT_MTIME_LO - t;
    puts_(" ns; the whole cache: "); dec(ns(t, 100), 0);
    t = PLMT_MTIME_LO; for (uint32_t k = 0; k < 1000; k++) barrier(); t = PLMT_MTIME_LO - t;
    puts_(" ns; the barrier: "); dec(ns(t, 1000), 0); puts_(" ns\n");
}

void kickstart_main(void) {
    __asm__ volatile("csrs 0x7CA, %0" :: "r"(3));           // both caches on
    __asm__ volatile("csrs mstatus, %0" :: "r"(1u << 13));  // the FPU
    hz = M2K_MTIME_HZ;
    const int lab = SYS_BUILD == 0;
    puts_("\nbellabench: "); puts_(BELLA_ID == BELLA_ID_VALUE ? "Bella is here\n" : "no Bella in this design\n");
    if (BELLA_ID == BELLA_ID_VALUE) {
        uint32_t bad = 0;
        // a true-colour screen from main memory all the while: Iris needs her share
        IRIS_BASE = IRIS_BASE_MAIN | SCREEN; IRIS_STRIDE = 3840; IRIS_SIZE = 540u << 16 | 960u; IRIS_POS = 0;
        IRIS_SCALE = 2u << 16 | 2u; IRIS_CONTROL = IRIS_ENABLE | IRIS_DEPTH_32;
        for (read_back = 0; read_back < 2; read_back++) {
            const uint32_t n = lab ? 40 : 20000, b = test(n, lab ? 0x8000 : 0x80000);
            dec(n, 0); puts_(read_back ? " random jobs, memory read back before GO: " : " random jobs, only a fence before GO: ");
            dec(b, 0); puts_(" wrong\n"); bad += b;
        }
        read_back = 0;
        IRIS_UNDERRUNS = 0;
        speed(lab ? 2 : 2000);
        puts_("lines Iris had to show too early: "); dec(IRIS_UNDERRUNS, 0); puts_("\n");
        puts_(bad ? "WRONG\n" : "all right\n");
    }
    puts_("\nbellabench: done\n");
    for (;;) {}
}
