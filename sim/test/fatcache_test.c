/* ============================================================================
 * Mirage 2000 — make test-fatcache (sim/test/fatcache_test.c)
 * ============================================================================
 * The disk cache of AROS's FAT file system (rom/filesys/fat/cache.c, as it is
 * in our fork), alone on the PC, with a disk made of memory under it:
 *   - random reads and changes, held blocks, flushes, a disk that fails now and
 *     then: every block read is what was last put in it; what was flushed is on
 *     the disk; nothing the client didn't change is ever written
 *   - what it asks of the disk: for small files here and there, for a long one
 * (sim/test/fatcache/: AROS's lists and memory calls, as far as it needs them.)
 * ============================================================================ */
#include <stdio.h>
#include <proto/exec.h>
#include "cache.h"

int g_ioerr;
static int g_errors, g_checks;
enum { BS = 512, BLOCKS = 40000 };
static UBYTE disk[BLOCKS][BS];          /* the disk */
static UBYTE want[BLOCKS][BS];          /* what the client should see */
static UBYTE changed[BLOCKS];           /* the client has changed it at some time */
static int fail_1000;                   /* so many requests in 1000 fail */
static long reads, blocks_read, writes, blocks_written;
static unsigned g_r = 2000;
static unsigned Random(unsigned n) { g_r = g_r * 1103515245u + 12345u; return (g_r >> 8) % n; }
static void Check(int ok, const char* what) { printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++g_errors; }
static void Bad(const char* what, ULONG n) { if (g_errors++ < 20) printf("  FAIL  %s (block %u)\n", what, n); }

struct Globals;
void MarkVolumeDirty(struct Globals* g) { (void)g; }
LONG AccessDisk(BOOL do_write, ULONG num, ULONG n, ULONG block_size, UBYTE* data, APTR priv) {
    (void)priv;
    if (block_size != BS || n == 0) Bad("a senseless request", num);
    if (num + n > BLOCKS) { if (num >= BLOCKS) { Bad("a request beyond the disk", num); return 1; } n = BLOCKS - num; }
    if ((int)Random(1000) < fail_1000) {                        /* it fails half way */
        if (!do_write) memset(data, 0xEE, n / 2 * BS);
        else memcpy(disk[num], data, n / 2 * BS);
        return 20;
    }
    if (do_write) {
        ++writes; blocks_written += n;
        for (ULONG i = 0; i < n; ++i)
            if (memcmp(data + i * BS, want[num + i], BS)) Bad("written, but not what the client put there", num + i);
        memcpy(disk[num], data, n * BS);
    } else { ++reads; blocks_read += n; memcpy(data, disk[num], n * BS); }
    return 0;
}

static APTR Cache(ULONG ranges, ULONG shift) { return Cache_CreateCache(0, ranges, ranges, BS, shift, 0, 0); }
static void Fresh(void) {
    for (ULONG b = 0; b < BLOCKS; ++b) for (int i = 0; i < BS; i += 4) *(ULONG*)(disk[b] + i) = b * 2654435761u + (ULONG)i;
    memcpy(want, disk, sizeof disk); memset(changed, 0, sizeof changed);
    reads = blocks_read = writes = blocks_written = 0;
}

