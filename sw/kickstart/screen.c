/* ============================================================================
 * Mirage 2000 — Kickstart's screen console (sw/kickstart/screen.c)
 * ============================================================================
 * Text on Iris, drawn by the CPU (there's no text mode: like the Amiga, every
 * letter is pixels in a bitmap). The screen: 960 x 540, 4 bits a pixel (16
 * colors), shown x2 to fill the 1920 x 1080 picture: 259,200 bytes of chip RAM.
 * With the 8 x 16 font that's 120 columns x 33 rows: a title bar on row 0, the
 * console on rows 1 to 32.
 *
 * Colors: Workbench 1.x's, the blue screen every Amiga owner remembers: white
 * text on blue, an orange cursor.
 *
 * One glyph row is 8 pixels x 4 bits = 32 bits: ONE word of chip RAM, so a
 * character is 16 word writes. Scrolling copies 31 rows up (about 60,000 words
 * read and written by the CPU): the blitter's job, when there is one.
 * ============================================================================ */
#include "screen.h"

#include "mirage2000.h"

extern const unsigned char font8x16[4096];

#define W        960
#define H        540
#define STRIDE   (W / 2)               /* bytes a line: 2 pixels a byte */
#define COLS     (W / 8)               /* 120 */
#define ROWS     (H / 16)              /* 33: row 0 the title bar */
#define FIRST    1                     /* the console's first row */

enum { BLUE, WHITE, BLACK, ORANGE };   /* palette entries */

static volatile uint32_t *const chip = (volatile uint32_t *)M2K_CHIPRAM_BASE;
static int col, row = FIRST;
/* What's on the screen, as characters: the cursor needs to know what it's
 * standing on (it shows that letter in orange, never erases it). */
static uint8_t text[ROWS][COLS];

/* One row of a glyph (8 pixels, bit 7 = left) as a word of 4-bit pixels: the
 * leftmost pixel goes in the high nibble of the first byte. */
static uint32_t expand(uint8_t bits, uint32_t fg, uint32_t bg) {
    uint32_t w = 0;
    for (int i = 0; i < 8; ++i) {
        const uint32_t c = (bits & (0x80u >> i)) ? fg : bg;
        w |= c << ((i >> 1) * 8 + ((i & 1) ? 0 : 4));
    }
    return w;
}

static void draw(int c, int r, uint8_t ch, uint32_t fg, uint32_t bg) {
    const unsigned char *glyph = font8x16 + ch * 16;
    volatile uint32_t *p = chip + (r * 16 * STRIDE + c * 4) / 4;
    for (int y = 0; y < 16; ++y, p += STRIDE / 4) *p = expand(glyph[y], fg, bg);
}

static void fill_rows(int r0, int r1, uint32_t color) {     /* rows r0 .. r1-1, one color */
    const uint32_t w = color * 0x11111111u;                 /* 8 pixels of it */
    for (uint32_t i = (uint32_t)r0 * 16 * STRIDE / 4; i < (uint32_t)r1 * 16 * STRIDE / 4; ++i) chip[i] = w;
}

static void cursor(int on) { draw(col, row, text[row][col], WHITE, on ? ORANGE : BLUE); }

static void newline(void) {
    col = 0;
    if (++row < ROWS) return;
    row = ROWS - 1;                                          /* scroll the console up a row */
    const uint32_t from = (FIRST + 1) * 16 * STRIDE / 4, to = FIRST * 16 * STRIDE / 4;
    const uint32_t n = (ROWS - FIRST - 1) * 16 * STRIDE / 4;
    for (uint32_t i = 0; i < n; ++i) chip[to + i] = chip[from + i];
    fill_rows(ROWS - 1, ROWS, BLUE);
    for (int r = FIRST; r < ROWS - 1; ++r)
        for (int c = 0; c < COLS; ++c) text[r][c] = text[r + 1][c];
    for (int c = 0; c < COLS; ++c) text[ROWS - 1][c] = ' ';
}

