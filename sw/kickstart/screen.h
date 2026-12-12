/* ============================================================================
 * Mirage 2000 — Kickstart's screen console (sw/kickstart/screen.h)
 * ============================================================================ */
#ifndef M2K_SCREEN_H
#define M2K_SCREEN_H

#include <stdint.h>

void screen_init(const char *title);   /* Iris on: the console screen, cleared, with a title bar */
void screen_putc(char c);              /* one character at the cursor (\r \n \b understood) */
void screen_status(const char *s);     /* text at the right end of the title bar */

#endif