static void Torture(ULONG ranges, ULONG shift, int fails, int steps) {
    enum { HELD = 12 };
    struct { APTR h; UBYTE* p; ULONG n; } held[HELD] = {{0, 0, 0}};
    const int before = g_errors;
    long refused = 0;
    Fresh();
    fail_1000 = fails;
    APTR c = Cache(ranges, shift);
    ULONG at = 0;
    for (int i = 0; i < steps; ++i) {
        const unsigned what = Random(100), k = Random(HELD);
        if (what < 2) {                                         /* flush: then the disk is as it should be */
            if (Cache_Flush(c)) { if (memcmp(disk, want, sizeof disk)) Bad("flushed, but the disk is different", 0); }
            else if (!fails) Bad("a flush failed", 0);
            continue;
        }
        if (held[k].h) {                                        /* change a held block, or let it go */
            if (memcmp(held[k].p, want[held[k].n], BS)) Bad("a held block changed by itself", held[k].n);
            if (Random(3) == 0) {
                const int o = (int)Random(BS);
                held[k].p[o] = want[held[k].n][o] = (UBYTE)Random(256);
                changed[held[k].n] = 1;
                Cache_MarkBlockDirty(c, held[k].h);
            } else { Cache_FreeBlock(c, held[k].h); held[k].h = 0; }
            continue;
        }
        if (what < 40) at = at + 1 < BLOCKS ? at + 1 : 0;       /* on in order, near by, or somewhere */
        else if (what < 70) at = Random(3000);
        else at = Random(BLOCKS);
        held[k].n = at;
        held[k].h = Cache_GetBlock(c, at, &held[k].p);
        if (!held[k].h) { if (!fails) Bad("a read failed", at); ++refused; if (held[k].p) Bad("no block, but a pointer", at); continue; }
        if (memcmp(held[k].p, want[at], BS)) Bad("read, but not what was put there", at);
    }
    for (int k = 0; k < HELD; ++k) if (held[k].h) Cache_FreeBlock(c, held[k].h);
    fail_1000 = 0;
    if (!Cache_Flush(c)) Bad("the last flush failed", 0);
    if (memcmp(disk, want, sizeof disk)) Bad("at the end, the disk is different", 0);
    Cache_DestroyCache(c);
    char t[160];
    snprintf(t, sizeof t, "%d steps, %u ranges of %u blocks, %d in 1000 requests fail (%ld reads refused): all as put there",
             steps, ranges, 1u << shift, fails, refused);
    Check(g_errors == before, t);
}

static void Read(APTR c, ULONG from, ULONG n) {
    for (ULONG b = from; b < from + n; ++b) {
        UBYTE* p; APTR h = Cache_GetBlock(c, b, &p);
        if (!h || memcmp(p, want[b], BS)) Bad("read wrong", b);
        if (h) Cache_FreeBlock(c, h);
    }
}
int main(void) {
    char t[200];
    ULONG shift, n = Cache_RangeCount((UQUAD)30 << 30, BS, &shift);
    for (int i = 0; i < 4; ++i) {
        Torture(n, shift, i & 1 ? 30 : 0, 20000);
        Torture(16, 5 + (ULONG)i % 3, i & 1 ? 100 : 0, 20000);
        Torture(16, (ULONG)i, i & 1 ? 30 : 0, 20000);           /* ranges of 1, 2, 4, 8 blocks: big sectors */
    }
    Fresh();
    APTR c = Cache(n, shift);
    for (int i = 0; i < 100; ++i) Read(c, 1000 + (ULONG)i * 311, 3);
    snprintf(t, sizeof t, "100 icons of 1.5 KB, far apart: %ld requests, %ld KB read", reads, blocks_read / 2);
    Check(blocks_read / 2 <= 100 * 8, t);
    Cache_DestroyCache(c);
    Fresh();
    c = Cache(n, shift);
    Read(c, 777, 8192);
    snprintf(t, sizeof t, "a file of 4 MB: %ld requests, %ld KB read", reads, blocks_read / 2);
    Check(reads <= 72 && blocks_read / 2 <= 4096 + 128, t);
    reads = blocks_read = 0;
    for (int i = 0; i < 50; ++i) {
        UBYTE* p; const ULONG b = 20000 + (ULONG)i * 300; APTR h = Cache_GetBlock(c, b, &p);
        p[7] = want[b][7] = (UBYTE)~p[7];
        Cache_MarkBlockDirty(c, h); Cache_FreeBlock(c, h);
    }
    Cache_Flush(c);
    snprintf(t, sizeof t, "50 blocks changed, far apart: %ld requests, %ld KB written", writes, blocks_written / 2);
    Check(blocks_written / 2 <= 50 * 4 && !memcmp(disk, want, sizeof disk), t);
    writes = blocks_written = 0;
    for (ULONG b = 5000; b < 5000 + 2048; ++b) {
        UBYTE* p; APTR h = Cache_GetBlock(c, b, &p);
        p[0] = want[b][0] = (UBYTE)~p[0];
        Cache_MarkBlockDirty(c, h); Cache_FreeBlock(c, h);
    }
    Cache_Flush(c);
    snprintf(t, sizeof t, "1 MB written in order: %ld requests, %ld KB written", writes, blocks_written / 2);
    Check(writes <= 6 && !memcmp(disk, want, sizeof disk), t);
    Cache_DestroyCache(c);
    printf(g_errors ? "\nfatcache test: FAIL (%d)\n" : "\nfatcache test: PASS\n", g_errors);
    return g_errors != 0;
}
