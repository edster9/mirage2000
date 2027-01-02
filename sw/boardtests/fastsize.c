/* A drawer window sized narrow and wide quickly, as with an impatient mouse: is everything drawn in the end? After each round the
   window goes back to one size and is compared with what it looked like there after a slow change. Stops at the first
   difference, so that a screenshot shows it.      fastsize [drawer] [rounds] [ms between sizes] [seed]              */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/wb.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static ULONG us(void) { ULONG h, l; do { h = *(volatile ULONG *)0xE6000004UL; l = *(volatile ULONG *)0xE6000000UL; } while (h != *(volatile ULONG *)0xE6000004UL);
    return (ULONG)((((UQUAD)h << 32) | l) * 100 / 14875); }
static struct IOStdReq *io;
static void nudge(void) { struct InputEvent ie; memset(&ie, 0, sizeof ie); ie.ie_Class = IECLASS_NULL;
    io->io_Command = IND_WRITEEVENT; io->io_Data = &ie; io->io_Length = sizeof ie; DoIO((struct IORequest *)io); }
/* The mouse: moves and the button, as the USB mouse's driver sends them */
static void mouse(int code, int x, int y, int held) { struct InputEvent ie; memset(&ie, 0, sizeof ie); ie.ie_Class = IECLASS_RAWMOUSE; ie.ie_Code = code;
    ie.ie_Qualifier = IEQUALIFIER_RELATIVEMOUSE | (held ? IEQUALIFIER_LEFTBUTTON : 0); ie.ie_X = x; ie.ie_Y = y;
    io->io_Command = IND_WRITEEVENT; io->io_Data = &ie; io->io_Length = sizeof ie; DoIO((struct IORequest *)io); }
static void go(struct Screen *s, int x, int y, int held) { int i; for (i = 0; i < 200 && (s->MouseX != x || s->MouseY != y); i++) {
    int a = x - s->MouseX, b = y - s->MouseY; mouse(IECODE_NOBUTTON, a > 8 ? 8 : a < -8 ? -8 : a, b > 8 ? 8 : b < -8 ? -8 : b, held); Delay(1); } }
static struct Window *find(const char *title)
{
    struct Screen *s = LockPubScreen(NULL); struct Window *w, *r = NULL;
    for (w = s->FirstWindow; w; w = w->NextWindow) if (w->Title && !strncasecmp((char *)w->Title, title, strlen(title)) && strlen((char *)w->Title) <= strlen(title) + 1) r = w;
    UnlockPubScreen(NULL, s); return r;
}
#define X 100
#define Y 40
#define W 420
#define H 300
static void look(struct Window *w, ULONG *p) { ReadPixelArray(p, 0, 0, W * 4, w->RPort, 0, 0, W, H, RECTFMT_BGRA32); }
static void size(struct Window *w, int a, int b) { ChangeWindowBox(w, X, Y, a, b); nudge(); }

