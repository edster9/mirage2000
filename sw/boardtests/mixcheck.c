/* Mixing colours, through AROS's own functions: random see-through pictures, smooth text, faint bitmaps and pictures with their
   bytes in another order, on the screen and in a bitmap; every pixel compared with the formula. Then how long small ones
   take.      mixcheck [n] [seed]                                                                                    */
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <graphics/rpattr.h>
#include <intuition/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 400
#define H 200
struct Library *CyberGfxBase;
static ULONG seed = 7;
static ULONG rnd(ULONG n) { seed = seed * 1664525 + 1013904223; return (ULONG)(((UQUAD)seed * n) >> 32); }
static ULONG us(void) { ULONG h, l; do { h = *(volatile ULONG *)0xE6000004UL; l = *(volatile ULONG *)0xE6000000UL; } while (h != *(volatile ULONG *)0xE6000004UL);
    return (ULONG)((((UQUAD)h << 32) | l) * 100 / 14875); }
static int part(int a, int v) { int t = a * v; return (t + (t >> 8) + 0x80) >> 8; }
static int times(int a, int o) { int v = a * o + 127; return (v + (v >> 8)) >> 8; }
static UBYTE src[(W + 8) * (H + 1) * 4], want[W * H * 4], got[W * H * 4];          /* bytes: A R G B */

