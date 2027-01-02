/* Lines, circles and single pixels: every one compared with the formula (the Amiga's blitter's, as AROS draws them): in all
   directions, patterned, inverting, and partly outside the bitmap. Then how long they take.    linecheck [drawings] [seed]  */
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <graphics/gfxmacros.h>
#include <graphics/rpattr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 300
#define H 200
static ULONG model[W * H], got[W * H], fg, bg; static int mode;
static ULONG us(void) { return *(volatile ULONG *)0xE6000000 / 149; }
static void plot(int x, int y, int on)
{
    ULONG *p = &model[y * W + x];
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    if (mode & COMPLEMENT) { if (on) *p ^= 0xFFFFFF; }
    else if (on) *p = fg;
    else if (mode & JAM2) *p = bg;
}
static void line(int x1, int y1, int x2, int y2, UWORD pat)
{
    LONG dx = abs(x2 - x1), dy = abs(y2 - y1), s1 = x2 > x1 ? 1 : -1, s2 = y2 > y1 ? 1 : -1, t = 1, d, i; UWORD bit = 0x8000;
    if (dx < dy) { d = dx; dx = dy; dy = d; t = 0; }
    for (d = 2 * dy - dx, i = 0; i <= dx; i++)
    {
        plot(x1, y1, (pat & bit) != 0); if (!(bit >>= 1)) bit = 0x8000;
        if (d < 0) { if (t) x1 += s1; else y1 += s2; d += 2 * dy; } else { x1 += s1; y1 += s2; d += 2 * (dy - dx); }
    }
}
static void four(int mx, int my, int x, int y) { plot(mx + x, my + y, 1); plot(mx + x, my - y, 1); plot(mx - x, my + y, 1); plot(mx - x, my - y, 1); }   /* (on an axis twice, as AROS) */
static void ellipse(int mx, int my, int rx, int ry)
{
    LONG x = rx, y = 0, t1 = rx * rx, t2 = t1 * 2, t3 = t2 * 2, t4 = ry * ry, t5 = t4 * 2, t6 = t5 * 2, t7 = rx * t5, t8 = t7 * 2, t9 = 0, d1 = t2 - t7 + (t4 >> 1), d2 = (t1 >> 1) - t8 + t5;
    while (d2 < 0) { four(mx, my, x, y); y++; t9 += t3; if (d1 < 0) { d1 += t9 + t2; d2 += t9; } else { x--; t8 -= t6; d1 += t9 + t2 - t8; d2 += t9 + t5 - t8; } }
    do { four(mx, my, x, y); x--; t8 -= t6; if (d2 < 0) { y++; t9 += t3; d2 += t9 + t5 - t8; } else d2 += t5 - t8; } while (x >= 0);
}
int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 2000, i, k, j, bad = 0, wrong = 0, count[3] = { 0, 0, 0 }; ULONG s = argc > 2 ? atoi(argv[2]) : 1, t; struct Screen *scr = LockPubScreen(NULL); struct RastPort rp;
    static const ULONG modes[] = { JAM1, JAM2, COMPLEMENT, JAM1 }; static const int len[] = { 2, 5, 10, 25, 50, 100, 200 };
