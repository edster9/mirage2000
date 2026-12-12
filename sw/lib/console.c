/* ============================================================================
 * Mirage 2000 — the serial console (sw/lib/console.c)
 * ============================================================================ */
#include "console.h"

#include "mirage2000.h"

void (*con_echo)(char c);

void con_putc(char c) {
    while (!(UART_STATUS & UART_TX_READY)) {}   /* wait for room in the transmit FIFO */
    UART_DATA = (uint8_t)c;
    if (con_echo) con_echo(c);
}

void con_puts(const char *s) {
    for (; *s; ++s) {
        if (*s == '\n') con_putc('\r');         /* terminals want CR LF */
        con_putc(*s);
    }
}

void con_hex(uint32_t v, int digits) {
    for (int i = (digits - 1) * 4; i >= 0; i -= 4) con_putc("0123456789ABCDEF"[(v >> i) & 15]);
}

void con_dec(uint32_t v) {
    char buf[11];
    int n = 0;
    do { buf[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) con_putc(buf[--n]);
}

void con_num(uint32_t v) {
    char buf[14];
    int n = 0, digits = 0;
    do {
        if (digits && digits % 3 == 0) buf[n++] = ',';
        buf[n++] = (char)('0' + v % 10);
        v /= 10;
        ++digits;
    } while (v);
    while (n) con_putc(buf[--n]);
}

int con_getc(void) {
    const uint32_t d = UART_DATA;               /* one access: the byte, or "empty" */
    return (d & UART_EMPTY) ? -1 : (int)(d & 0xFF);
}
