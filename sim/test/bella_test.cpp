// ============================================================================
// Mirage 2000 — tests of Bella, the blitter (rtl/bella/bella.v)
// (sim/test/bella_test.cpp; make test-bella)
// ============================================================================
// The chip alone, between a CPU that writes jobs into its registers and a main
// memory on its plug. A plain program here does every job too, a pixel at a time,
// as rtl/bella/bella.v describes it; after each batch the whole memories have to
// be the same, so that a byte written anywhere it shouldn't be is found as well.
// First one job of each kind, then thousands of random ones (sizes, places, bytes a
// pixel, strides, masks, overlaps), with a memory that is quick, slow, or moody.
// And the plug's rules: requests in one block of 512 bytes, a write's beats before
// its request, never more beats than there's room for.
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "Vbella.h"
#include "verilated.h"

static Vbella* top;
static uint64_t clocks = 0;
static int failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}
static uint32_t rnd_state = 1;
static uint32_t Rnd() { rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return rnd_state; }
static uint32_t Rnd(uint32_t n) { return Rnd() % n; }

// ---- The memories: the chip's, and the plain program's ----
constexpr uint32_t kSize = 1 << 20;
static std::vector<uint8_t> mem(kSize), want(kSize);

// ---- The plug ----
enum Mood { QUICK, BOARD, SLOW, MOODY };
static Mood mood = QUICK;
struct Beat { uint32_t d[4]; uint16_t be; };
struct Request { bool we; uint32_t at; int n; uint64_t due; };
static std::deque<Beat> written;
static std::deque<Request> asked;
static int beat = 0;
static std::string broken;                     // a rule of the plug that was broken
static uint64_t reads = 0, writes = 0;
static uint32_t beam = 0;
static std::vector<std::pair<uint64_t, uint32_t>> write_log;   // (clock, line of the beam) of the first write of a job

static bool Pace() {                           // does a beat move in this clock?
    switch (mood) {
        case QUICK: return true;
        case BOARD: return clocks % 3 != 0;    // 100 MHz against 148.75
        case SLOW:  return clocks % 7 == 0;
        default:    return Rnd(4) != 0 && (clocks >> 7 & 3) != 3;
    }
}
static void Clock() {
    // what the memory puts on the pins for this edge
    top->b_rvalid = 0;
    if (!asked.empty() && clocks >= asked.front().due && Pace()) {
        Request& r = asked.front();
        const uint32_t a = ((r.at + beat) << 4) % kSize;
        if (r.we) {
            if (written.empty()) broken = "a write without its beats";
            else {
                const Beat b = written.front(); written.pop_front();
                for (int i = 0; i < 16; ++i)
                    if (b.be >> i & 1) mem[a + i] = uint8_t(b.d[i / 4] >> (8 * (i % 4)));
                if (!writes) write_log.push_back({clocks, beam});
                ++writes;
            }
        } else {
            for (int i = 0; i < 4; ++i) std::memcpy(&top->b_rdata[i], &mem[a + 4 * i], 4);
            top->b_rvalid = 1;
            ++reads;
        }
        if (++beat == r.n) { beat = 0; asked.pop_front(); }
    }
    top->b_ready = asked.size() < 8 && (mood != MOODY || Rnd(3) != 0);
    top->b_wready = written.size() <= 48;
    top->y = beam;
    top->clk = 0; top->eval();
    const bool req = top->b_req && top->b_ready;
    if (req) {
        Request r{bool(top->b_we), top->b_at, top->b_n + 1,
                  clocks + (mood == QUICK ? 4 : mood == BOARD ? 60 : mood == SLOW ? 200 : 4 + Rnd(150))};
        if ((r.at & 31) + r.n > 32) broken = "a request over the edge of a block";
        asked.push_back(r);
    }
    if (top->b_wvalid) {
        Beat b;
        for (int i = 0; i < 4; ++i) b.d[i] = top->b_wdata[i];
        b.be = top->b_wbe;
        written.push_back(b);
        if (written.size() > 64) broken = "more beats than there's room for";
    }
    top->clk = 1; top->eval();
    ++clocks;
}

