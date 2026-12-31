/* Copies within the screen, right after WaitTOF() and not: every pixel compared with the same move in memory */
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <intuition/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 760
#define H 480
struct Library *CyberGfxBase;
static ULONG seed = 7;
static ULONG rnd(ULONG n) { seed = seed * 1664525 + 1013904223; return (seed >> 8) % n; }
int main(int argc, char **argv)
{
    ULONG n = argc > 1 ? atoi(argv[1]) : 60, i, bad = 0, down = 0; int x, y;
    ULONG *want = AllocMem(W * H * 4, MEMF_FAST), *got = AllocMem(W * H * 4, MEMF_FAST);
    struct Window *w = OpenWindowTags(NULL, WA_Left, 10, WA_Top, 20, WA_InnerWidth, W, WA_InnerHeight, H, WA_Borderless, TRUE, WA_Activate, FALSE, TAG_DONE);
    CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 0);
    if (!w || !want || !got || !CyberGfxBase) { printf("no window or memory\n"); return 20; }
    for (i = 0; i < W * H; i++) want[i] = (rnd(1 << 24)) | 0xFF000000;
    WritePixelArray(want, 0, 0, W * 4, w->RPort, 0, 0, W, H, RECTFMT_ARGB);
    ReadPixelArray(want, 0, 0, W * 4, w->RPort, 0, 0, W, H, RECTFMT_ARGB);     /* (as the screen keeps them) */
    for (i = 0; i < n; i++)
    {
        int ww = 1 + rnd(W), hh = i & 1 ? 200 + rnd(H - 200) : 1 + rnd(H), sx = rnd(W - ww + 1), sy = rnd(H - hh + 1), dx = rnd(W - ww + 1), dy = rnd(H - hh + 1);
        if (i % 3 == 0 && sy + hh < H) dy = sy + 1 + rnd(H - hh - sy < 40 ? H - hh - sy : 40);     /* a little down */
        if (dy > sy && dy < sy + hh) down++;
        if (i % 4) WaitTOF();
        BltBitMap(w->RPort->BitMap, w->LeftEdge + sx, w->TopEdge + sy, w->RPort->BitMap, w->LeftEdge + dx, w->TopEdge + dy, ww, hh, 0xC0, 0xFF, NULL);
        if (dy > sy) for (y = hh - 1; y >= 0; y--) memmove(want + (dy + y) * W + dx, want + (sy + y) * W + sx, ww * 4);
        else for (y = 0; y < hh; y++) memmove(want + (dy + y) * W + dx, want + (sy + y) * W + sx, ww * 4);
        ReadPixelArray(got, 0, 0, W * 4, w->RPort, 0, 0, W, H, RECTFMT_ARGB);
        for (x = 0; x < W * H && got[x] == want[x]; x++) {}
        if (x < W * H) { if (bad++ < 5) printf("move %lu: %dx%d from %d,%d to %d,%d: wrong at %d,%d\n", (unsigned long)i, ww, hh, sx, sy, dx, dy, x % W, x / W); CopyMem(got, want, W * H * 4); }
    }
    printf("movecheck: %lu moves (%lu down over themselves), %lu wrong\n", (unsigned long)n, (unsigned long)down, (unsigned long)bad);
    CloseWindow(w); FreeMem(want, W * H * 4); FreeMem(got, W * H * 4); CloseLibrary(CyberGfxBase);
    return 0;
}
