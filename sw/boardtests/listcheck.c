/* Zune's list draws only what changed: is that what a complete redraw would show? Random rows come and go, the list is
   scrolled and rows are chosen; after each change the window's pixels are compared with those after drawing it all again.
   listcheck [changes] [seed]                                                                                         */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <proto/muimaster.h>
#include <proto/utility.h>
#include <clib/alib_protos.h>
#include <cybergraphx/cybergraphics.h>
#include <libraries/mui.h>
#include <stdio.h>
#include <stdlib.h>

static ULONG r = 1;
static ULONG rnd(ULONG n) { r = r * 1103515245 + 12345; return (r >> 8) % n; }

int main(int argc, char **argv)
{
    static const char *kind[] = { "row at the end", "row at the top", "row in the middle", "some rows at the end", "sorted in",
                                  "scrolled", "chosen", "row removed", "quiet: some rows", "cleared", "wide or tall row" };
    int changes = argc > 1 ? atoi(argv[1]) : 300, i, wrong = 0, done[11] = {0}, bad[11] = {0};
    Object *app, *win, *list; struct Window *w; ULONG *a, *b, sigs = 0; static char s[8][80]; char *rows[8]; int k, n, x, y, W, H;
    if (argc > 2) r = atoi(argv[2]);
    app = ApplicationObject, MUIA_Application_Base, (IPTR)"LISTCHECK",
        SubWindow, (IPTR)(win = WindowObject, MUIA_Window_Title, (IPTR)"listcheck", MUIA_Window_Width, 400, MUIA_Window_Height, 220,
            WindowContents, (IPTR)(VGroup, Child, (IPTR)(ListviewObject, MUIA_Listview_List, (IPTR)(list = ListObject, InputListFrame,
                MUIA_List_ConstructHook, MUIV_List_ConstructHook_String, MUIA_List_DestructHook, MUIV_List_DestructHook_String, End), End), End), End), End;
    if (!app) { printf("no window\n"); return 20; }
    set(win, MUIA_Window_Open, TRUE);
    if (!(w = (struct Window *)XGET(win, MUIA_Window_Window))) { printf("it did not open\n"); MUI_DisposeObject(app); return 20; }
    Delay(25);
    W = w->Width - w->BorderLeft - w->BorderRight; H = w->Height - w->BorderTop - w->BorderBottom;
    a = AllocVec(W * H * 4, MEMF_ANY); b = AllocVec(W * H * 4, MEMF_ANY);
    for (i = 0; i < changes && !(SetSignal(0, 0) & SIGBREAKF_CTRL_C); i++)
    {
        int have = XGET(list, MUIA_List_Entries), view = XGET(list, MUIA_List_Visible);
        static const UBYTE often[] = { 0,0,0,0,0,0,1,2,2,3,3,4,5,5,5,6,6,7,8,10 };
        k = often[rnd(sizeof often)]; if (have > 60 && !rnd(4)) k = 9;
        n = 1 + rnd(7);
        for (x = 0; x < 8; x++) { sprintf(s[x], k == 10 ? (rnd(2) ? "%lu, a row that is much wider than all the others were until it came (%d)" : "%lu, two\nlines (%d)") : "%05lu row (%d)", (unsigned long)rnd(100000), i); rows[x] = s[x]; }
        switch (k)
        {
        case 0: case 10: DoMethod(list, MUIM_List_InsertSingle, (IPTR)s[0], MUIV_List_Insert_Bottom); break;
        case 1: DoMethod(list, MUIM_List_InsertSingle, (IPTR)s[0], MUIV_List_Insert_Top); break;
        case 2: DoMethod(list, MUIM_List_InsertSingle, (IPTR)s[0], rnd(have + 1)); break;
        case 3: DoMethod(list, MUIM_List_Insert, (IPTR)rows, n, MUIV_List_Insert_Bottom); break;
        case 4: DoMethod(list, MUIM_List_InsertSingle, (IPTR)s[0], MUIV_List_Insert_Sorted); break;
        case 5: if (have > view) set(list, MUIA_List_First, rnd(have - view + 1)); break;
        case 6: if (have) set(list, MUIA_List_Active, rnd(have)); break;
        case 7: if (have) DoMethod(list, MUIM_List_Remove, rnd(have)); break;
        case 8: set(list, MUIA_List_Quiet, TRUE); DoMethod(list, MUIM_List_Insert, (IPTR)rows, n, MUIV_List_Insert_Bottom); set(list, MUIA_List_Quiet, FALSE); break;
        case 9: DoMethod(list, MUIM_List_Clear); break;
        }
        DoMethod(app, MUIM_Application_NewInput, (IPTR)&sigs);
        ReadPixelArray(a, 0, 0, W * 4, w->RPort, w->BorderLeft, w->BorderTop, W, H, RECTFMT_ARGB);
        MUI_Redraw(list, MADF_DRAWOBJECT);
        ReadPixelArray(b, 0, 0, W * 4, w->RPort, w->BorderLeft, w->BorderTop, W, H, RECTFMT_ARGB);
        for (n = x = y = 0; y < W * H; y++) if ((a[y] ^ b[y]) & 0xFFFFFF) { if (!n++) x = y; }
        done[k]++;
        if (n) { bad[k]++; if (wrong++ < 8) printf("change %d (%s): %d pixels differ, the first at %d,%d; %d rows, %d in sight, from %ld\n", i, kind[k], n, x % W, x / W, have, view, (long)XGET(list, MUIA_List_First)); }
    }
    for (k = 0; k < 11; k++) printf("%-22s %4d, wrong %d\n", kind[k], done[k], bad[k]);
    printf("listcheck: %d changes, %d wrong\n", i, wrong);
    FreeVec(a); FreeVec(b); MUI_DisposeObject(app);
    return wrong ? 5 : 0;
}
