/* Has what the CPU wrote really arrived in memory when Bella starts? A `fence` sees to it, but it empties the CPU's whole
   data cache (sw/boardtests/fencecost.c). Cheaper: a line of our own written back last, and read again: the CPU has one
   road to memory, and everything before it on that road is there by then. Random copies, as nasty as possible: source and
   destination changed by the CPU just before, all registers written before the cache commands, GO right after the barrier,
   and Bella reading the line first that was written back last. With no barrier at all this has to go wrong, or the test
   is worth nothing.                                                                        barriercheck [rounds] */
#include <proto/exec.h>
#include <exec/memory.h>
#include <stdio.h>
#include <stdlib.h>
#define MT (*(volatile ULONG *)0xE6000000)
#define B(r) (*(volatile ULONG *)(0xEF060000 + (r)))
static inline void cctl(ULONG c, ULONG a) { __asm__ volatile("csrw 0x7cb, %0\n\tcsrw 0x7cc, %1" : : "r"(a), "r"(c) : "memory"); }
static ULONG seed = 2027; static ULONG rnd(ULONG n) { seed = seed * 1664525u + 1013904223u; return (ULONG)(((unsigned long long)seed * n) >> 32); }
static struct { ULONG k, r, rows, ln, step, j, i, x, want, got[4], mem[4]; } sh[12]; static ULONG shown;
static ULONG own[24 + 64 * 8];
#define OWN ((volatile ULONG *)(((ULONG)own + 31) & ~31UL))
static inline void spin(ULONG ticks) { ULONG t = MT; while (MT - t < ticks) {} }
static ULONG lastsrc, pause;
static void b_none(void) { }
static void b_fence(void) { __asm__ volatile("fence" : : : "memory"); }
static void b_back(void) { volatile ULONG *o = OWN; *o = *o + 1; cctl(1, (ULONG)o); cctl(2, (ULONG)o); (void)*o; }
static void b_lastback(void) { cctl(2, lastsrc); (void)*(volatile ULONG *)lastsrc; }
static void b_io(void) { __asm__ volatile("fence io,io" : : : "memory"); }
static void b_push16(void) { ULONG i; for (i = 0; i < 16; i++) { OWN[i * 8] = i; cctl(1, (ULONG)&OWN[i * 8]); } }
static void b_noner(void) { spin(pause); }
static void b_ior(void) { b_io(); spin(pause); }
static void b_lastr(void) { b_lastback(); spin(pause); }
static void b_ownr(void) { b_back(); spin(pause); }
/* (what was in the CPU's buffers before counts, too: 16 lines pushed out in every second round find the most faults) */
static const struct { const char *name; void (*f)(void); } way[] = { {"16 more lines", b_push16}, {"no barrier", b_none}, {"16 more lines", b_push16}, {"no barrier, a pause", b_noner}, {"16 more lines", b_push16}, {"own line read back", b_back},
    {"16 more lines", b_push16}, {"own line, a pause", b_ownr}, {"16 more lines", b_push16}, {"last line read back", b_lastback}, {"16 more lines", b_push16}, {"last line, a pause", b_lastr}, {"16 more lines", b_push16}, {"fence io,io", b_io}, {"16 more lines", b_push16}, {"fence io, a pause", b_ior} };