// ---- The CPU ----
static uint32_t Bus(uint32_t reg, bool we, uint32_t v) {
    for (int i = 0; i < 6; ++i) Clock();
    top->req = 1; top->reg_sel = reg >> 2; top->we = we; top->wdata = v; top->wstrb = 15;
    Clock();
    top->req = 0;
    while (!top->ready) Clock();
    return top->rdata;
}
static uint32_t Rd(uint32_t r) { return Bus(r, false, 0); }
static void Wr(uint32_t r, uint32_t v) { Bus(r, true, v); }

enum { SOURCE = 1, MASKED = 2, PATTERN = 4, OPAQUE = 8, INVERT = 16, WAIT = 128, IRQ = 256, MIX = 512, REORDER = 1024 };
constexpr uint32_t ALPHA_MASK = MASKED | PATTERN;   // (both bits: a mask of one byte a pixel)
enum { SRC_ALPHA = 0x100, AS_IT_IS = 0xE4, ARGB = 0x1B };    // BLEND
struct Job {
    uint32_t dst = 0, src = 0, color = 0, back = 0, mask = 0;
    int dstr = 0, sstr = 0, mstr = 0, w = 0, h = 0, px = 2, skip = 0, prow = 0, plog = 0;
    uint16_t pat[8] = {};
    uint32_t beam0 = 0, beam1 = 0, flags = 0;
    uint32_t opacity = 255, order = AS_IT_IS; bool src_alpha = false;
    bool Has(uint32_t mask) const { return (flags & ALPHA_MASK) == mask; }
    std::string Text() const {
        char s[300];
        std::snprintf(s, sizeof s, "%dx%d, %d bytes a pixel, to %05X stride %d, from %05X stride %d, mask %05X.%d stride %d, flags %X, opacity %u, order %02X%s",
                      w, h, 1 << px, dst, dstr, src, sstr, mask, skip, mstr, flags, opacity, order, src_alpha ? ", its own alpha" : "");
        return s;
    }
};
static void Queue(const Job& j) {
    while (!(Rd(0) >> 4 & 7)) {}
    Wr(0x40, j.dst); Wr(0x44, uint32_t(j.dstr & 0xFFFF) | uint32_t(j.sstr) << 16);
    Wr(0x48, uint32_t(j.w | j.h << 16));
    if (j.flags & SOURCE) Wr(0x4C, j.src); else Wr(0x50, j.color);
    if (j.flags & SOURCE && j.flags & OPAQUE) Wr(0x50, 0);
    Wr(0x54, j.back);
    if (j.flags & (MASKED | PATTERN)) {
        Wr(0x58, j.mask);
        Wr(0x5C, uint32_t(j.mstr & 0xFFFF) | uint32_t(j.skip) << 16 | uint32_t(j.prow) << 20 | uint32_t(j.plog) << 24);
    }
    if (j.Has(PATTERN)) for (int i = 0; i < 4; ++i) Wr(0x60 + 4 * i, j.pat[2 * i] | uint32_t(j.pat[2 * i + 1]) << 16);
    if (j.flags & (MIX | REORDER)) Wr(0x78, j.opacity | (j.src_alpha ? SRC_ALPHA : 0) | j.order << 16);
    if (j.flags & WAIT) Wr(0x70, j.beam0 | j.beam1 << 16);
    Wr(0x74, j.flags | uint32_t(j.px) << 5);
}
static bool Finish(uint64_t limit = 40'000'000) {
    const uint64_t end = clocks + limit;
    while (Rd(0) & 1) if (clocks > end) return false;
    return true;
}
// AROS's own formulas (rom/hidds/gfx: do_alpha, and the one for a picture's opacity)
static int do_alpha(int a, int v) { const int t = a * v; return (t + (t >> 8) + 0x80) >> 8; }
static int times(int a, int opacity) { const int v = a * opacity + 127; return (v + (v >> 8)) >> 8; }
// The same job, the plain way. (A row is read before it's written.)
static void Plain(const Job& j) {
    const int n = 1 << j.px;
    std::vector<uint8_t> row(size_t(j.w) * n);
    for (int y = 0; y < j.h; ++y) {
        const uint32_t d = j.dst + y * j.dstr, s = j.src + y * j.sstr;
        if (j.flags & SOURCE) for (int i = 0; i < j.w * n; ++i)
            row[i] = want[(s + (j.flags & REORDER ? (i & ~3) + (j.order >> (2 * (i & 3)) & 3) : i)) % kSize];
        if (j.flags & MIX) {
            for (int x = 0; x < j.w; ++x) {
                const uint32_t p = d + 4 * x, bit = (j.mask + y * j.mstr) * 8 + j.skip + x;
                int a = !j.src_alpha ? 255 : j.flags & SOURCE ? row[4 * x + 3] : int(j.color >> 24);
                if (j.Has(ALPHA_MASK)) a = want[(j.mask + y * j.mstr + x) % kSize] ^ (j.flags & INVERT ? 255 : 0);
                if (j.Has(MASKED) && !((want[(bit >> 3) % kSize] >> (7 - (bit & 7)) & 1) ^ (j.flags & INVERT ? 1 : 0))) a = 0;
                if (j.Has(PATTERN) && !((j.pat[(j.prow + y) & ((1 << j.plog) - 1)] >> (15 - ((j.skip + x) & 15)) & 1) ^ (j.flags & INVERT ? 1 : 0))) a = 0;
                a = times(a, int(j.opacity));
                if (!a && !(j.flags & OPAQUE)) continue;
                for (int b = 0; b < 3; ++b) {
                    const int from = j.flags & SOURCE ? row[4 * x + b] : uint8_t(j.color >> (8 * b));
                    const int there = j.flags & OPAQUE ? uint8_t(j.back >> (8 * b)) : want[p + b];
                    want[p + b] = uint8_t(there + do_alpha(a, from - there));
                }
                want[p + 3] = 0;
            }
            continue;
        }
        std::vector<bool> m(j.w, true);
        for (int x = 0; x < j.w; ++x) {
            if (j.Has(MASKED)) {
                const uint32_t bit = (j.mask + y * j.mstr) * 8 + j.skip + x;
                m[x] = want[(bit >> 3) % kSize] >> (7 - (bit & 7)) & 1;
            } else if (j.Has(PATTERN))
                m[x] = j.pat[(j.prow + y) & ((1 << j.plog) - 1)] >> (15 - ((j.skip + x) & 15)) & 1;
            if ((j.Has(MASKED) || j.Has(PATTERN)) && j.flags & INVERT) m[x] = !m[x];
        }
        for (int x = 0; x < j.w; ++x)
            for (int b = 0; b < n; ++b) {
                const uint32_t a = d + x * n + b;
                if (m[x]) want[a] = j.flags & SOURCE ? row[x * n + b] : uint8_t(j.color >> (8 * (a & 3)));
                else if (j.flags & OPAQUE) want[a] = uint8_t(j.back >> (8 * (a & 3)));
            }
    }
}
static int Wrong(uint32_t* where = nullptr) {
    int n = 0;
    for (uint32_t i = 0; i < kSize; ++i) if (mem[i] != want[i]) { if (!n && where) *where = i; ++n; }
    return n;
}
static void Fresh() {                          // (many bytes 0 and 255: as alphas they are special)
    for (auto& b : mem) { const uint32_t v = Rnd(); b = v >> 29 ? uint8_t(v >> 11) : v >> 28 & 1 ? 255 : 0; }
    want = mem;
}

