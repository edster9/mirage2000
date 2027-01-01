/* Trying a new library without restarting: takes the one in memory out of Exec's list. Who has it open keeps it; the next one
   who opens it gets the file (assign LIBS: RAM:L SYS:Libs ...). For tests only: the old one is never freed.   forget NAME... */
#include <proto/exec.h>
#include <exec/execbase.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++)
    {
        struct Library *l;
        Forbid();
        if ((l = (struct Library *)FindName(&SysBase->LibList, argv[i]))) Remove(&l->lib_Node);
        Permit();
        printf("%s: %s", argv[i], l ? "forgotten" : "not in memory");
        if (l) printf(" (version %d.%d, opened %d times)", l->lib_Version, l->lib_Revision, l->lib_OpenCnt);
        printf("\n");
    }
    return 0;
}
