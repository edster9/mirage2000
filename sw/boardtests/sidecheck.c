/* The CPU and Bella side by side: does anybody ever see, or leave, a wrong pixel? Made to catch each of the driver's safeguards
   missing (sw/boardtests/README.md says how that was tried). Several tasks at once, each with its own account of every pixel:
     - large jobs, a few in a row, and at once a look at the last rows, where she gets last
     - a bitmap shared by all, in stripes of 10 pixels: they share cache lines; one task has a higher priority and wakes up
       every few hundred microseconds, in the middle of the others' drawing
     - a picture that's overwritten as soon as the call returns; memory right before and behind a bitmap, written meanwhile
     - bitmaps that come and go, the memory itself (LockBitMap)
   sidecheck [seconds] [tasks] [seed]                                                                                     */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <devices/timer.h>
#include <dos/dostags.h>
#include <graphics/gfxmacros.h>
#include <graphics/rpattr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TASKS   6
#define SW      480             /* the shared bitmap */
#define SH      120
#define STRIPE  10
#define BW      600             /* the largest of a task's own ones */
#define BH      200
#define KINDS   13

static struct BitMap *shared, *friend;
static struct Task *parent;
static volatile int running, stop;
static int tasks;
static struct { int nr; ULONG seed, jobs, wrong, count[KINDS], bad[KINDS]; char what[160]; } me[TASKS];
static const char *kind[KINDS] = { "fills, then the last rows", "pattern", "copy inside", "copy to the other", "single pixels", "picture, then overwritten",
                                   "memory", "new bitmap", "shared fill", "shared pixels", "shared copy", "memory next to it", "shared memory" };
static ULONG edges;             /* how often a bitmap shared a cache line with its neighbour */

static struct BitMap *black(int w, int h)       /* (AROS clears a bitmap with the screen's background colour) */
{
    struct BitMap *bm = AllocBitMap(w, h, 24, 0, friend); struct RastPort rp;
    if (bm) { InitRastPort(&rp); rp.BitMap = bm; SetRPAttrs(&rp, RPTAG_PenMode, FALSE, RPTAG_FgColor, 0, TAG_DONE); RectFill(&rp, 0, 0, w - 1, h - 1); }
    return bm;
}

#define R(n) (s = s * 1664525 + 1013904223, (int)(((UQUAD)s * (ULONG)(n)) >> 32))
#define PEN(r, c) SetRPAttrs(r, RPTAG_PenMode, FALSE, RPTAG_FgColor, c, TAG_DONE)

static void compare(int nr, int k, struct RastPort *rp, const ULONG *m, int stride, ULONG *block, int x, int y, int w, int h)
{
    int bad = 0, sx, sy, bx = 0, by = 0; ULONG got = 0, want = 0;
    ReadPixelArray(block, 0, 0, BW * 4, rp, x, y, w, h, RECTFMT_BGRA32);
    for (sy = 0; sy < h; sy++) for (sx = 0; sx < w; sx++)
        if ((block[sy * BW + sx] ^ m[(y + sy) * stride + x + sx]) & 0xFFFFFF && !bad++) { bx = x + sx; by = y + sy; got = block[sy * BW + sx]; want = m[(y + sy) * stride + x + sx]; }
    if (!bad) return;
    me[nr].bad[k]++;
    if (!me[nr].wrong++) sprintf(me[nr].what, "drawing %lu (%s): %d of %dx%d pixels, the first at %d,%d: %06lx for %06lx", (unsigned long)me[nr].jobs, kind[k], bad, w, h, bx, by, (unsigned long)got & 0xFFFFFF, (unsigned long)want);
}