int main(int argc, char **argv)
{
    const char *drawer = argc > 1 ? argv[1] : "Mirage2000:"; int rounds = argc > 2 ? atoi(argv[2]) : 10, ms = argc > 3 ? atoi(argv[3]) : 15, r, i, x, y, strip, bad = 0;
    ULONG s = argc > 4 ? atoi(argv[4]) : 1, t, u; struct MsgPort *port = CreateMsgPort(); struct Window *w; char title[40]; int sweep = argc > 5 ? atoi(argv[5]) : 8;
    ULONG *good = AllocVec(W * H * 4, MEMF_ANY), *now = AllocVec(W * H * 4, MEMF_ANY);
    io = (struct IOStdReq *)CreateIORequest(port, sizeof *io); OpenDevice((STRPTR)"input.device", 0, (struct IORequest *)io, 0);
    strncpy(title, drawer, 39); title[39] = 0; if (title[0] && title[strlen(title) - 1] == ':') title[strlen(title) - 1] = 0;
    if (!(w = find(title))) { OpenWorkbenchObjectA((STRPTR)drawer, NULL); for (i = 0; i < 20 && !(w = find(title)); i++) Delay(25); Delay(150); }
    if (!w) { printf("no window '%s'\n", title); return 10; }
    ActivateWindow(w); size(w, W - 30, H); Delay(50); size(w, W, H); Delay(75); look(w, good);
    for (r = 0; r < rounds && !bad; r++)
    {
        int x0 = W, x1 = -1, y0 = H, y1 = -1;
        t = us();
        go(w->WScreen, w->LeftEdge + w->Width - 5, w->TopEdge + w->Height - 5, 0); mouse(IECODE_LBUTTON, 0, 0, 1); Delay(5);
        for (i = 0; us() - t < 2500000; i++)        /* there and back, 8 moves of up to 60 pixels each way, a move every `ms` */
        {
            s = s * 1664525 + 1013904223; mouse(IECODE_NOBUTTON, ((i / sweep) & 1 ? -1 : 1) * (int)(30 + (s >> 27)), (int)(s >> 20 & 7) - 3, 1);
            u = us(); while (us() - u < (ULONG)ms * 1000) {}
        }
        Delay(50);                                  /* the button still held: as it looks now, and after the same size drawn slowly */
        { int cw = w->Width < W ? w->Width : W, ch = w->Height < H ? w->Height : H, n = 0; ReadPixelArray(now, 0, 0, W * 4, w->RPort, 0, 0, cw, ch, RECTFMT_BGRA32);
          mouse(IECODE_LBUTTON | IECODE_UP_PREFIX, 0, 0, 0); Delay(50); ReadPixelArray(good, 0, 0, W * 4, w->RPort, 0, 0, cw, ch, RECTFMT_BGRA32);
          for (y = 24; y < ch - 30; y++) for (x = 0; x < cw - 22; x++) if ((now[y * W + x] ^ good[y * W + x]) & 0xFFFFFF) n++;
          if (n) printf("[%d pixels changed when the button went up] ", n); }
        {
            int fw = w->Width, fh = w->Height, cw = fw < W ? fw : W, ch = fh < H ? fh : H;      /* as he let go; then the same size again, slowly */
            Delay(75); ReadPixelArray(now, 0, 0, W * 4, w->RPort, 0, 0, cw, ch, RECTFMT_BGRA32);
            ChangeWindowBox(w, w->LeftEdge, w->TopEdge, fw + 24, fh); nudge(); Delay(60); ChangeWindowBox(w, w->LeftEdge, w->TopEdge, fw, fh); nudge(); Delay(75);
            ReadPixelArray(good, 0, 0, W * 4, w->RPort, 0, 0, cw, ch, RECTFMT_BGRA32);
            for (y = 24; y < ch - 30; y++) for (x = 0; x < cw - 22; x++) if ((now[y * W + x] ^ good[y * W + x]) & 0xFFFFFF) { bad++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
            printf("(%dx%d) ", fw, fh);
            /* (a strip that was never drawn may look the same both times: the window's own grey right of the left border) */
            for (strip = 0, y = 62; y < ch - 50; y++) if ((now[y * W + 14] & 0xFFFFFF) == 0x999999 && (now[y * W + 11] & 0xFFFFFF) == 0x999999) strip++;
            if (strip > 10) { printf("[%d grey rows at the left] ", strip); bad += strip; }
            if (bad)        /* both, side by side, on the screen: as it was, and as it should be */
            {
                struct RastPort *rp = &w->WScreen->RastPort; ChangeWindowBox(w, 0, 440, 200, 100); nudge(); Delay(75);
                WritePixelArray(now, 0, 0, W * 4, rp, 20, 60, W, H, RECTFMT_BGRA32); WritePixelArray(good, 0, 0, W * 4, rp, 480, 60, W, H, RECTFMT_BGRA32);
                printf("(%dx%d) ", fw, fh);
            }
            else
            size(w, W, H); Delay(60);
        }
        printf("round %d: %d sizes, %d pixels differ", r + 1, i, bad); if (bad) printf(", in %d..%d x %d..%d; there %06lx for %06lx", x0, x1, y0, y1, (unsigned long)now[(y0 + y1) / 2 * W + x0] & 0xFFFFFF, (unsigned long)good[(y0 + y1) / 2 * W + x0] & 0xFFFFFF);
        printf("\n");
    }
    FreeVec(good); FreeVec(now); CloseDevice((struct IORequest *)io); DeleteIORequest((struct IORequest *)io); DeleteMsgPort(port); return bad ? 5 : 0;
}