void screen_init(const char *title) {
    static const uint32_t palette[16] = {
        0x0055AA, 0xFFFFFF, 0x000022, 0xFF8800,   /* Workbench 1.x: blue, white, black, orange */
        0x777777, 0xAAAAAA, 0x44AAFF, 0xFFCC44,   /* grey, light grey, sky, gold */
        0x00AA55, 0xAA3333, 0x8855CC, 0x55DDDD,   /* green, red, purple, cyan */
        0x333333, 0xDDDDDD, 0x003366, 0x112244,   /* dark grey, near white, dark blue, night */
    };
    for (int i = 0; i < 16; ++i) IRIS_PALETTE(i) = palette[i];
    fill_rows(0, ROWS, BLUE);
    fill_rows(0, 1, WHITE);                                 /* the title bar */
    /* (the 12 lines below the last row: blue too) */
    for (uint32_t i = ROWS * 16 * STRIDE / 4; i < H * STRIDE / 4; ++i) chip[i] = 0;
    for (int c = 0; title[c] && c < COLS - 1; ++c) draw(c + 1, 0, (uint8_t)title[c], BLACK, WHITE);

    IRIS_BASE = 0;
    IRIS_STRIDE = STRIDE;
    IRIS_SIZE = (uint32_t)H << 16 | W;
    IRIS_POS = 0;
    IRIS_SCALE = 2u << 16 | 2u;
    IRIS_BORDER = 0x0055AA;
    IRIS_CONTROL = IRIS_DEPTH_4 | IRIS_ENABLE;
    for (int r = 0; r < ROWS; ++r)
        for (int c = 0; c < COLS; ++c) text[r][c] = ' ';
    col = 0;
    row = FIRST;
    cursor(1);
}

/* The mouse pointer: Iris's hardware cursor, 3 colors + transparent. Our own
 * arrow: 1 = the outline, 2 = the fill. */
static const char *const arrow[] = {
    "1",
    "11",
    "121",
    "1221",
    "12221",
    "122221",
    "1222221",
    "12222221",
    "122222221",
    "1222222221",
    "12222211111",
    "1221221",
    "121 1221",
    "11   1221",
    "1    1221",
    "      11",
};

void screen_pointer(int x, int y) {
    for (int row = 0; row < 32; ++row) {
        uint32_t w0 = 0, w1 = 0;
        if (row < (int)(sizeof arrow / sizeof arrow[0]))
            for (int c = 0; arrow[row][c]; ++c) {
                const uint32_t p = arrow[row][c] == ' ' ? 0 : (uint32_t)(arrow[row][c] - '0');
                if (c < 16) w0 |= p << (30 - 2 * c);
                else w1 |= p << (30 - 2 * (c - 16));
            }
        IRIS_CURSOR_SHAPE(2 * row) = w0;
        IRIS_CURSOR_SHAPE(2 * row + 1) = w1;
    }
    IRIS_CURSOR_COLOR(1) = 0x000022;          /* outline: near black */
    IRIS_CURSOR_COLOR(2) = 0xFFFFFF;          /* fill: white */
    IRIS_CURSOR_COLOR(3) = 0xFF8800;          /* (orange: unused by this arrow) */
    IRIS_CURSOR_POS = (uint32_t)(2 * y) << 16 | (uint32_t)(2 * x);   /* the screen is shown x2 */
    IRIS_CURSOR_CTRL = 2u << 8 | 1u;          /* x2, visible */
}

void screen_status(const char *s) {
    int n = 0;
    while (s[n]) ++n;
    for (int i = 0; i < n; ++i) draw(COLS - 1 - n + i, 0, (uint8_t)s[i], BLACK, WHITE);
}

void screen_putc(char ch) {
    cursor(0);
    if (ch == '\r') {
        col = 0;
    } else if (ch == '\n') {
        newline();
    } else if (ch == '\b') {
        if (col > 0) --col;
    } else {
        text[row][col] = (uint8_t)ch;
        draw(col, row, (uint8_t)ch, WHITE, BLUE);
        if (++col == COLS) newline();
    }
    cursor(1);
}