static void drawer(void)
{
    int nr = -1, i, x, y, w, h, sx, sy, k, n, a, W[2], H[2]; ULONG s, c; ULONG *model[2], *stripes, *block;
    struct BitMap *bm[2]; struct RastPort rp, srp; struct MsgPort *port = CreateMsgPort(); struct timerequest *io = (struct timerequest *)CreateIORequest(port, sizeof *io);
    static const UWORD pat[] = { 0x8421, 0x1248, 0x5A5A, 0xF00F }, be[] = { 0x2184, 0x4812, 0x5A5A, 0x0FF0 };   /* (in memory: big-endian) */
    Forbid(); for (i = 0; i < tasks; i++) if (me[i].nr == 0) { me[i].nr = 1; nr = i; break; } Permit();
    OpenDevice((STRPTR)"timer.device", UNIT_MICROHZ, (struct IORequest *)io, 0);
    if (nr == 1) SetTaskPri(FindTask(NULL), 1);
    s = me[nr].seed;
    stripes = AllocVec(SW * SH * 4, MEMF_ANY | MEMF_CLEAR); block = AllocVec(BW * BH * 4, MEMF_ANY);
    for (i = 0; i < 2; i++) { W[i] = BW - 77 * i; H[i] = BH - 30 * i; bm[i] = black(W[i], H[i]); model[i] = AllocVec(BW * BH * 4, MEMF_ANY | MEMF_CLEAR); }
    InitRastPort(&srp); srp.BitMap = shared; InitRastPort(&rp);
/* Work for her, so that what comes next waits in her queue while the CPU goes on */
#define BUSY(j) { for (a = 0; a < W[j] * H[j]; a++) M(j, a % W[j], a / W[j]) = c ^ 0x123456; \
                  PEN(&rp, c ^ 0x123456); rp.BitMap = bm[j]; for (n = 0; n < 3; n++) RectFill(&rp, 0, 0, W[j] - 1, H[j] - 1); rp.BitMap = bm[i]; }