static uint32_t Color(int px) {                // repeated to 32 bits
    const uint32_t c = Rnd();
    return px == 0 ? (c & 0xFF) * 0x01010101u : px == 1 ? (c & 0xFFFF) * 0x00010001u : c;
}
static bool all_kinds = true;                   // MIX and REORDER too
static Job Random() {
    // The picture 0x00000..0x7FFFF, sources 0x80000..0xBFFFF, masks 0xC0000 and up
    Job j;
    j.px = int(Rnd(3));
    const int n = 1 << j.px;
    const int kind = int(Rnd(8));
    j.w = kind == 0 ? 1 + int(Rnd(1500 >> j.px)) : 1 + int(Rnd(90));
    j.h = 1 + int(Rnd(kind == 1 ? 60 : 20));
    const int line = (j.w * n + int(Rnd(300)) + 3) & ~3;
    j.dstr = Rnd(3) ? (line + 15) & ~15 : line;
    j.dst = (64 + Rnd(0x80000 - 128 - uint32_t(j.dstr * j.h))) & ~uint32_t(n - 1);
    j.color = Color(j.px); j.back = Color(j.px);
    j.flags = Rnd(2) ? SOURCE : 0;
    switch (Rnd(4)) { case 0: case 1: j.flags |= MASKED; break; case 2: j.flags |= PATTERN; break; default: break; }
    if (Rnd(2)) j.flags |= OPAQUE;
    if (Rnd(3) == 0) j.flags |= INVERT;
    if (j.flags & SOURCE) {
        if (Rnd(3) == 0) {                     // overlapping: the same picture, a few pixels away
            const int dx = int(Rnd(41)) - 20, dy = int(Rnd(9)) - 4;
            j.sstr = j.dstr;
            const int64_t s = int64_t(j.dst) + dy * j.dstr + dx * n;
            if (s < 64 || s + int64_t(j.dstr) * j.h > 0x80000 - 64) { j.src = 0x80000 + (Rnd(0x10000) & ~uint32_t(n - 1)); }
            else {
                j.src = uint32_t(s);
                if (j.src < j.dst) {           // it moves down (or right): from the last row up
                    j.dst += (j.h - 1) * j.dstr; j.src += (j.h - 1) * j.dstr; j.dstr = j.sstr = -j.dstr;
                }
            }
        } else {
            j.sstr = (j.w * n + int(Rnd(100)) + n - 1) & ~(n - 1);
            j.src = (0x80000 + Rnd(0x40000 - uint32_t(j.sstr * j.h))) & ~uint32_t(n - 1);
        }
    }
    if (j.flags & MASKED) {
        j.skip = int(Rnd(8));
        j.mstr = (j.w + j.skip + 7) / 8 + int(Rnd(5));
        j.mask = 0xC0000 + Rnd(0x3F000 - uint32_t(j.mstr * j.h));
    }
    if (j.Has(PATTERN)) {
        j.skip = int(Rnd(16)); j.prow = int(Rnd(8)); j.plog = int(Rnd(4));
        for (auto& p : j.pat) p = uint16_t(Rnd());
    }
    if (all_kinds && j.px == 2 && Rnd(4)) {
        if (Rnd(4)) j.flags |= MIX;
        if (Rnd(2)) { j.flags |= REORDER; j.order = Rnd(2) ? uint32_t(ARGB) : Rnd(256); }
        if (!(j.flags & SOURCE)) j.flags &= ~uint32_t(REORDER);
        j.opacity = Rnd(2) ? 255 : Rnd(256);
        j.src_alpha = Rnd(3) != 0;
        if (j.flags & MIX && Rnd(3) == 0) {    // a mask of bytes: smooth text, a shadow
            j.flags |= ALPHA_MASK; j.skip = 0;
            j.mstr = j.w + int(Rnd(20));
            j.mask = 0xC0000 + Rnd(0x3F000 - uint32_t(j.mstr * j.h));
        }
    }
    return j;
}

