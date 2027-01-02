/* Where does a job for Bella spend its time? She is driven directly here, without AROS's driver: the cache commands,
   the fence, the registers, and her own work by the width and the number of rows.             jobcost                 */
#include <proto/exec.h>
#include <exec/memory.h>
#include <stdio.h>
#define MT (*(volatile ULONG *)0xE6000000)
#define B(r) (*(volatile ULONG *)(0xEF060000 + (r)))
#define STRIDE 3840
static inline void cctl(ULONG c, ULONG a) { __asm__ volatile("csrw 0x7cb, %0\n\tcsrw 0x7cc, %1" : : "r"(a), "r"(c) : "memory"); }
static inline void fence(void) { __asm__ volatile("fence" : : : "memory"); }
static void done(void) { ULONG s; do s = B(0); while ((s & 1) || ((s >> 4) & 15) != 7); }
static void lines(ULONG c, ULONG a, ULONG bytes, ULONG rows) { ULONG l; for (; rows; rows--, a += STRIDE) for (l = a & ~31UL; l < a + bytes; l += 32) cctl(c, l); }
static void job(ULONG dst, ULONG src, ULONG bytes, ULONG rows)
{
    B(0x40) = dst; B(0x44) = (ULONG)STRIDE << 16 | STRIDE; B(0x48) = rows << 16 | bytes / 4;
    if (src) B(0x4C) = src; else B(0x50) = 0x123456;
    B(0x74) = 2 << 5 | (src ? 1 : 0);
}
#define NS(t, n) (unsigned long)((t) * 672ULL / 100 / (n))
#define TIME(n, what) ({ ULONG t_, i_; Disable(); t_ = MT; for (i_ = 0; i_ < (n); i_++) { what; } t_ = MT - t_; Enable(); NS(t_, n); })
int main(void)
{
    static const UWORD width[] = { 16, 32, 64, 128, 256, 512, 1024, 2048, 3840 }, height[] = { 1, 4, 16, 32, 64 };
    UBYTE *m = AllocMem(STRIDE * 300 + 64, MEMF_FAST); ULONG a = ((ULONG)m + 31) & ~31UL, b = a + STRIDE * 150, w, h, k; volatile ULONG x;
    if (!m) return 20;
    lines(2, a, STRIDE, 299); fence();
    printf("ns: reading a register %lu, writing one %lu, ", TIME(100, x = B(0)), TIME(100, B(0x50) = 0)); (void)x;
    printf("fence %lu, fence after one written word %lu, ", TIME(100, fence()), TIME(100, *(volatile ULONG *)a = i_; fence()));
    printf("a line's command %lu\n", TIME(20, lines(2, a, 128, 32)) / 128);
    printf("a 32 x 32 box: cache lines %lu, with fence %lu, ", TIME(20, lines(2, a, 128, 32)), TIME(20, lines(2, a, 128, 32); fence()));
    printf("... written by the CPU before %lu, ", ({ ULONG r, c, t, s = 0; for (k = 0; k < 20; k++) { for (r = 0; r < 32; r++) for (c = 0; c < 32; c++) ((ULONG *)(a + r * STRIDE))[c] = k;
        Disable(); t = MT; lines(2, a, 128, 32); fence(); s += MT - t; Enable(); } NS(s, 20); }));
    printf("registers %lu\n", ({ ULONG t, s = 0; for (k = 0; k < 20; k++) { Disable(); t = MT; job(a, 0, 128, 32); s += MT - t; done(); Enable(); } NS(s, 20); }));
    for (k = 0; k < 2; k++)
    {
        printf("\n%s, ns a job, alone (and one after the other, MB/s)\n  bytes", k ? "copying" : "filling");
        for (h = 0; h < 5; h++) printf("  %10u rows    ", height[h]);
        for (w = 0; w < 9; w++)
        {
            printf("\n  %5u", width[w]);
            for (h = 0; h < 5; h++)
            {
                ULONG one = TIME(10, job(a, k ? b : 0, width[w], height[h]); done()), many, i, t;
                Disable(); t = MT; for (i = 0; i < 28; i++) { while (((B(0) >> 4) & 15) == 0) {} job(a + (i & 1) * 32 * STRIDE, k ? b : 0, width[w], height[h]); } done(); t = MT - t; Enable();
                many = NS(t, 28);
                printf("  %6lu (%6lu %4lu)", (unsigned long)one, (unsigned long)many, (unsigned long)(width[w] * height[h] * 1000UL / many));
            }
        }
        printf("\n");
    }
    lines(2, a, STRIDE, 299); FreeMem(m, STRIDE * 300 + 64); return 0;
}