#define M(i, x, y) model[i][(y) * BW + (x)]
    while (!stop && me[nr].wrong < 20)
    {
        k = nr == 1 ? 8 + R(3) : R(4) == 0 ? 12 : R(KINDS); i = R(2); rp.BitMap = bm[i]; c = R(1 << 24);
        if (nr == 1) { io->tr_node.io_Command = TR_ADDREQUEST; io->tr_time.tv_secs = 0; io->tr_time.tv_micro = 50 + R(500); DoIO((struct IORequest *)io); }
        w = 1 + R(W[i]); h = 1 + R(H[i]); x = R(W[i] - w + 1); y = R(H[i] - h + 1); a = R(SW / STRIPE / tasks) * tasks * STRIPE + nr * STRIPE;
        me[nr].count[k]++;
        switch (k)
        {
        case 0:     /* the last one covers it all: only the last rows are compared, and put into the account; then the rest is filled again */
            for (n = R(4); n >= 0; n--) { PEN(&rp, c + n); RectFill(&rp, 0, 0, W[i] - 1, H[i] - 1); }
            for (sy = 0; sy < H[i]; sy++) for (sx = 0; sx < W[i]; sx += sy < H[i] - 2 ? W[i] : 1) M(i, sx, sy) = c;
            if (R(2)) compare(nr, k, &rp, model[i], BW, block, 0, H[i] - 2, W[i], 2);
            else { ULONG p = 0; SetRPAttrs(&rp, RPTAG_PenMode, FALSE, TAG_DONE); ReadPixelArray(&p, 0, 0, 4, &rp, W[i] - 1, H[i] - 1, 1, 1, RECTFMT_BGRA32); if ((p ^ c) & 0xFFFFFF) { me[nr].bad[k]++; if (!me[nr].wrong++) sprintf(me[nr].what, "drawing %lu: the last pixel of a fill is old", (unsigned long)me[nr].jobs); } }
            for (sy = 0; sy < H[i]; sy++) for (sx = 0; sx < W[i]; sx++) M(i, sx, sy) = c;
            break;
        case 1: PEN(&rp, c); SetDrMd(&rp, JAM1); SetAfPt(&rp, be, 2); RectFill(&rp, x, y, x + w - 1, y + h - 1); SetAfPt(&rp, NULL, 0);
            for (sy = y; sy < y + h; sy++) for (sx = x; sx < x + w; sx++) if (pat[sy & 3] >> (15 - (sx & 15)) & 1) M(i, sx, sy) = c;
            break;
        case 2: case 3: n = k == 2 ? i : !i; if (w > W[n]) w = W[n]; if (h > H[n]) h = H[n]; sx = R(W[i] - w + 1); sy = R(H[i] - h + 1); x = R(W[n] - w + 1); y = R(H[n] - h + 1);
            BltBitMap(bm[i], sx, sy, bm[n], x, y, w, h, 0xC0, 0xFF, NULL);
            if (sy >= y) for (a = 0; a < h; a++) memmove(&M(n, x, y + a), &M(i, sx, sy + a), w * 4);
            else for (a = h - 1; a >= 0; a--) memmove(&M(n, x, y + a), &M(i, sx, sy + a), w * 4);
            i = n; break;
        case 4: BUSY(i); for (n = 0; n < 40; n++) { sx = R(W[i]); sy = R(H[i]); PEN(&rp, c + n); WritePixel(&rp, sx, sy); M(i, sx, sy) = c + n; } break;
        case 5: for (sy = 0; sy < h; sy++) for (sx = 0; sx < w; sx++) block[sy * BW + sx] = M(i, x + sx, y + sy) = (c + sx * 77 + sy * 1234567) & 0xFFFFFF;
            BUSY(!i); WritePixelArray(block, 0, 0, BW * 4, &rp, x, y, w, h, RECTFMT_BGRA32); for (sy = h - 1; sy >= 0; sy--) memset(block + sy * BW, 0x55, w * 4); CacheClearU(); break;
        case 6: { APTR l; UBYTE *at = NULL; ULONG bpr = 0;
            if ((l = LockBitMapTags(bm[i], LBMI_BASEADDRESS, (IPTR)&at, LBMI_BYTESPERROW, (IPTR)&bpr, TAG_DONE)))
            { for (sy = y; sy < y + h; sy++) for (sx = x; sx < x + w; sx += 3) { ((ULONG *)(at + sy * bpr))[sx] = c; M(i, sx, sy) = c; } UnLockBitMap(l); } break; }
        case 7: FreeBitMap(bm[i]); W[i] = 40 + R(BW - 40); H[i] = 20 + R(BH - 20); bm[i] = black(W[i], H[i]); for (sy = 0; sy < BH; sy++) memset(model[i] + sy * BW, 0, W[i] * 4); break;
        case 8: y = R(SH - 64); { int b = a; i = 0; rp.BitMap = bm[0]; BUSY(0); a = b; } PEN(&srp, c); RectFill(&srp, a, y, a + STRIPE - 1, y + 63); for (sy = y; sy < y + 64; sy++) for (sx = a; sx < a + STRIPE; sx++) stripes[sy * SW + sx] = c; break;
        case 9: y = R(SH - 20); for (sy = 0; sy < 20; sy++) for (sx = 0; sx < STRIPE; sx++) block[sy * BW + sx] = stripes[(y + sy) * SW + a + sx] = c + sx * 99 + sy; 
            WritePixelArray(block, 0, 0, BW * 4, &srp, a, y, STRIPE, 20, RECTFMT_BGRA32); break;
        case 10: x = R(SW / STRIPE / tasks) * tasks * STRIPE + nr * STRIPE; BltBitMap(shared, a, 0, shared, x, 0, STRIPE, SH, 0xC0, 0xFF, NULL); for (sy = 0; sy < SH; sy++) memmove(stripes + sy * SW + x, stripes + sy * SW + a, STRIPE * 4); break;
        case 11: { APTR l; UBYTE *at = NULL; ULONG bpr = 0, end;    /* (only read: it's the memory list's, or another task's) */
            if (!(l = LockBitMapTags(bm[i], LBMI_BASEADDRESS, (IPTR)&at, LBMI_BYTESPERROW, (IPTR)&bpr, TAG_DONE))) break;
            UnLockBitMap(l); end = (ULONG)at + bpr * H[i]; BUSY(!i); PEN(&rp, c); RectFill(&rp, 0, 0, W[i] - 1, H[i] - 1);
            if ((ULONG)at & 31) { (void)*(volatile ULONG *)((ULONG)at & ~31UL); edges++; } if (end & 31) { (void)*(volatile ULONG *)((end | 31) - 3); edges++; }
            { ULONG p[2] = { 0, 0 }; ReadPixelArray(p, 0, 0, 4, &rp, W[i] - 1, H[i] - 1, 1, 1, RECTFMT_BGRA32); ReadPixelArray(p + 1, 0, 0, 4, &rp, 0, 0, 1, 1, RECTFMT_BGRA32);
              if ((p[0] ^ c) & 0xFFFFFF || (p[1] ^ c) & 0xFFFFFF) { me[nr].bad[k]++; if (!me[nr].wrong++) sprintf(me[nr].what, "drawing %lu: a pixel at the memory's end is old", (unsigned long)me[nr].jobs); } }
            for (a = 0; a < W[i] * H[i]; a++) M(i, a % W[i], a / W[i]) = c; break; }
        case 12: { APTR l; UBYTE *at = NULL; ULONG bpr = 0;         /* long enough for the quick task to come in between */
            if ((l = LockBitMapTags(shared, LBMI_BASEADDRESS, (IPTR)&at, LBMI_BYTESPERROW, (IPTR)&bpr, TAG_DONE)))
            { for (n = 0; n < 12; n++) for (sy = 0; sy < SH; sy++) for (x = nr * STRIPE; x < SW; x += tasks * STRIPE) for (sx = x; sx < x + STRIPE; sx++) ((volatile ULONG *)(at + sy * bpr))[sx] = c + n;
              for (sy = 0; sy < SH; sy++) for (x = nr * STRIPE; x < SW; x += tasks * STRIPE) for (sx = x; sx < x + STRIPE; sx++) stripes[sy * SW + sx] = (c + 11) & 0xFFFFFF; UnLockBitMap(l); } break; }
        }
        me[nr].jobs++;
        if (k >= 8 && k != 11) { if (R(4) == 0) compare(nr, k, &srp, stripes, SW, block, a, 0, STRIPE, SH); }
        else if (k != 0 && (R(3) == 0 || k == 7 || k == 11)) { rp.BitMap = bm[i]; compare(nr, k, &rp, model[i], BW, block, 0, 0, W[i], H[i]); }
    }
    for (i = 0; i < 2; i++) { FreeBitMap(bm[i]); FreeVec(model[i]); } FreeVec(stripes); FreeVec(block);
    CloseDevice((struct IORequest *)io); DeleteIORequest((struct IORequest *)io); DeleteMsgPort(port);
    Forbid(); running--; Signal(parent, SIGBREAKF_CTRL_F);
}