#define R(m) (s = s * 1664525 + 1013904223, (int)(((UQUAD)s * (ULONG)(m)) >> 32))
    InitRastPort(&rp); rp.BitMap = AllocBitMap(W, H, 24, 0, scr->RastPort.BitMap);
    SetRPAttrs(&rp, RPTAG_PenMode, FALSE, RPTAG_FgColor, 0, TAG_DONE); RectFill(&rp, 0, 0, W - 1, H - 1);
    for (i = 0; i < n && wrong < 5; i++)
    {
        int x1 = R(W + 80) - 40, y1 = R(H + 80) - 40, x2 = R(W + 80) - 40, y2 = R(H + 80) - 40; UWORD pat = R(3) ? 0xFFFF : R(65536);
        fg = R(1 << 24); bg = R(1 << 24); mode = modes[R(4)]; k = R(3); count[k]++;
        SetRPAttrs(&rp, RPTAG_PenMode, FALSE, RPTAG_FgColor, fg, RPTAG_BgColor, bg, TAG_DONE); SetDrMd(&rp, mode);
        if (!R(8)) { x2 = x1 + R(7) - 3; y2 = y1 + R(7) - 3; } if (!R(8)) y2 = y1; if (!R(8)) x2 = x1;
        if (k == 0) { SetDrPt(&rp, pat); Move(&rp, x1, y1); Draw(&rp, x2, y2); SetDrPt(&rp, 0xFFFF); line(x1, y1, x2, y2, pat); }
        else if (k == 1) { int rx = 1 + R(90), ry = R(3) ? rx : 1 + R(90); DrawEllipse(&rp, x1, y1, rx, ry); ellipse(x1, y1, rx, ry); }
        else for (j = 0; j < 20; j++) { int x = R(W), y = R(H); WritePixel(&rp, x, y); model[y * W + x] = fg; }       /* (in every mode) */
        ReadPixelArray(got, 0, 0, W * 4, &rp, 0, 0, W, H, RECTFMT_BGRA32);
        for (bad = 0, j = 0; j < W * H; j++) if ((got[j] ^ model[j]) & 0xFFFFFF && !bad++)
            printf("drawing %d: %s %d,%d %d,%d pattern %04x mode %d: %d,%d is %06lx for %06lx\n", i, k == 0 ? "line" : k == 1 ? "circle" : "pixels", x1, y1, x2, y2, pat, mode, j % W, j / W, (unsigned long)got[j] & 0xFFFFFF, (unsigned long)model[j]);
        if (bad) { wrong++; for (j = 0; j < W * H; j++) model[j] = got[j] & 0xFFFFFF; }
    }
    printf("linecheck: %d lines, %d circles, %d times 20 pixels, %d wrong\n", count[0], count[1], count[2], wrong);
    SetDrMd(&rp, JAM1); printf("microseconds each, by length:");
    for (k = 0; k < 7; k++) { int l = len[k] - 1; t = us(); for (i = 0; i < 500; i++) { Move(&rp, i & 31, i & 7); Draw(&rp, (i & 31) + l, (i & 7) + l * 3 / 4); } t = us() - t; printf("  %d: %lu.%lu", len[k], (unsigned long)(t / 500), (unsigned long)(t / 50 % 10)); }
    printf("\n  across, 50: "); t = us(); for (i = 0; i < 1000; i++) { Move(&rp, i & 31, i & 127); Draw(&rp, (i & 31) + 49, i & 127); } t = us() - t; printf("%lu.%lu", (unsigned long)(t / 1000), (unsigned long)(t / 100 % 10));
    printf("  down, 50: "); t = us(); for (i = 0; i < 1000; i++) { Move(&rp, i & 127, i & 31); Draw(&rp, i & 127, (i & 31) + 49); } t = us() - t; printf("%lu.%lu", (unsigned long)(t / 1000), (unsigned long)(t / 100 % 10));
    printf("  a pixel: "); t = us(); for (i = 0; i < 2000; i++) WritePixel(&rp, i & 127, i & 63); t = us() - t; printf("%lu.%02lu", (unsigned long)(t / 2000), (unsigned long)(t / 20 % 100));
    printf("  4x4: "); t = us(); for (i = 0; i < 2000; i++) RectFill(&rp, i & 127, i & 63, (i & 127) + 3, (i & 63) + 3); t = us() - t; printf("%lu.%02lu", (unsigned long)(t / 2000), (unsigned long)(t / 20 % 100));
    printf("  16x16: "); t = us(); for (i = 0; i < 2000; i++) RectFill(&rp, i & 127, i & 63, (i & 127) + 15, (i & 63) + 15); t = us() - t; printf("%lu.%02lu\n", (unsigned long)(t / 2000), (unsigned long)(t / 20 % 100));
    FreeBitMap(rp.BitMap); UnlockPubScreen(NULL, scr); return wrong ? 5 : 0;
}
