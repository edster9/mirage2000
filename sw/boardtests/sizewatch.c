/* Sizing a drawer window: how long until everything in it is drawn again? Opens a drawer, sizes its window step by step.
   With core-prof.kick the profiler's report follows; `map` lists where the libraries and Wanderer are in memory, for
   sw/tools/profile.py.      sizewatch [drawer] [steps] [map]                                                       */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/wb.h>
#include <dos/dosextens.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <intuition/intuitionbase.h>
#include <proto/debug.h>
#include <libraries/debug.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static ULONG us(void) { ULONG h, l; do { h = *(volatile ULONG *)0xE6000004UL; l = *(volatile ULONG *)0xE6000000UL; } while (h != *(volatile ULONG *)0xE6000004UL);
    return (ULONG)((((UQUAD)h << 32) | l) * 100 / 14875); }
static struct IOStdReq *io;
static void nudge(void) { struct InputEvent ie; memset(&ie, 0, sizeof ie); ie.ie_Class = IECLASS_NULL;
    io->io_Command = IND_WRITEEVENT; io->io_Data = &ie; io->io_Length = sizeof ie; DoIO((struct IORequest *)io); }

static struct Window *find(const char *title)
{
    struct Screen *s = LockPubScreen(NULL); struct Window *w, *r = NULL;
    if (!s) return NULL;
    for (w = s->FirstWindow; w; w = w->NextWindow) if (w->Title && !strncasecmp((char *)w->Title, title, strlen(title))) r = w;
    UnlockPubScreen(NULL, s);
    return r;
}
/* Everybody else first: at a low priority we only run when nobody has anything to do. Done = 40 ms without a gap.
   `worked`: the gaps themselves. The rest is waiting: part of the drawing comes with Intuition's next timer event (10 a
   second); a real mouse sends events all the time, so `worked` is what somebody who drags the corner feels.           */
static ULONG worked;
static ULONG settled(ULONG t0)
{
    ULONG last = us(), t, end = t0;
    BYTE old = SetTaskPri(FindTask(NULL), -10);
    last = us(); worked = 0; if (last - t0 > 300) { end = last; worked = last - t0; }
    do { t = us(); if (t - last > 300) { end = t; worked += t - last; } last = t; } while (t - end < 40000);
    SetTaskPri(FindTask(NULL), old);
    return end - t0;
}
/* Every piece of code loaded from disk: module, number of its segment, from, to (debug.library knows) */
static void map(void)
{
    struct Library *DebugBase = OpenLibrary((STRPTR)"debug.library", 0); ULONG a; STRPTR name, sec; APTR from, to; ULONG nr;
    struct TagItem tags[] = { {DL_ModuleName, (IPTR)&name}, {DL_SegmentNumber, (IPTR)&nr}, {DL_SegmentName, (IPTR)&sec}, {DL_SegmentStart, (IPTR)&from}, {DL_SegmentEnd, (IPTR)&to}, {TAG_DONE, 0} };
    if (!DebugBase) return;
    for (a = 0x1000; a < 0x07800000; a = a < (ULONG)to && from ? ((ULONG)to | 255) + 1 : a + 256)
    {
        name = sec = NULL; from = to = NULL;
        if (DecodeLocationA((APTR)a, tags) && from && name && sec && !strncmp((char *)sec, ".text", 5))
            printf("[map] %s %s %lx %lx\n", (char *)name, (char *)sec, (unsigned long)from, (unsigned long)to);
    }
    CloseLibrary(DebugBase);
}
int main(int argc, char **argv)
{
    const char *drawer = argc > 1 ? argv[1] : "Mirage2000:"; int steps = argc > 2 ? atoi(argv[2]) : 20, i, pass;
    struct MsgPort *port = CreateMsgPort(); struct Window *w; char title[40]; ULONG sum = 0, work = 0, most = 0, t, quiet;
    io = (struct IOStdReq *)CreateIORequest(port, sizeof *io);
    if (OpenDevice((STRPTR)"input.device", 0, (struct IORequest *)io, 0)) return 20;
    strncpy(title, drawer, 39); title[39] = 0; if (strlen(title) && title[strlen(title) - 1] == ':') title[strlen(title) - 1] = 0;
    if (!(w = find(title))) { OpenWorkbenchObjectA((STRPTR)drawer, NULL); for (i = 0; i < 20 && !(w = find(title)); i++) Delay(25); Delay(150); }
    if (!w) { printf("no window '%s'\n", title); return 10; }
    if (argc > 3) map();
    ChangeWindowBox(w, 100, 60, 500, 300); nudge(); Delay(100);
    quiet = settled(us());
    /* pass 0: one step after the other; pass 1: 0.4 s apart, with the time since the first one (a drawer read again shows) */
    for (pass = 0; pass < 2; pass++)
    {
        ULONG t00 = us(); static ULONG at[200], took[200];
        sum = work = most = 0;
        for (i = 0; i < steps && i < 200; i++)
        {
            int d = (i / 10) & 1 ? -1 : 1;
            t = us(); at[i] = t - t00;
            ChangeWindowBox(w, w->LeftEdge, w->TopEdge, w->Width + 10 * d, w->Height + 6 * d); nudge();
            took[i] = t = settled(t); sum += t; work += worked; if (t > most) most = t;
            if (pass) Delay(20);
        }
        printf("'%s' %dx%d, %s: a new size is drawn after %lu.%lu ms, %lu.%lu of them work (longest %lu; nothing to do: %lu us)\n ms:", w->Title ? (char *)w->Title : "-", w->Width, w->Height,
               pass ? "0.4 s apart" : "one after the other", (unsigned long)(sum / steps / 1000), (unsigned long)(sum / steps / 100 % 10), (unsigned long)(work / steps / 1000), (unsigned long)(work / steps / 100 % 10), (unsigned long)(most / 1000), (unsigned long)quiet);
        for (i = 0; i < steps && i < 200; i++) printf(" %lu@%lu", (unsigned long)(took[i] / 1000), (unsigned long)(at[i] / 1000));
        printf("\n");
        Delay(50 * 4);
    }
    CloseDevice((struct IORequest *)io); DeleteIORequest((struct IORequest *)io); DeleteMsgPort(port);
    return 0;
}