int main(int argc, char **argv)
{
    int i, k, seconds = argc > 1 ? atoi(argv[1]) : 30; ULONG jobs = 0, wrong = 0, seed = argc > 3 ? atoi(argv[3]) : 1; struct Screen *scr = LockPubScreen(NULL);
    tasks = argc > 2 ? atoi(argv[2]) : 4; if (tasks < 1 || tasks > TASKS || SW % (tasks * STRIPE)) tasks = 4;
    parent = FindTask(NULL); friend = scr->RastPort.BitMap; shared = black(SW, SH);
    if (GetBitMapAttr(friend, BMA_DEPTH) < 24 || !shared) { printf("needs a true-colour screen\n"); return 20; }
    for (i = 0; i < tasks; i++) { me[i].seed = seed * 1000003 + i * 7919; running++;
        if (!CreateNewProcTags(NP_Entry, (IPTR)drawer, NP_Name, (IPTR)"sidecheck drawer", NP_StackSize, 60000, NP_Priority, 0, TAG_DONE)) running--; }
    for (i = 0; i < seconds * 5 && running && !(SetSignal(0, 0) & SIGBREAKF_CTRL_C); i++) Delay(10);
    stop = 1; while (running > 0) Wait(SIGBREAKF_CTRL_F);
    for (i = 0; i < tasks; i++) { jobs += me[i].jobs; wrong += me[i].wrong; if (me[i].wrong) printf("task %d: %s\n", i, me[i].what); }
    for (k = 0; k < KINDS; k++) { ULONG n = 0, b = 0; for (i = 0; i < tasks; i++) { n += me[i].count[k]; b += me[i].bad[k]; } if (b) printf("  %s: %lu of %lu\n", kind[k], (unsigned long)b, (unsigned long)n); }
    printf("sidecheck: %d tasks, %lu drawings (%lu cache lines shared with a neighbour), %lu wrong\n", tasks, (unsigned long)jobs, (unsigned long)edges, (unsigned long)wrong);
    FreeBitMap(shared); UnlockPubScreen(NULL, scr); return wrong ? 5 : 0;
}
