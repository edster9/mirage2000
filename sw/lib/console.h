/* ============================================================================
 * Mirage 2000 — the serial console (sw/lib/console.h)
 * ============================================================================
 * Printing on the serial port, without a C library: the boot ROM and Kickstart
 * both use these. (No printf: each function prints one kind of thing.)
 * ============================================================================ */
#ifndef M2K_CONSOLE_H
#define M2K_CONSOLE_H

#include <stdint.h>

void con_putc(char c);              /* one byte (waits for room in the UART's FIFO) */
void con_puts(const char *s);       /* a string; '\n' becomes CR LF for terminals */
void con_hex(uint32_t v, int digits);   /* hexadecimal, `digits` digits, no "0x" */
void con_dec(uint32_t v);           /* decimal */
void con_num(uint32_t v);           /* decimal with thousands separators: 12,345 */
int  con_getc(void);                /* a received byte, or -1 if none is waiting */

/* Everything con_putc sends also goes here, if set (Kickstart: its screen). */
extern void (*con_echo)(char c);

#endif