#define N (sizeof way / sizeof way[0])
static inline void done(void) { ULONG s; do s = B(0); while ((s & 1) || ((s >> 4) & 15) != 7); }
int main(int argc, char **argv)
{
    ULONG rounds = argc > 1 ? atoi(argv[1]) : 20000, k, r, i, bad[N] = {0}, first[N] = {0}, words[N] = {0}, t[N] = {0};
    UBYTE *m = AllocMem(3 * 65536, MEMF_FAST); ULONG a, d; 
    if (!m) return 20;
    a = ((ULONG)m + 31) & ~31UL; d = a + 65536 + 4096;
    for (r = 0; r < rounds; r++) for (k = 0; k < N; k++)
    {
        /* rows of whole lines, the source's from the last to the first */
        ULONG rows = 1 + rnd(rnd(4) ? 12 : 60), ln = 1 + rnd(8), bytes = ln * 32, step = bytes + rnd(4) * 32, last = (rows - 1) * step, x = seed, wrong = 0, t0, j;
        for (j = 0; j < rows; j++) for (i = 0; i < bytes / 4; i++) ((ULONG *)(a + j * step))[i] = x + j * 1000 + i;
        for (j = 0; j < rows; j++) for (i = 0; i < ln; i++) if (rnd(2)) ((ULONG *)(d + j * step))[i * 8 + 3] = ~x;
        pause = rnd(150); Disable();
        B(0x40) = d; B(0x44) = (ULONG)(UWORD)-(LONG)step << 16 | step; B(0x48) = rows << 16 | bytes / 4; B(0x4C) = a + last;
        for (j = 0; j < rows; j++) for (i = 0; i < ln; i++) { cctl(1, d + j * step + i * 32); cctl(2, d + j * step + i * 32); }
        for (j = 0; j < rows; j++) for (i = 0; i < ln; i++) cctl(1, a + j * step + i * 32);
        lastsrc = a + (rows - 1) * step + (ln - 1) * 32; t0 = MT; way[k].f(); t[k] += MT - t0;
        B(0x74) = 2 << 5 | 1;
        done();
        for (j = 0; j < rows; j++) for (i = 0; i < bytes / 4; i++) wrong += ((volatile ULONG *)(d + j * step))[i] != x + (rows - 1 - j) * 1000 + i;
        if (wrong && shown < 12)
        {
            ULONG e = d + 65536 - 4096, jj = 0, ii = 0;
            for (j = rows; j--;) for (i = bytes / 4; i--;) if (((volatile ULONG *)(d + j * step))[i] != x + (rows - 1 - j) * 1000 + i) { jj = j; ii = i & ~7; }
            sh[shown].k = k; sh[shown].r = r; sh[shown].rows = rows; sh[shown].ln = ln; sh[shown].step = step; sh[shown].j = jj; sh[shown].i = ii; sh[shown].x = x;
            sh[shown].want = x + (rows - 1 - jj) * 1000 + ii; for (i = 0; i < 4; i++) sh[shown].got[i] = ((volatile ULONG *)(d + jj * step))[ii + i];
            B(0x40) = e; B(0x44) = 32 << 16 | 32; B(0x48) = 1 << 16 | 8; B(0x4C) = d + jj * step + ii * 4; B(0x74) = 2 << 5 | 1; done();
            cctl(2, e); for (i = 0; i < 4; i++) sh[shown].mem[i] = ((volatile ULONG *)e)[i]; cctl(2, e);
            shown++;
        }
        for (j = 0; j < rows; j++) for (i = 0; i < ln; i++) { cctl(1, d + j * step + i * 32); cctl(2, d + j * step + i * 32); }
        Enable();
        if (wrong) { if (!bad[k]++) first[k] = r + 1; words[k] += wrong; }
    }
    for (k = 0; k < N; k++) printf("barriercheck: %-20s %lu copies, %lu wrong (%lu words; the first in round %lu), %lu ns\n", way[k].name, (unsigned long)rounds, (unsigned long)bad[k], (unsigned long)words[k],
        (unsigned long)first[k], (unsigned long)(t[k] * 672ULL / 100 / rounds));
    for (i = 0; i < shown; i++) printf("fault: %-18s round %lu: %lu rows of %lu lines, step %lu; row %lu line %lu, source %08lx dest %08lx; wanted %08lx, CPU sees %08lx %08lx %08lx %08lx, memory has %08lx %08lx %08lx %08lx; mark %08lx\n", way[sh[i].k].name,
        (unsigned long)sh[i].r, (unsigned long)sh[i].rows, (unsigned long)sh[i].ln, (unsigned long)sh[i].step, (unsigned long)sh[i].j, (unsigned long)sh[i].i / 8, (unsigned long)(a + (sh[i].rows - 1 - sh[i].j) * sh[i].step + sh[i].i * 4),
        (unsigned long)(d + sh[i].j * sh[i].step + sh[i].i * 4), (unsigned long)sh[i].want, (unsigned long)sh[i].got[0], (unsigned long)sh[i].got[1], (unsigned long)sh[i].got[2], (unsigned long)sh[i].got[3],
        (unsigned long)sh[i].mem[0], (unsigned long)sh[i].mem[1], (unsigned long)sh[i].mem[2], (unsigned long)sh[i].mem[3], (unsigned long)~sh[i].x);
    for (i = 0; i < 65536 * 3; i += 32) cctl(2, (ULONG)m + i);
    FreeMem(m, 3 * 65536); return 0;
}
