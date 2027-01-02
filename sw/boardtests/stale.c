/* (for finding out) Which cache commands really get a changed line out of the CPU's cache? */
#include <proto/exec.h>
#include <exec/memory.h>
#include <stdio.h>
#define MT (*(volatile ULONG *)0xE6000000)
#define B(r) (*(volatile ULONG *)(0xEF060000 + (r)))
#define ADDR(a) __asm__ volatile("csrw 0x7cb, %0" : : "r"(a) : "memory")
#define CMD(c) __asm__ volatile("csrw 0x7cc, %0" : : "r"(c) : "memory")
static inline void cctl(ULONG c, ULONG a) { ADDR(a); CMD(c); }
static inline void done(void) { ULONG s; do s = B(0); while ((s & 1) || ((s >> 4) & 15) != 7); }
static void copy(ULONG d, ULONG a, ULONG lines) { B(0x40) = d; B(0x44) = 32 << 16 | 32; B(0x48) = lines << 16 | 8; B(0x4C) = a; B(0x74) = 2 << 5 | 1; done(); }
static inline void wait(ULONG t) { ULONG n = MT; while (MT - n < t) {} }
#define EACH for (i = 0; i < n; i++)
static inline ULONG begin(ULONG l) { ULONG v; ADDR(l); __asm__ volatile("csrr %0, 0x7cb" : "=r"(v)); return v; }
enum { LIKE_DRIVER, NO_SOURCE, ELSEWHERE, WB_INVAL, WB_WBINVAL, TWICE, WB_ONLY, GAP, READBACK, NOP, AWAY, FORGET, FORGET_ALONE, N };
static const char *name[] = { "forget all, as the driver", "... no source in the cache", "... source in other sets", "back, then forget (0)", "back, then back+forget", "back+forget twice", "only written back (1)", "0.3 us between two",
    "a register read between two", "16 nops between two", "a pass back, a pass back+forget", "only forgotten (0)", "only forgotten, no source" };
int main(void)
{
    UBYTE *m = AllocMem(4 * 65536, MEMF_FAST); ULONG a0 = ((ULONG)m + 4095) & ~4095UL, d = a0 + 65536, e = d + 65536, k, r, i, n = 64;
    for (k = 0; k < N; k++)
    {
        ULONG left = 0, mem = 0, cost = 0, rounds = 1000, a = k == ELSEWHERE ? a0 + 4096 : a0, seen = 0;
        for (r = 0; r < rounds; r++)
        {
            ULONG x = r * 77777 + k * 1000003 + 5, t0; volatile ULONG *s = (ULONG *)a, *t = (ULONG *)d, *u = (ULONG *)e;
            Disable(); __asm__ volatile("fence");
            EACH { s[i * 8] = x + i; } __asm__ volatile("fence");       /* (the source is in memory, not in the cache) */
            EACH t[i * 8] = ~x;
            if (k != NO_SOURCE && k != FORGET_ALONE) { ULONG j; for (j = 0; j < n * 8; j++) s[j] = x + j / 8; }
            t0 = MT;
            switch (k)
            {
                case WB_INVAL: EACH { cctl(1, d + i * 32); cctl(0, d + i * 32); } break;
                case WB_WBINVAL: EACH { cctl(1, d + i * 32); cctl(2, d + i * 32); } break;
                case TWICE: EACH { cctl(2, d + i * 32); cctl(2, d + i * 32); } break;
                case WB_ONLY: EACH cctl(1, d + i * 32); break;
                case GAP: EACH { cctl(2, d + i * 32); wait(45); } break;
                case READBACK: EACH { cctl(2, d + i * 32); (void)B(0); } break;
                case NOP: EACH { cctl(2, d + i * 32); __asm__ volatile(".rept 16\n\tnop\n\t.endr"); } break;
                case AWAY: EACH cctl(1, d + i * 32); EACH cctl(2, d + i * 32); break;
                case FORGET: case FORGET_ALONE: EACH cctl(0, d + i * 32); break;
                default: EACH cctl(2, d + i * 32);
            }
            cost += MT - t0;
            EACH cctl(1, a + i * 32);
            wait(1500);
            copy(d, a, n); copy(e, d, n);               /* (e: what's in memory now, as she sees it) */
            EACH mem += u[i * 8] != x + i;
            EACH seen += t[i * 8] != x + i;             /* as the CPU sees it */
            __asm__ volatile("fence"); copy(e, d, n); __asm__ volatile("fence");
            EACH left += u[i * 8] != x + i;             /* written over hers by the fence: still changed in the cache */
            Enable();
        }
        printf("stale: %-32s of %lu lines: %5lu wrong in memory, %5lu the CPU sees old, %5lu written over hers later; %lu ns a line\n", name[k], (unsigned long)(rounds * n), (unsigned long)mem, (unsigned long)seen, (unsigned long)left,
            (unsigned long)(cost * 672ULL / 100 / rounds / n));
    }
    Disable(); printf("stale: after a command the address register goes on by %ld\n", (long)({ ULONG v; cctl(1, d); __asm__ volatile("csrr %0, 0x7cb" : "=r"(v)); v - d; })); Enable();
    FreeMem(m, 4 * 65536); return 0;
}
