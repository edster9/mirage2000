/* ============================================================================
 * Mirage 2000 — Kickstart's interrupts (sw/kickstart/irq.h)
 * ============================================================================ */
#ifndef M2K_IRQ_H
#define M2K_IRQ_H

#include <stdint.h>

#define TICK_HZ 100u                       /* the timer interrupt's rate */

extern volatile uint32_t irq_ticks;        /* timer interrupts since irq_init() */
extern volatile uint32_t irq_vblanks;      /* Iris VBLANK interrupts since irq_init() */

void irq_init(void);                       /* the trap handler, the timer, the PLIC: on */
int  irq_getc(void);                       /* a byte the UART interrupt received, or -1 */

#endif
