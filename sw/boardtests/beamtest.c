/* Window moves and the monitor's beam: how often does it get to a window that's still being moved?
   beamtest [steps]: free running, each step after WaitTOF(), each step when the beam has left the window (WaitBOVP()).
   (The move includes what AROS repairs behind the window. The lines are Iris's: 2 for each of the desktop's.) */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layers.h>
#include <intuition/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#define BEAM  (*(volatile ULONG *)0xEF04001CUL)
#define FRAME (*(volatile ULONG *)0xEF040020UL)
#define LINES 1125
/* in lines, 14.8 us each; the picture's number goes up at line 1080, where the gap begins: count from there */
static void bottom(int y) { struct ViewPort v; InitVPort(&v); v.DHeight = y; WaitBOVP(&v); }
static ULONG now(void) { ULONG f, y; do { f = FRAME; y = (BEAM >> 16) & 0x7FF; } while (f != FRAME); return f * LINES + (y + LINES - 1080) % LINES; }
int main(int argc, char **argv)
{
    static const WORD box[][4] = { {20,30,200,120}, {20,30,600,360}, {20,300,400,200}, {20,20,800,480} };
    ULONG steps = argc > 1 ? atoi(argv[1]) : 60, n, i, mode;
    for (n = 0; n < 4; n++) for (mode = 0; mode < 3; mode++)
    {
        ULONG torn = 0, longest = 0, sum = 0, late = 0, begin;
        struct Window *w = OpenWindowTags(NULL, WA_Left, box[n][0], WA_Top, box[n][1], WA_Width, box[n][2], WA_Height, box[n][3],
            WA_Title, (IPTR)"beamtest", WA_SmartRefresh, TRUE, WA_DragBar, TRUE, WA_Activate, FALSE, TAG_DONE);
        if (!w) continue;
        SetAPen(w->RPort, 3);
        RectFill(w->RPort, w->BorderLeft, w->BorderTop, box[n][2] - w->BorderRight - 1, box[n][3] - w->BorderBottom - 1);
        Delay(25);
        begin = FRAME;
        for (i = 0; i < steps; i++)
        {
            WORD down = (i % 20) < 10 ? 3 : -3;
            ULONG t0, t1, top, end, f;
            if (mode == 1) WaitTOF();
            if (mode == 2) bottom(w->WLayer->bounds.MaxY + 1 + (down > 0 ? 3 : 0));
            t0 = now();
            MoveLayer(0, w->WLayer, down * 2, down);
            t1 = now();
            top = 45 + 2 * (w->WLayer->bounds.MinY - (down > 0 ? 3 : 0)); end = 45 + 2 * (w->WLayer->bounds.MaxY + 1 + (down < 0 ? 3 : 0));
            /* was the beam on the window's lines at some moment of the move? */
            f = t0 / LINES * LINES;
            if ((t0 < f + end && t1 > f + top) || (t0 < f + LINES + end && t1 > f + LINES + top)) torn++;
            if (t1 - t0 > longest) longest = t1 - t0;
            sum += t1 - t0;
            if (t0 % LINES >= 45) late++;
        }
        printf("%3dx%3d at line %3d, %s: %2lu of %lu moves crossed; a move %5.2f ms (longest %5.2f); starts %lu not in the gap; %lu pictures\n",
            box[n][2], box[n][3], box[n][1], mode == 2 ? "below the window" : mode ? "WaitTOF         " : "free            ", (unsigned long)torn, (unsigned long)steps,
            sum * 0.01481 / steps, longest * 0.01481, (unsigned long)late, (unsigned long)(FRAME - begin));
        CloseWindow(w); Delay(10);
    }
    return 0;
}
