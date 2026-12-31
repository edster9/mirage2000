/* A step of a real window move: how long from the beam's signal until the pixels are there? On the windows that are open. */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layers.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <string.h>
#include <intuition/intuitionbase.h>
#include <graphics/clip.h>
#include <stdio.h>
#include <stdlib.h>
#define BEAM  (*(volatile ULONG *)0xEF04001CUL)
#define FRAME (*(volatile ULONG *)0xEF040020UL)
#define LINES 1125
static ULONG now(void) { ULONG f, y; do { f = FRAME; y = (BEAM >> 16) & 0x7FF; } while (f != FRAME); return f * LINES + (y + LINES - 1080) % LINES; }
static void bottom(int y) { struct ViewPort v; InitVPort(&v); v.DHeight = y; WaitBOVP(&v); }
static struct IOStdReq *io;
static void nudge(void) { struct InputEvent ie; memset(&ie, 0, sizeof ie); ie.ie_Class = IECLASS_NULL;
    io->io_Command = IND_WRITEEVENT; io->io_Data = &ie; io->io_Length = sizeof ie; DoIO((struct IORequest *)io); }
static void test(struct Window *w, const char *who)
{
    int i, how;
    struct ClipRect *c; int n = 0;
    for (c = w->WLayer->ClipRect; c; c = c->Next) n++;
    printf("%s '%.20s' %dx%d at %d,%d flags %08lx, layer flags %04x, %d cliprects%s\n", who, w->Title ? (char *)w->Title : "-", w->Width, w->Height,
        w->LeftEdge, w->TopEdge, (unsigned long)w->Flags, w->WLayer->Flags, n, w->BorderRPort && w->BorderRPort->Layer != w->WLayer ? ", GZZ" : "");
    for (how = 0; how < 3; how++)
    {
        ULONG start = 0, took = 0, tookmax = 0, late = 0; int dx;
        ULONG line = 2 * (w->TopEdge + w->Height) + 45, top = 2 * w->TopEdge + 45 + LINES;
        for (i = 0; i < 40; i++)
        {
            ULONG t0, t1; WORD want;
            dx = (i / 10) & 1 ? -1 : 1;
            want = w->WLayer->bounds.MinX + dx;
            bottom(w->TopEdge + w->Height);
            t0 = now(); start += t0 % LINES >= line % LINES ? t0 % LINES - line % LINES : 0;
            if (how == 0) MoveLayer(0, w->WLayer, dx, 0);
            else { MoveWindow(w, dx, 0); if (how == 2) nudge();
                   while (*(volatile WORD *)&w->WLayer->bounds.MinX != want && now() - t0 < 60 * LINES) ;
                   LockLayer(0, w->WLayer); UnlockLayer(w->WLayer); }
            t1 = now(); took += t1 - t0; if (t1 - t0 > tookmax) tookmax = t1 - t0;
            if (t1 - t0 > top - line) late++;
        }
        printf("   %s woken %.2f ms after the line; moved after %.2f ms (longest %.2f); the beam is back after %.2f; %lu of 40 too late\n",
            how == 0 ? "MoveLayer:         " : how == 1 ? "MoveWindow:        " : "MoveWindow + event:", start * .01481 / 40, took * .01481 / 40, tookmax * .01481, (top - line) * .01481, (unsigned long)late);
    }
}
int main(void)
{
    struct Screen *s = LockPubScreen(NULL); struct Window *w, *mine;
    io = (struct IOStdReq *)CreateIORequest(CreateMsgPort(), sizeof *io);
    if (!io || OpenDevice("input.device", 0, (struct IORequest *)io, 0)) return 20;
    mine = OpenWindowTags(NULL, WA_Left, 100, WA_Top, 30, WA_Width, 400, WA_Height, 480, WA_Title, (IPTR)"dragwatch", WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE, WA_SizeGadget, TRUE, WA_Activate, TRUE, TAG_DONE);
    Delay(30);
    if (mine) { test(mine, "mine"); CloseWindow(mine); Delay(20); }
    for (w = s->FirstWindow; w; w = w->NextWindow)
        if (!(w->Flags & (WFLG_BACKDROP)) && w->Height > 60) { WindowToFront(w); Delay(20); test(w, "open"); }
    UnlockPubScreen(NULL, s);
    return 0;
}
