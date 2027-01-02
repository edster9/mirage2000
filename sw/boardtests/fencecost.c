/* What does a cache command or a `fence` do to the rest of the CPU's data cache? 8 KB are read into it, some of it is
   written, the command runs, and the 8 KB are read again: fast if they're still there.       fencecost               */
#include <proto/exec.h>
#include <exec/memory.h>
#include <stdio.h>
#define MT (*(volatile ULONG *)0xE6000000)
static inline void cctl(ULONG c, ULONG a) { __asm__ volatile("csrw 0x7cb, %0\n\tcsrw 0x7cc, %1" : : "r"(a), "r"(c) : "memory"); }
static ULONG sum(volatile ULONG *p, ULONG lines) { ULONG s = 0, i; for (i = 0; i < lines; i++) s += p[i * 8]; return s; }
static ULONG a, b, c;                   /* 8 KB to keep; 32 lines for the commands; a word elsewhere */
static void none(void) { }
static void f_all(void) { __asm__ volatile("fence" : : : "memory"); }
static void f_ww(void) { __asm__ volatile("fence w,w" : : : "memory"); }
static void f_wo(void) { __asm__ volatile("fence w,o" : : : "memory"); }
static void f_rr(void) { __asm__ volatile("fence r,r" : : : "memory"); }
static void f_oo(void) { __asm__ volatile("fence o,o" : : : "memory"); }
static void l_wb(void) { ULONG i; for (i = 0; i < 32; i++) cctl(1, b + i * 32); }
static void l_wbinv(void) { ULONG i; for (i = 0; i < 32; i++) cctl(2, b + i * 32); }
static void all_wb(void) { cctl(7, 0); }
static void all_wbinv(void) { cctl(6, 0); }
static void own(void) { ULONG i; for (i = 0; i < 256; i++) cctl(1, a + i * 32); }
static const struct { const char *name; void (*f)(void); } t[] = { {"nothing", none}, {"fence", f_all}, {"fence w,w", f_ww}, {"fence w,o", f_wo}, {"fence r,r", f_rr}, {"fence o,o", f_oo},
    {"32 lines written back", l_wb}, {"32 lines back, forgotten", l_wbinv}, {"all written back", all_wb}, {"all back, forgotten", all_wbinv}, {"its own 256 lines back", own} };
int main(void)
{
    UBYTE *m = AllocMem(65536, MEMF_FAST); ULONG k, d, i, r, t0, t1, t2, x = 0; static const UWORD dirty[] = { 0, 1, 32, 256 };
    if (!m) return 20;
    a = ((ULONG)m + 31) & ~31UL; b = a + 16384; c = a + 32768;
    printf("ns: the command, and reading 8 KB again, by how many of its 256 lines were changed\n");
    for (k = 0; k < sizeof t / sizeof t[0]; k++)
    {
        printf("  %-26s", t[k].name);
        for (d = 0; d < 4; d++)
        {
            ULONG cmd = 0, again = 0;
            for (r = 0; r < 20; r++)
            {
                Disable(); cctl(6, 0); x += sum((ULONG *)a, 256); x += sum((ULONG *)a, 256);
                for (i = 0; i < dirty[d]; i++) ((volatile ULONG *)a)[i * 8 + 1] = r;
                t0 = MT; t[k].f(); t1 = MT; x += sum((ULONG *)a, 256); t2 = MT; Enable();
                cmd += t1 - t0; again += t2 - t1;
            }
            printf("  %3u: %6lu %6lu", dirty[d], (unsigned long)(cmd * 336ULL / 1000), (unsigned long)(again * 336ULL / 1000));
        }
        printf("\n");
    }
    printf("writing back n changed lines, ns:");
    for (k = 1; k <= 24; k++)
    {
        ULONG all = 0;
        for (r = 0; r < 20; r++)
        {
            Disable(); for (i = 0; i < k; i++) ((volatile ULONG *)a)[i * 8] = r;
            for (t0 = MT; MT - t0 < 1000;) {} 
            t0 = MT; for (i = 0; i < k; i++) cctl(1, a + i * 32); all += MT - t0; Enable();
        }
        printf(" %lu", (unsigned long)(all * 336ULL / 1000));
    }
    printf("\n");
    FreeMem(m, 65536); return x == 12345;
}