int main(int argc, char **argv)
{
    ULONG n = argc > 1 ? atoi(argv[1]) : 200, i, bad = 0, wrong_kind[6] = {0};
    static const char *kinds[6] = {"see-through pictures", "... with an opacity", "smooth text", "smooth text on a colour", "faint bitmaps", "other byte orders"};
    struct Window *w = OpenWindowTags(NULL, WA_Left, 10, WA_Top, 20, WA_InnerWidth, W, WA_InnerHeight, H, WA_Borderless, TRUE, WA_Activate, FALSE, TAG_DONE);
    struct BitMap *bm = NULL, *from = NULL; struct RastPort mem, frp;
    if (argc > 2) seed = atoi(argv[2]);
    CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 0);
    if (!w || !CyberGfxBase) { printf("no window\n"); return 20; }
    bm = AllocBitMap(W, H, 24, BMF_MINPLANES, w->RPort->BitMap); from = AllocBitMap(W, H, 24, BMF_MINPLANES, w->RPort->BitMap);
    if (!bm || !from) { printf("no bitmap\n"); return 20; }
    InitRastPort(&mem); mem.BitMap = bm; InitRastPort(&frp); frp.BitMap = from;
    printf("the screen: %lu bits, format %lu\n", (unsigned long)GetCyberMapAttr(w->RPort->BitMap, CYBRMATTR_DEPTH), (unsigned long)GetCyberMapAttr(w->RPort->BitMap, CYBRMATTR_PIXFMT));
    for (i = 0; i < n; i++)
    {
        struct RastPort *rp = i & 1 ? w->RPort : &mem;
        int kind = rnd(6), small = rnd(2), ww = 1 + rnd(small ? 30 : W), hh = 1 + rnd(small ? 20 : H / 2), x0 = rnd(W - ww + 1), y0 = rnd(H - hh + 1), x, y, c, wrong = 0;
        ULONG o = kind == 1 || kind == 4 ? rnd(256) : 255, fg = rnd(1 << 24), bg = rnd(1 << 24), off = rnd(8), mod = (W + 8) * 4, l, r;
        if (i % 10 < 2)                         /* a new picture, on both */
        {
            for (l = 0; l < W * H; l++) { r = rnd(1 << 24); want[4 * l] = 0; want[4 * l + 1] = r >> 16; want[4 * l + 2] = r >> 8; want[4 * l + 3] = r; }
        }
        WritePixelArray(want, 0, 0, W * 4, rp, 0, 0, W, H, RECTFMT_ARGB);
        for (l = 0; l < ww * hh + 64; l++)
        {
            ULONG at = (l / ww) * mod + (l % ww + off) * 4;
            if (at + 4 > sizeof src) break;
            r = rnd(0xFFFFFFFF); *(ULONG *)(src + at) = r;
            if ((r & 0x300) == 0) src[at] = r & 0x400 ? 255 : 0;
        }
        if (kind == 0 || kind == 1) WritePixelArrayAlpha(src, off, 0, mod, rp, x0, y0, ww, hh, o << 24 | 0xFFFFFF);
        else if (kind == 2 || kind == 3)
        {
            SetRPAttrs(rp, RPTAG_PenMode, FALSE, RPTAG_DrMd, kind == 2 ? JAM1 : JAM2, RPTAG_FgColor, fg, RPTAG_BgColor, bg, TAG_DONE);
            BltTemplateAlpha(src, off, mod, rp, x0, y0, ww, hh);
        }
        else if (kind == 4)
        {
            WritePixelArray(src, off, 0, mod, &frp, 0, 0, ww, hh, RECTFMT_ARGB);
            BltBitMapAlpha(from, 0, 0, rp->BitMap, x0 + (rp == &mem ? 0 : w->LeftEdge), y0 + (rp == &mem ? 0 : w->TopEdge), ww, hh, o);
        }
        else WritePixelArray(src, off, 0, mod, rp, x0, y0, ww, hh, fg & 1 ? RECTFMT_RGBA : RECTFMT_BGRA32);
        for (y = 0; y < hh; y++) for (x = 0; x < ww; x++)
        {
            UBYTE *d = want + ((y0 + y) * W + x0 + x) * 4, *s = src + y * mod + (x + off) * 4;
            int a = kind < 2 ? (o == 255 ? s[0] : times(s[0], o)) : kind < 4 ? src[y * mod + x + off] : kind == 4 ? (int)o : 255;
            if (!a && kind != 3) continue;
            for (c = 1; c < 4; c++)
            {
                int v = kind == 2 || kind == 3 ? (UBYTE)(fg >> (24 - 8 * c)) : kind < 5 ? s[c] : fg & 1 ? s[c - 1] : s[3 - c];
                int there = kind == 3 ? (UBYTE)(bg >> (24 - 8 * c)) : d[c];
                d[c] = there + part(a, v - there);
            }
        }
        ReadPixelArray(got, 0, 0, W * 4, rp, 0, 0, W, H, RECTFMT_ARGB);
        for (l = 0; l < W * H; l++) for (c = 1; c < 4; c++)
        {
            int e = got[4 * l + c] - want[4 * l + c];
            if (kind == 3 && e >= -2 && e <= 2) continue;       /* (the CPU's version divides by 256 here: 1 or 2 less) */
            if (e) { if (!wrong++ && bad < 6) printf("%lu: %s, %dx%d at %d,%d, opacity %lu, on %s: at %lu,%lu %d, should be %d\n", (unsigned long)i, kinds[kind], ww, hh, x0, y0, (unsigned long)o,
                                                   i & 1 ? "the screen" : "a bitmap", (unsigned long)(l % W), (unsigned long)(l / W), got[4 * l + c], want[4 * l + c]); }
        }
        if (wrong) { bad++; wrong_kind[kind]++; }
        for (l = 0; l < W * H; l++) memcpy(want + 4 * l + 1, got + 4 * l + 1, 3);
    }
    printf("mixcheck: %lu drawings, %lu wrong", (unsigned long)n, (unsigned long)bad);
    for (i = 0; i < 6; i++) if (wrong_kind[i]) printf("; %s: %lu", kinds[i], (unsigned long)wrong_kind[i]);
    printf("\nmicroseconds each:   picture  smooth text  other order\n");
    {
        static const UBYTE size[][2] = {{4, 4}, {6, 7}, {7, 7}, {8, 8}, {12, 8}, {16, 16}, {32, 32}, {64, 16}, {128, 128}};
        for (i = 0; i < sizeof size / 2; i++)
        {
            ULONG k, t, kind; int ww = size[i][0], hh = size[i][1];
            printf("   %3d x %3d      ", ww, hh);
            SetRPAttrs(w->RPort, RPTAG_PenMode, FALSE, RPTAG_DrMd, JAM1, RPTAG_FgColor, 0x123456, TAG_DONE);
            for (kind = 0; kind < 3; kind++)
            {
                t = us();
                for (k = 0; k < 400; k++)
                    if (kind == 0) WritePixelArrayAlpha(src, 0, 0, (W + 8) * 4, w->RPort, k * 7 % (W - ww), k * 5 % (H - hh), ww, hh, 0xFFFFFFFF);
                    else if (kind == 1) BltTemplateAlpha(src, 0, W + 8, w->RPort, k * 7 % (W - ww), k * 5 % (H - hh), ww, hh);
                    else WritePixelArray(src, 0, 0, (W + 8) * 4, w->RPort, k * 7 % (W - ww), k * 5 % (H - hh), ww, hh, RECTFMT_ARGB);
                t = (us() - t) / 40;
                printf("%6lu.%lu", (unsigned long)(t / 10), (unsigned long)(t % 10));
            }
            printf("\n");
        }
    }
    FreeBitMap(bm); FreeBitMap(from); CloseWindow(w); CloseLibrary(CyberGfxBase);
    return 0;
}