// Do some jobs, both ways; compare
static bool Do(const std::vector<Job>& jobs, const std::string& what, bool quiet = false) {
    broken.clear();
    for (const Job& j : jobs) { Queue(j); Plain(j); }
    const bool done = Finish();
    uint32_t at = 0;
    const int n = Wrong(&at);
    const bool ok = done && !n && broken.empty() && written.empty();
    if (!quiet || !ok) Check(ok, what);
    if (!ok) {
        std::printf("        %s%s%d bytes wrong, the first at %05X\n", done ? "" : "she never finished; ", broken.empty() ? "" : (broken + "; ").c_str(), n, at);
        for (const Job& j : jobs) std::printf("        %s\n", j.Text().c_str());
    }
    return ok;
}
static double Speed(Job j, uint64_t pixels) {  // million pixels a second at 148.75 MHz
    Finish();
    const uint64_t from = clocks;
    Queue(j); Plain(j); Finish();
    return double(pixels) * 148.75 / double(clocks - from);
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vbella;
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 4000;
    if (argc > 2) rnd_state = uint32_t(std::atoi(argv[2])) * 2654435769u | 1;      // other random jobs
    std::printf("Bella, the blitter\n");
    top->reset = 1; for (int i = 0; i < 10; ++i) Clock();
    top->reset = 0; for (int i = 0; i < 10; ++i) Clock();
    Fresh();
    Check(Rd(0x0C) == 0x42454C4C, "she says who she is: BELL");
    Check((Rd(0) & 0xFFFF00F1) == 0x70, "after a reset: not busy, 7 places free, no job done");

    mood = BOARD;
    Job fill; fill.dst = 0x1004; fill.dstr = 960; fill.w = 100; fill.h = 50; fill.color = 0x00336699;
    Do({fill}, "a fill: 100 x 50 in 32 bits");
    Job tiny = fill; tiny.w = 1; tiny.h = 1; tiny.dst = 0x2008;
    Do({tiny}, "a single pixel");
    Job copy = fill; copy.flags = SOURCE; copy.src = 0x80000; copy.sstr = 400;
    Do({copy}, "a copy");
    copy.src = 0x80008; copy.dst = 0x3004;
    Do({copy}, "a copy whose source lies differently in its beats");
    Job up; up.flags = SOURCE; up.w = 200; up.h = 90; up.dstr = up.sstr = 960; up.dst = 0x10000; up.src = 0x10000 + 8 * 960;
    Do({up}, "scrolling up by 8 rows (overlapping)");
    Job down = up; down.dstr = down.sstr = -960; down.src = 0x10000 + 89 * 960; down.dst = down.src + 3 * 960 + 20;
    Do({down}, "moved 3 rows down and 5 pixels to the right (overlapping, from the last row up)");
    Job side = up; side.src = 0x10000; side.dst = 0x10000 + 12;
    Do({side}, "moved 3 pixels to the right in its own rows (overlapping)");
    Job cut = copy; cut.flags = SOURCE | MASKED; cut.mask = 0xC0001; cut.mstr = 13; cut.skip = 3;
    Do({cut}, "a picture cut out with a mask");
    Job text; text.flags = MASKED; text.px = 2; text.w = 131; text.h = 8; text.dst = 0x5014; text.dstr = 3840;
    text.mask = 0xC1003; text.mstr = 64; text.color = 0x00FFFFFF;
    Do({text}, "text: one colour through a mask");
    text.flags |= OPAQUE; text.back = 0x00102030;
    Do({text}, "text on a colour");
    text.flags |= INVERT;
    Do({text}, "... inverted");
    Job pattern; pattern.flags = PATTERN | OPAQUE; pattern.px = 1; pattern.w = 77; pattern.h = 21; pattern.dst = 0x9002; pattern.dstr = 1920;
    pattern.color = 0xF800F800; pattern.back = 0x001F001F; pattern.skip = 5; pattern.prow = 3; pattern.plog = 3;
    for (int i = 0; i < 8; ++i) pattern.pat[i] = uint16_t(0xF0F0 >> i | 0x1234 * i);
    Do({pattern}, "a pattern of 8 rows in two colours, 16 bits a pixel");
    Job wide; wide.flags = SOURCE; wide.w = 1999; wide.h = 5; wide.dst = 0x20010; wide.dstr = 8192; wide.src = 0x90006; wide.sstr = 8004;
    wide.px = 2; wide.src &= ~3u;
    Do({wide}, "rows of 7,996 bytes");
    Check((Rd(8) & 1) == 1, "she says that she can mix");
    Job glass = copy; glass.flags = SOURCE | MIX | REORDER; glass.order = ARGB; glass.src_alpha = true; glass.src = 0x80004; glass.dst = 0x3008;
    Do({glass}, "a see-through picture, A R G B in memory");
    glass.opacity = 100;
    Do({glass}, "... fainter");
    Job window = copy; window.flags = SOURCE | MIX; window.opacity = 200;
    Do({window}, "a see-through window: only its opacity");
    Job smooth = text; smooth.flags = MIX | ALPHA_MASK; smooth.mask = 0xC1005; smooth.mstr = 140;
    Do({smooth}, "smooth text: one colour, a mask of bytes");
    smooth.flags |= OPAQUE;
    Do({smooth}, "... on a colour");
    smooth.flags ^= OPAQUE | INVERT;
    Do({smooth}, "... inverted");
    Job order = copy; order.flags = SOURCE | REORDER; order.order = ARGB;
    Do({order}, "a copy whose bytes are reordered");
    for (int off = 0; off < 4; ++off) {        // the longest rows, from every place in a beat: do all its beats find room?
        Job far = glass; far.w = 1920; far.h = 6; far.dst = 0x20000 + 4 * off; far.dstr = 7712; far.src = 0x90000 + 4 * Rnd(4); far.sstr = 7700;
        if (!Do({far}, "", true)) { Check(false, "rows of 1,920 pixels, mixed"); break; }
        far.flags = MIX | ALPHA_MASK; far.mask = 0xC1000 + Rnd(128); far.mstr = 1930; far.h = 9;
        if (!Do({far}, "", true)) { Check(false, "rows of 1,920 pixels, mixed through a mask of bytes"); break; }
        far.flags |= SOURCE;
        if (!Do({far}, "", true)) { Check(false, "rows of 1,920 pixels, a picture through a mask of bytes"); break; }
        if (off == 3) Check(true, "rows of 1,920 pixels, mixed, at every place in a beat");
    }
    // every alpha on every difference between source and there (black and white among them)
    bool every = true;
    for (int a = 0; a < 256 && every; a += 1) {
        Job j; j.flags = MIX; j.w = 256; j.h = 4; j.dst = 0x10000; j.dstr = 1024; j.opacity = uint32_t(a); j.color = a & 1 ? 0xFF00FFu : Rnd();
        for (int i = 0; i < 4096; ++i) mem[j.dst + i] = want[j.dst + i] = uint8_t(i / 4 + 85 * (i % 4));
        every = Do({j}, "", true);
    }
    Check(every, "every opacity on every value, as AROS's formula does it");
    bool thin = true;                          // rows of a pixel or two, one request each, while the memory takes none
    for (int m = 0; m < 4; ++m) {
        mood = Mood(m);
        Job j; j.flags = MIX | OPAQUE; j.opacity = 77; j.color = 0x123456; j.back = 0xFEDCBA; j.w = 1 + (m & 1); j.h = 300; j.dst = 0x1000C; j.dstr = 20;
        Job k = j; k.flags = MIX; k.dst = 0x1000C + 8;       // (right after it, on the same beats)
        thin = thin && Do({j, k, j}, "", true);
    }
    mood = BOARD;
    Check(thin, "hundreds of rows a pixel wide, mixed, one job right after the other");
    Job none = fill; none.w = 0;
    Do({none, fill}, "a job without any pixels, then one with");

    // DONE counts, the interrupt
    const uint32_t before = Rd(0) >> 16;
    Wr(4, 0x100);
    fill.flags = IRQ;
    Queue(fill); Plain(fill);
    Finish();
    for (int i = 0; i < 4; ++i) Clock();
    Check(((Rd(0) >> 16) - before & 0xFFFF) == 1 && top->irq, "done: counted, and the interrupt line rises");
    Wr(4, 0x101); for (int i = 0; i < 4; ++i) Clock();
    Check(!top->irq, "... and falls when it's acknowledged");
    fill.flags = 0;

    // The beam: a job that waits starts when the beam has left its lines
    beam = 300;
    Job wait = fill; wait.flags = WAIT; wait.beam0 = 200; wait.beam1 = 400;
    writes = 0; write_log.clear();
    Queue(wait); Plain(wait);
    for (int i = 0; i < 3000; ++i) Clock();
    bool held = writes == 0 && (Rd(0) & 1);
    for (uint32_t line : {200u, 400u}) {                         // (its first and last line too)
        beam = line;
        for (int i = 0; i < 1000; ++i) Clock();
        held = held && writes == 0;
    }
    beam = 401;
    Finish();
    Check(held && writes > 0 && Wrong() == 0, "WAIT: nothing is written while the beam is on its lines, all of it after");
    // The queue: the CPU goes on at once; it's full with 7 waiting
    beam = 300;
    std::vector<Job> many;
    for (int i = 0; i < 8; ++i) { Job j = wait; j.dst += 0x3000 * i; j.color = Color(2); many.push_back(j); }
    for (const Job& j : many) { Queue(j); Plain(j); }
    for (int i = 0; i < 100; ++i) Clock();
    const uint32_t full = Rd(0) >> 4 & 7;
    beam = 0;
    Finish();
    Check(full == 0 && Wrong() == 0, "8 jobs: one started, 7 wait in the queue; all of them done in the end");

    // Thousands of random jobs
    const char* names[] = {"a quick memory", "the board's", "a slow one", "a moody one"};
    for (int m = 0; m < 4; ++m) {
        mood = Mood(m);
        Fresh();
        bool ok = true;
        const int n = mood == SLOW ? rounds / 8 : rounds / 4;
        for (int i = 0; ok && i < n; ++i) {
            std::vector<Job> jobs;
            for (uint32_t k = 1 + Rnd(9); k; --k) jobs.push_back(Random());
            for (const Job& j : jobs) { Queue(j); Plain(j); }
            if (i % 16 == 15 || i == n - 1) {
                ok = Finish() && !Wrong() && broken.empty();
            }
        }
        Finish();
        uint32_t at = 0;
        const int bad = Wrong(&at);
        Check(ok && !bad, "random jobs of every kind, one after the other, with " + std::string(names[m]) +
              (broken.empty() ? "" : ": " + broken) + (bad ? ": " + std::to_string(bad) + " bytes wrong" : ""));
        if (!ok) {                             // find one job that goes wrong by itself
            for (int i = 0; i < 20000; ++i) { Fresh(); if (!Do({Random()}, "one random job", true)) break; }
            break;
        }
    }

    // How fast, with a memory like the board's (without the cache's own work and Iris's share)
    mood = BOARD;
    Job big = fill; big.w = 400; big.h = 100; big.dstr = 3840; big.dst = 0x1000;
    const double f = Speed(big, 40000);
    big.flags = SOURCE; big.sstr = 3840; big.src = 0x1000 + 8 * 3840;
    const double c = Speed(big, 40000);
    Job icon = big; icon.w = 48; icon.h = 48; icon.flags = SOURCE | MASKED; icon.src = 0x80000; icon.sstr = 192; icon.mask = 0xC0000; icon.mstr = 6;
    const double k = Speed(icon, 48 * 48);
    Job line = text; line.w = 512; line.flags = MASKED;
    const double t = Speed(line, 512 * 8);
    Job see = glass; see.w = 400; see.h = 100; see.dst = 0x1000; see.dstr = 3840; see.src = 0x80000; see.sstr = 1600; see.opacity = 255;
    const double g = Speed(see, 40000);
    Job soft = smooth; soft.flags = MIX | ALPHA_MASK; soft.w = 400; soft.h = 100; soft.dst = 0x1000; soft.dstr = 3840; soft.mask = 0xC0000; soft.mstr = 400;
    const double b = Speed(soft, 40000);
    soft.w = 8; soft.h = 12;
    const double ch = Speed(soft, 96);
    std::printf("  (mixed: a see-through picture %.0f, a shadow %.0f, a smooth letter of 8 x 12 %.0f million pixels/s)\n", g, b, ch);
    std::printf("  (at most, in this test's memory: fills %.0f, copies %.0f, cut-out icons %.0f, a line of text %.0f million pixels/s)\n", f, c, k, t);
    Check(f > 200 && c > 90, "fast enough: over 200 million pixels a second filled, over 90 copied");

    std::printf("\nbella test: %s\n", failures ? "FAIL" : "PASS");
    top->final();
    delete top;
    return failures ? 1 : 0;
}
