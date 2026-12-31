/* The CPU's interrupt pins: does the AE350's PLIC ever lose a line that goes up? (docs/ae350-notes.md, "Interrupts")
   Iris's line (0) is made by hand, 20,000 times: her VBLANK flag stays set, and IRQEN moves the line.
   Interrupts are off and the PLIC is asked by hand. STUCK has to be 0. */
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#define R(a) (*(volatile ULONG *)(a))
#define STATUS R(0xEF040024)
#define IRQEN  R(0xEF040028)
#define CLAIM  R(0xE4200004)
#define PEND   R(0xE4001000)
#define NOW    R(0xE6000000)                        /* 148.75 a us */
static inline ULONG meip(void) { ULONG v; __asm__ volatile("csrr %0, mip" : "=r"(v)); return v >> 11 & 1; }
static inline void sync_(void) { __asm__ volatile("fence iorw, iorw" ::: "memory"); }
static void ticks(ULONG n) { ULONG t = NOW; while (NOW - t < n) {} }
static ULONG seed = 1;
static ULONG rnd(void) { seed = seed * 1664525 + 1013904223; return seed >> 16; }


#define N 20000
#define ENA R(0xE4002000)
#define PRIO(n) R(0xE4000000 + 4 * (n))
int main(void)
{
    ULONG i;
    {
        ULONG first = 0, stuck = 0, cured = 0, t, c, s = 4, old;
        Disable();
        old = ENA; ENA = 0;
        IRQEN = 0; (void)IRQEN; ticks(300);
        PRIO(s) = 1; ENA = 1UL << s; CLAIM = s; CLAIM = s;
        t = NOW; while (!(STATUS & 1) && NOW - t < 5000000) {}
        for (i = 0; i < N; i++)
        {
            ticks(rnd() % 100);
            IRQEN = 1; (void)IRQEN;
            t = NOW; while (!meip() && NOW - t < 600) {}
            if (!meip()) { stuck++; for (c = 0; c < 8 && !meip(); c++) { CLAIM = s; ticks(100); } if (meip()) cured++; }
            ticks(rnd() % 20);
            c = CLAIM; if (c != s) first++;
            IRQEN = 0; (void)IRQEN; ticks(60); CLAIM = s; ticks(30);
        }
        IRQEN = 0; (void)IRQEN; ticks(300); CLAIM = s; ticks(100); ENA = 0; ENA = old; CLAIM = 4; CLAIM = 4;
        STATUS = 1; (void)STATUS; IRQEN = 1; (void)IRQEN;
        Enable();
        printf("irqpins: claimed another: %lu, STUCK: %lu of %d (freed by a second COMPLETE: %lu)\n",
            (unsigned long)first, (unsigned long)stuck, N, (unsigned long)cured);
    }
    return 0;
}
