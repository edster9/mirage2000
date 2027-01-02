/* What does a small drawing cost, and where? The same ones in a bitmap, on the screen without a layer, and in a window.
   With core-prof.kick the profiler reports afterwards.     smallops [only this test, in a window, for 5 seconds]    */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layers.h>
#include <graphics/gfxmacros.h>
#include <graphics/rpattr.h>
#include <stdio.h>
#include <stdlib.h>
static ULONG us(void) { return *(volatile ULONG *)0xE6000000 / 149; }
static struct RastPort *rp; static int X, Y; static struct BitMap *off;
static void nothing(int i) { }
static void pen(int i) { SetAPen(rp, i & 7); }
static void rgb(int i) { SetRPAttrs(rp, RPTAG_PenMode, FALSE, RPTAG_FgColor, i, TAG_DONE); }
static void pixel(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); WritePixel(rp, x, y); }
static void r4(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); RectFill(rp, x, y, x + 3, y + 3); }
static void r16(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); RectFill(rp, x, y, x + 15, y + 15); }
static void r32(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); RectFill(rp, x, y, x + 31, y + 31); }
static void across(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); Move(rp, x, y); Draw(rp, x + 49, y); }
static void down(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); Move(rp, x, y); Draw(rp, x, y + 49); }
static void slanted(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); Move(rp, x, y); Draw(rp, x + 49, y + 30); }
static void letter(int i) { Move(rp, X + (i * 37 & 255), Y + 10 + (i * 23 & 127)); Text(rp, "A", 1); }
static void word(int i) { Move(rp, X + (i * 37 & 255), Y + 10 + (i * 23 & 127)); Text(rp, "Mirage 2000", 11); }
static void copy16(int i) { int x = X + (i * 37 & 255), y = Y + (i * 23 & 127); BltBitMapRastPort(off, 0, 0, rp, x, y, 16, 16, 0xC0); }
static void layer(int i) { if (rp->Layer) { LockLayerRom(rp->Layer); UnlockLayerRom(rp->Layer); } }
static const struct { const char *name; void (*f)(int); } test[] = { {"nothing", nothing}, {"lock layer", layer}, {"SetAPen", pen}, {"colour", rgb}, {"pixel", pixel}, {"4x4", r4}, {"16x16", r16}, {"32x32", r32}, {"across 50", across}, {"down 50", down},
    {"slanted 50", slanted}, {"1 letter", letter}, {"11 letters", word}, {"copy 16x16", copy16} };
#define N (sizeof test / sizeof test[0])
int main(int argc, char **argv)
{
    struct Screen *scr = LockPubScreen(NULL); struct RastPort a, b; struct Window *w = OpenWindowTags(NULL, WA_Left, 300, WA_Top, 100, WA_Width, 420, WA_Height, 260, WA_Title, (IPTR)"smallops", WA_Activate, TRUE, WA_DragBar, TRUE, TAG_DONE);
    ULONG took[N][3], t; int k, j, i; off = AllocBitMap(420, 260, 24, 0, scr->RastPort.BitMap);
    InitRastPort(&a); a.BitMap = off; InitRastPort(&b); b.BitMap = scr->RastPort.BitMap; SetFont(&a, w->RPort->Font); SetFont(&b, w->RPort->Font); Delay(50);
    if (argc > 1)
    {
        k = atoi(argv[1]) % N; rp = w->RPort; X = 20; Y = 30; t = us(); for (i = 0; us() - t < 5000000; i++) test[k].f(i);
        printf("%s: %d in 5 s\n", test[k].name, i);
    }
    else
    {
        for (k = 0; k < N; k++) for (j = 0; j < 3; j++)
        {
            rp = j == 0 ? &a : j == 1 ? &b : w->RPort; X = j == 1 ? 320 : 20; Y = j == 1 ? 130 : 30; SetAPen(rp, 1);
            t = us(); for (i = 0; i < 2000; i++) test[k].f(i); took[k][j] = us() - t;
        }
        printf("microseconds each     bitmap  screen  window\n");
        for (k = 0; k < N; k++) { printf("  %-16s", test[k].name); for (j = 0; j < 3; j++) printf("  %3lu.%02lu", (unsigned long)(took[k][j] / 2000), (unsigned long)(took[k][j] / 20 % 100)); printf("\n"); }
    }
    CloseWindow(w); FreeBitMap(off); UnlockPubScreen(NULL, scr); return 0;
}
