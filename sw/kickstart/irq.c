/* ============================================================================
 * Mirage 2000 — Kickstart's interrupts (sw/kickstart/irq.c)
 * ============================================================================
 * Day 3: the CPU stops asking ("polling") and gets told. Three sources, the way
 * AROS's kernel will use them:
 *
 *   - the machine timer (the AE350's PLMT): an interrupt TICK_HZ times a second.
 *     mtime counts at our clock's speed; each tick sets mtimecmp one period further on.
 *   - Iris's VBLANK, through the PLIC (the AE350's interrupt controller): a
 *     picture has just been drawn (60 times a second).
 *   - the UART, through the PLIC: a byte has arrived. The handler moves every
 *     waiting byte into a ring buffer; the main program takes them from there.
 *
 * The PLIC: each source has a priority (0 = never), an enable bit and a pending
 * bit. The CPU gets one "machine external interrupt"; the handler asks the PLIC
 * which source it was by reading CLAIM, deals with it, and writes the number back
 * (COMPLETE) so that source can interrupt again.
 * ============================================================================ */
#include "irq.h"

#include "console.h"
#include "mirage2000.h"

volatile uint32_t irq_ticks, irq_vblanks;

/* Bytes from the UART: written by the handler, read by the program. */
#define RING 512u
static volatile uint8_t ring[RING];
static volatile uint32_t ring_in, ring_out;

#define SRC_IRIS M2K_PLIC_SOURCE(M2K_IRQ_IRIS)
#define SRC_UART M2K_PLIC_SOURCE(M2K_IRQ_UART)
#define PERIOD   (M2K_MTIME_HZ / TICK_HZ)

static uint64_t next_tick;

/* mtimecmp is 64 bits written as two halves: first make it huge, so no interrupt
 * fires between the halves, then the low half, then the real high half. */
static void set_mtimecmp(uint64_t t) {
    PLMT_MTIMECMP_HI = 0xFFFFFFFFu;
    PLMT_MTIMECMP_LO = (uint32_t)t;
    PLMT_MTIMECMP_HI = (uint32_t)(t >> 32);
}

static uint64_t read_mtime(void) {          /* the high half may tick over between reads */
    uint32_t hi, lo;
    do {
        hi = PLMT_MTIME_HI;
        lo = PLMT_MTIME_LO;
    } while (hi != PLMT_MTIME_HI);
    return (uint64_t)hi << 32 | lo;
}

/* The trap handler. GCC's "interrupt" attribute saves and restores every register
 * it uses and returns with mret. */
__attribute__((interrupt("machine"), aligned(4))) static void trap(void) {
    uint32_t cause, epc;
    __asm__ volatile ("csrr %0, mcause" : "=r"(cause));
    if (!(cause & 0x80000000u)) {              /* an exception, not an interrupt: stop, and say so */
        __asm__ volatile ("csrr %0, mepc" : "=r"(epc));
        con_puts("\n*** Kickstart: exception ");
        con_dec(cause);
        con_puts(" at 0x");
        con_hex(epc, 8);
        con_puts(": stopped.\n");
        for (;;) __asm__ volatile ("wfi");
    }
    if ((cause & 0xFF) == 7) {                 /* machine timer */
        ++irq_ticks;
        next_tick += PERIOD;
        set_mtimecmp(next_tick);
    } else if ((cause & 0xFF) == 11) {         /* machine external: ask the PLIC who */
        uint32_t src;
        while ((src = PLIC_CLAIM_M) != 0) {
            if (src == SRC_IRIS) {
                ++irq_vblanks;
                IRIS_STATUS = IRIS_VBLANK;     /* clear the flag: Iris drops its line ... */
                (void)IRIS_STATUS;             /* ... and has done so before we COMPLETE */
            } else if (src == SRC_UART) {
                uint32_t d;
                while (!((d = UART_DATA) & UART_EMPTY)) {      /* every waiting byte */
                    if (ring_in - ring_out < RING) ring[ring_in++ % RING] = (uint8_t)d;
                }
            }
            PLIC_CLAIM_M = src;                /* COMPLETE */
        }
    }
}

void irq_init(void) {
    __asm__ volatile ("csrw mtvec, %0" :: "r"(&trap));        /* direct mode: every trap to trap() */

    next_tick = read_mtime() + PERIOD;
    set_mtimecmp(next_tick);

    PLIC_PRIORITY(SRC_IRIS) = 1;
    PLIC_PRIORITY(SRC_UART) = 2;               /* the keyboard can't wait as long as the screen */
    PLIC_ENABLE_M = (1u << SRC_IRIS) | (1u << SRC_UART);
    PLIC_THRESHOLD_M = 0;
    IRIS_STATUS = IRIS_VBLANK;
    IRIS_IRQEN = 1;
    UART_IRQEN = UART_RX_READY;                /* "a byte is waiting" */

    __asm__ volatile ("csrs mie, %0" :: "r"((1u << 7) | (1u << 11)));   /* MTIE, MEIE */
    __asm__ volatile ("csrs mstatus, %0" :: "r"(1u << 3));              /* MIE: interrupts on */
}

int irq_getc(void) {
    if (ring_out == ring_in) return -1;
    return ring[ring_out++ % RING];
}
