// ============================================================================
// Mirage 2000 — make test-iris (sim/test/iris_test.cpp)
// ============================================================================
// Iris, the display chip, through the pins. The test is the CPU (--no-cpu: it
// makes the AHB transfers itself) and the monitor is the judge:
//   1. every register (and the palette) reads back what was written
//   2. the beam position, the frame counter and the VBLANK flag
//   3. six screens: every depth (1, 2, 4, 8 bits with the palette, 16 bits
//      RGB 5:6:5), scales from x1 to x6 (and a different one down than
//      across), a screen placed off-center with a border around it, strides
//      wider than the line, screens anywhere in chip RAM. For each, chip RAM
//      and the palette get random contents, and EVERY pixel of the 1920 x 1080
//      picture is compared with a reference worked out here from Iris's
//      description (rtl/iris/iris.v's header), not from its Verilog
//   4. switched off: the test pattern again
// ============================================================================
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "machine.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}

constexpr uint32_t IRIS = 0xEF040000u, CHIP = 0xE8000000u;
enum { CONTROL = 0x00, BASE = 0x04, STRIDE = 0x08, SIZE = 0x0C, POS = 0x10, SCALE = 0x14, BORDER = 0x18,
       BEAM = 0x1C, FRAME = 0x20, STATUS = 0x24, UNDERRUNS = 0x2C, PALETTE = 0x400 };

struct Screen {
    const char* what;
    int depth;                    // 0..5: 1, 2, 4, 8, 16, 32 bits
    uint32_t base, stride;
    int w, h, px, py, sx, sy;
    uint32_t border;
    bool main = false;            // in the CPU's main memory (BASE bit 31), not chip RAM
};

static std::mt19937 rng(2000);
static std::vector<uint8_t> chip(32 << 20);         // what we wrote into chip RAM (32 MB)
static std::vector<uint8_t> dram(128 << 20);        // ... and into main memory (the first 128 MB)
static uint32_t palette[256];

static uint32_t Rgb(uint32_t c) { return 0xFF000000u | c; }

// The hardware cursor (Day 3), when it's on: 32 x 32 pixels of 2 bits, colors 1-3.
struct Cursor {
    bool on = false;
    int x = 0, y = 0, scale = 1;
    uint32_t color[4] = {};
    uint32_t shape[64] = {};              // row r: words 2r (pixels 0-15), 2r+1 (16-31)
};
static Cursor g_cursor;

static uint32_t ScreenReference(const Screen& s, int x, int y);

// What Iris should show at (x, y): the cursor's pixel if it has one there, else the screen's.
static uint32_t Reference(const Screen& s, int x, int y) {
    const Cursor& c = g_cursor;
    if (c.on) {
        const int dx = x - c.x, dy = y - c.y, sc = c.scale ? c.scale : 1;
        if (dx >= 0 && dy >= 0 && dx < 32 * sc && dy < 32 * sc) {
            const int col = dx / sc, row = dy / sc;
            const uint32_t p = (c.shape[row * 2 + col / 16] >> (30 - 2 * (col % 16))) & 3;
            if (p) return Rgb(c.color[p]);
        }
    }
    return ScreenReference(s, x, y);
}

static uint32_t ScreenReference(const Screen& s, int x, int y) {
    const int sx = s.sx ? s.sx : 1, sy = s.sy ? s.sy : 1;
    const std::vector<uint8_t>& mem = s.main ? dram : chip;
    if (x < s.px || x >= s.px + s.w * sx || y < s.py || y >= s.py + s.h * sy) return Rgb(s.border);
    const int col = (x - s.px) / sx, row = (y - s.py) / sy;
    const int bits = 1 << s.depth;
    const uint32_t line = s.base + uint32_t(row) * s.stride;
    const uint32_t bit = uint32_t(col) * bits;
    if (bits == 32) {                                 // the color itself: 0x00RRGGBB
        const uint32_t a = line + bit / 8;
        return Rgb(uint32_t(mem[a]) | uint32_t(mem[a + 1]) << 8 | uint32_t(mem[a + 2]) << 16);
    }
    if (bits == 16) {
        const uint32_t a = line + bit / 8;
        const uint32_t v = mem[a] | mem[a + 1] << 8;
        const uint32_t r5 = v >> 11, g6 = v >> 5 & 63, b5 = v & 31;
        return Rgb((r5 << 3 | r5 >> 2) << 16 | (g6 << 2 | g6 >> 4) << 8 | (b5 << 3 | b5 >> 2));
    }
    const uint8_t byte = mem[line + bit / 8];
    const int in_byte = int(bit % 8);                 // the leftmost pixel is in the high bits
    const uint32_t index = (byte >> (8 - bits - in_byte)) & ((1u << bits) - 1);
    return Rgb(palette[index]);
}

static void Show(Machine& m, const Screen& s) {
    // Random chip RAM where the screen is (whole words: what Iris fetches).
    const uint32_t first = s.base, last = s.base + uint32_t(s.h) * s.stride;
    for (uint32_t a = first; a < last; a += 4) {
        const uint32_t v = rng();
        for (int i = 0; i < 4; ++i) (s.main ? dram : chip)[a + i] = uint8_t(v >> (8 * i));
        if (!s.main) m.BusWrite(CHIP + a, v);
    }
    if (s.main) m.Cpu().LoadDdr(first, &dram[first], last - first);
    for (int i = 0; i < 256; ++i) {
        palette[i] = rng() & 0xFFFFFF;
        m.BusWrite(IRIS + PALETTE + 4 * i, palette[i]);
    }
    m.BusWrite(IRIS + BASE, s.base | (s.main ? 0x80000000u : 0));
    m.BusWrite(IRIS + STRIDE, s.stride);
    m.BusWrite(IRIS + SIZE, uint32_t(s.h) << 16 | uint32_t(s.w));
    m.BusWrite(IRIS + POS, uint32_t(s.py) << 16 | uint32_t(s.px));
    m.BusWrite(IRIS + SCALE, uint32_t(s.sy) << 16 | uint32_t(s.sx));
    m.BusWrite(IRIS + BORDER, s.border);
    m.BusWrite(IRIS + CONTROL, uint32_t(s.depth) << 4 | 1);
    m.Run(kClocksPerFrame);                           // a whole picture drawn with it ...
    m.BusWrite(IRIS + UNDERRUNS, 0);
    m.Run(kClocksPerFrame);                           // ... and one more, counting underruns
    const uint32_t under = m.BusRead(IRIS + UNDERRUNS);

    const Monitor& mon = m.Screen();
    int bad = 0, fx = 0, fy = 0;
    uint32_t got = 0, want = 0;
    for (int y = 0; y < 1080; ++y)
        for (int x = 0; x < 1920; ++x) {
            const uint32_t g = mon.Frame()[size_t(y) * 1920 + x], w = Reference(s, x, y);
            if (g != w) {
                if (!bad) { fx = x; fy = y; got = g; want = w; }
                ++bad;
            }
        }
    char buf[200];
    if (bad)
        std::snprintf(buf, sizeof buf, "%s: %d pixels differ (first at x=%d y=%d: 0x%06X, expected 0x%06X)", s.what, bad,
                      fx, fy, got & 0xFFFFFF, want & 0xFFFFFF);
    else
        std::snprintf(buf, sizeof buf, "%s: all 2,073,600 pixels as expected%s", s.what,
                      under ? "" : ", no underruns");
    Check(bad == 0 && under == 0, under ? std::string(buf) + " (but " + std::to_string(under) + " UNDERRUNS)" : buf);
}

int main(int argc, char** argv) {
    std::vector<std::string> args(argv, argv + argc);
    args.push_back("--no-cpu");
    std::vector<char*> av;
    for (auto& a : args) av.push_back(a.data());
    Machine m(int(av.size()), av.data());
    m.Reset();
    m.Run(3 * kClocksPerFrame);                       // the monitor locks on (the test pattern)
    char buf[200];

    // Two halves, side by side (make test-iris): IRIS_PART=1 or 2; without it, both.
    const char* part = std::getenv("IRIS_PART");
    const bool half1 = !part || *part != '2', half2 = !part || *part != '1';

    if (half1) std::printf("Registers\n");
    if (half1)
    {
        const uint32_t control = m.BusRead(IRIS + CONTROL), size = m.BusRead(IRIS + SIZE),
                       scale = m.BusRead(IRIS + SCALE);
        std::snprintf(buf, sizeof buf, "after reset: off, 8 bits, 640 x 360 x3 (CONTROL 0x%02X SIZE 0x%08X SCALE 0x%05X)",
                      control, size, scale);
        Check(control == 0x30 && size == (360u << 16 | 640u) && scale == 0x30003u, buf);
        struct { uint32_t off, value; } regs[] = {{BASE, 0x8FFFFFFCu}, {STRIDE, 0xFFFCu}, {SIZE, 0x07FF0FFFu},
                                                  {POS, 0x07FF0FFFu}, {SCALE, 0x000F000Fu}, {BORDER, 0x00FFFFFFu}};
        bool ok = true;
        for (auto r : regs) {
            m.BusWrite(IRIS + r.off, 0xFFFFFFFFu);
            ok &= m.BusRead(IRIS + r.off) == r.value;
        }
        Check(ok, "every register reads back what it holds (all ones written: only its own bits come back)");
        ok = true;
        for (int i = 0; i < 256; ++i) m.BusWrite(IRIS + PALETTE + 4 * i, uint32_t(i) * 0x010203u);
        for (int i = 0; i < 256; ++i) ok &= m.BusRead(IRIS + PALETTE + 4 * i) == ((uint32_t(i) * 0x010203u) & 0xFFFFFF);
        Check(ok, "all 256 palette entries read back");
    }

    if (half1) std::printf("The beam, frames and VBLANK\n");
    if (half1)
    {
        const uint32_t f0 = m.BusRead(IRIS + FRAME);
        m.BusWrite(IRIS + STATUS, 1);
        const uint32_t st0 = m.BusRead(IRIS + STATUS);
        m.Run(kClocksPerFrame);
        const uint32_t f1 = m.BusRead(IRIS + FRAME), st1 = m.BusRead(IRIS + STATUS);
        m.BusWrite(IRIS + STATUS, 1);
        const uint32_t st2 = m.BusRead(IRIS + STATUS);
        std::snprintf(buf, sizeof buf, "FRAME counts pictures (%u -> %u in one frame's time)", f0, f1);
        Check(f1 == f0 + 1, buf);
        Check(st0 == 0 && st1 == 1 && st2 == 0, "VBLANK: set once a picture ends, cleared by writing 1");
        // The interrupt line (cpu_irq[0]): VBLANK & IRQEN.
        m.BusWrite(IRIS + 0x28, 1);
        const bool low = (m.IrqPins() & 1) == 0;            // (VBLANK was just cleared)
        m.Run(kClocksPerFrame);
        const bool high = (m.IrqPins() & 1) == 1 && m.BusRead(IRIS + 0x28) == 1;
        m.BusWrite(IRIS + STATUS, 1);
        const bool low2 = (m.IrqPins() & 1) == 0;
        m.BusWrite(IRIS + 0x28, 0);
        Check(low && high && low2, "IRQEN: the interrupt line rises with VBLANK and falls when it's cleared");
        // BEAM moves with the clock: read it twice, 1000 clocks apart (same line or the next).
        const uint32_t b0 = m.BusRead(IRIS + BEAM);
        m.Run(1000);
        const uint32_t b1 = m.BusRead(IRIS + BEAM);
        const int x0 = int(b0 & 0xFFF), y0 = int(b0 >> 16), x1 = int(b1 & 0xFFF), y1 = int(b1 >> 16);
        const int moved = (y1 - y0) * 2200 + (x1 - x0);
        std::snprintf(buf, sizeof buf, "BEAM: (%d, %d) then (%d, %d): %d clocks on (1000 + the read itself)", x0, y0, x1,
                      y1, moved);
        Check(moved >= 1000 && moved <= 1010, buf);
    }

    if (half1) std::printf("Screens (random chip RAM and palette; every pixel against the reference)\n");
    const Screen screens[] = {
        {"8 bits, 640 x 360 x3 (the main game mode)", 3, 0x00000, 640, 640, 360, 0, 0, 3, 3, 0x000000},
        {"4 bits, 960 x 540 x2 (the desktop's size)", 2, 0x01000, 480, 960, 540, 0, 0, 2, 2, 0x000000},
        {"16 bits, 320 x 180 x6", 4, 0x40000, 640, 320, 180, 0, 0, 6, 6, 0x000000},
        {"1 bit, 1920 x 1080 x1 (native)", 0, 0x00000, 240, 1920, 1080, 0, 0, 1, 1, 0x000000},
        {"2 bits, 101 x 50 at (333, 222), x5 across, x3 down, stride 32, border", 1, 0x7E000, 32, 101, 50, 333, 222, 5, 3,
         0x123456},
        {"16 bits, 7 x 5 at (1910, 1075) x2, running off the right and bottom edges", 4, 0x10000, 16, 7, 5, 1910, 1075, 2,
         2, 0x8040C0},
    };
    if (half1) for (const Screen& s : screens) Show(m, s);

    if (half1) std::printf("Bandwidth: Mira shares the chip RAM (one SDRAM module) between Iris and the CPU\n");
    if (half1)
    {
        // The CPU reading chip RAM nonstop for `frames` pictures: how many reads, the slowest.
        auto hammer = [&](int frames, int& reads, uint64_t& slowest) {
            reads = 0;
            slowest = 0;
            const uint64_t end = m.Cycles() + uint64_t(frames) * kClocksPerFrame;
            while (m.Cycles() < end) {
                const uint64_t c0 = m.Cycles();
                m.BusRead(CHIP + 4 * uint32_t((reads * 7919) % 2000000));
                slowest = std::max<uint64_t>(slowest, m.Cycles() - c0);
                ++reads;
            }
        };
        // The desktop at 16 bits: 960 x 540 shown x2, 62 MB/s.
        Show(m, {"16 bits, 960 x 540 x2 (the desktop at 16 bits), at 1 MB", 4, 0x100000, 1920, 960, 540, 0, 0, 2, 2, 0});
        m.BusWrite(IRIS + UNDERRUNS, 0);
        int reads;
        uint64_t slowest;
        hammer(2, reads, slowest);
        uint32_t under = m.BusRead(IRIS + UNDERRUNS);
        std::snprintf(buf, sizeof buf, "... with the CPU reading chip RAM nonstop: no underruns (%d reads in 2 pictures, "
                      "the slowest %llu clocks: never shut out)", reads, (unsigned long long)slowest);
        Check(under == 0 && slowest < 200, under ? std::string(buf) + " (" + std::to_string(under) + " UNDERRUNS)" : buf);
        // The desktop at 32 bits: 960 x 540 shown x2, 124 MB/s; a source line is 960 words, and since
        // Day 5 it has two line times to arrive (it's fetched as soon as a line buffer is free).
        Show(m, {"32 bits, 960 x 540 x2 (the desktop in true colour), at 3 MB", 5, 0x300000, 3840, 960, 540, 0, 0, 2, 2, 0});
        m.BusWrite(IRIS + UNDERRUNS, 0);
        hammer(2, reads, slowest);
        under = m.BusRead(IRIS + UNDERRUNS);
        std::snprintf(buf, sizeof buf, "... with the CPU reading chip RAM nonstop: no underruns (%d reads in 2 pictures, "
                      "the slowest %llu clocks)", reads, (unsigned long long)slowest);
        Check(under == 0 && slowest < 200, under ? std::string(buf) + " (" + std::to_string(under) + " UNDERRUNS)" : buf);
        Show(m, {"32 bits, 640 x 360 x3 (the main game mode in true colour)", 5, 0x600000, 2560, 640, 360, 0, 0, 3, 3, 0});
        // A full-HD screen at 16 bits: 1920 x 1080 x1, 249 MB/s: one module's whole speed, nearly.
        m.BusWrite(IRIS + BASE, 0x200000);
        m.BusWrite(IRIS + STRIDE, 3840);
        m.BusWrite(IRIS + SIZE, 1080u << 16 | 1920u);
        m.BusWrite(IRIS + POS, 0);
        m.BusWrite(IRIS + SCALE, 0x10001);
        m.BusWrite(IRIS + CONTROL, 4u << 4 | 1);
        m.Run(kClocksPerFrame);
        m.BusWrite(IRIS + UNDERRUNS, 0);
        m.Run(kClocksPerFrame);
        const uint32_t alone = m.BusRead(IRIS + UNDERRUNS);
        m.BusWrite(IRIS + UNDERRUNS, 0);
        hammer(1, reads, slowest);
        under = m.BusRead(IRIS + UNDERRUNS);
        std::snprintf(buf, sizeof buf, "1920 x 1080 at 16 bits (249 MB/s) with the CPU busy too: more than the module gives, "
                      "and Iris counts it: %u of 1080 lines late (alone: %u)", under, alone);
        Check(under > 0, buf);
        std::printf("    (the SDRAM model: %.0f MHz, %llu reads, %llu writes, %llu row changes, %llu refreshes)\n",
                    m.ChipRam().MHz(), (unsigned long long)m.ChipRam().reads, (unsigned long long)m.ChipRam().writes,
                    (unsigned long long)m.ChipRam().row_misses, (unsigned long long)m.ChipRam().refreshes);
    }

    if (half2) std::printf("Screens in the CPU's main memory (a line at a time, through rtl/mira/scan.v)\n");
    if (half2)
    {
        Show(m, {"32 bits, 960 x 540 x2 (the desktop), starting in the middle of a block", 5, 0x1234564, 3856, 960, 540, 0, 0,
                 2, 2, 0, true});
        Show(m, {"8 bits, 640 x 360 x3, at the end of 128 MB", 3, 0x7FC0000, 640, 640, 360, 0, 0, 3, 3, 0, true});
        Show(m, {"32 bits, 1024 x 540 x1 (the longest line there is), 4 bytes before a block", 5, 0x20001FC, 5000, 1024, 540,
                 100, 100, 1, 1, 0x102030, true});
        Show(m, {"16 bits, 1920 x 1080 x1: 249 MB/s, too much for chip RAM", 4, 0x3000008, 3840, 1920, 1080, 0, 0, 1, 1, 0,
                 true});
        for (int i = 0; i < 5; ++i) {                     // any size, place and depth
            Screen s{};
            s.main = true;
            s.depth = int(rng() % 6);
            s.w = 1 + int(rng() % (s.depth == 5 ? 1024 : 1920));
            s.h = 1 + int(rng() % 300);
            s.px = int(rng() % 600); s.py = int(rng() % 400);
            s.sx = 1 + int(rng() % 4); s.sy = 1 + int(rng() % 4);
            s.base = (rng() % (100u << 20)) & ~3u;
            s.stride = ((((uint32_t(s.w) << s.depth) + 31) / 32) + rng() % 200) * 4;
            s.border = rng() & 0xFFFFFF;
            const std::string what = "random: " + std::to_string(1 << s.depth) + " bits, " + std::to_string(s.w) + " x " +
                                     std::to_string(s.h) + " at (" + std::to_string(s.px) + ", " + std::to_string(s.py) + ") x" +
                                     std::to_string(s.sx) + "/x" + std::to_string(s.sy);
            s.what = what.c_str();
            Show(m, s);
        }
        // From one memory to the other at any moment, for some pictures; whatever comes of the
        // lines on their way, the next whole picture must be right.
        for (int round = 0; round < 2; ++round) {
            const uint64_t end = m.Cycles() + 2 * kClocksPerFrame;
            m.BusWrite(IRIS + STRIDE, 3840);
            m.BusWrite(IRIS + SIZE, 1080u << 16 | 960u);
            m.BusWrite(IRIS + CONTROL, 5u << 4 | 1);
            while (m.Cycles() < end) {
                m.BusWrite(IRIS + BASE, (rng() & 0x80000000u) | (rng() & 0xFFFFFC));
                m.BusWrite(IRIS + POS, (rng() % 1000) << 16);      // (a new first line, sooner or later)
                m.BusWrite(IRIS + SCALE, (1 + rng() % 2) << 16 | 2);
                m.Run(1 + rng() % 20000);
            }
            Show(m, {round ? "after switching memories hundreds of times: a screen in main memory"
                           : "after switching memories hundreds of times: a screen in chip RAM",
                     5, 0x500000, 3840, 960, 540, 0, 0, 2, 2, 0, round != 0});
        }
    }

    if (half1) std::printf("The cursor (a hardware sprite: 32 x 32, 3 colors + transparent)\n");
    if (half1)
    {
        Cursor& c = g_cursor;
        for (auto& w : c.shape) w = rng();
        for (int i = 1; i < 4; ++i) c.color[i] = rng() & 0xFFFFFF;
        for (int i = 0; i < 64; ++i) m.BusWrite(IRIS + 0x100 + 4 * i, c.shape[i]);
        for (int i = 1; i < 4; ++i) m.BusWrite(IRIS + 0x44 + 4 * i, c.color[i]);
        bool back = true;
        for (int i = 0; i < 64; ++i) back &= m.BusRead(IRIS + 0x100 + 4 * i) == c.shape[i];
        Check(back, "the shape's 64 words read back");
        c.on = true;
        c.x = 1000; c.y = 500; c.scale = 2;
        m.BusWrite(IRIS + 0x40, uint32_t(c.y) << 16 | uint32_t(c.x));
        m.BusWrite(IRIS + 0x44, uint32_t(c.scale) << 8 | 1);
        Check(m.BusRead(IRIS + 0x44) == 0x201u && m.BusRead(IRIS + 0x40) == (500u << 16 | 1000u),
              "CURSOR_CTRL and CURSOR_POS read back");
        Show(m, {"x2 at (1000, 500), over the 8-bit main game mode", 3, 0x00000, 640, 640, 360, 0, 0, 3, 3, 0x000000});
        c.x = 1890; c.y = 1060; c.scale = 1;
        m.BusWrite(IRIS + 0x40, uint32_t(c.y) << 16 | uint32_t(c.x));
        m.BusWrite(IRIS + 0x44, 1u << 8 | 1);
        Show(m, {"x1 at (1890, 1060), running off the edges, over a border", 1, 0x7E000, 32, 101, 50, 333, 222, 5, 3, 0x123456});
        c.on = false;
        m.BusWrite(IRIS + 0x44, 0);
        Show(m, {"VISIBLE = 0: no cursor", 3, 0x00000, 640, 640, 360, 0, 0, 3, 3, 0x000000});
    }

    std::printf("Switched off\n");
    {
        m.BusWrite(IRIS + CONTROL, 0x30);
        m.SetSwitches(0);
        m.Run(2 * kClocksPerFrame);
        // The color bars, every pixel of a line, edges included: a pipeline a clock
        // too long shifts them by a pixel (it did, the first time: make test-video
        // caught it; this test only looked at the middle of the bars then).
        static const uint32_t kBars[8] = {0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00, 0xFF00FF, 0xFF0000, 0x0000FF, 0x000000};
        const Monitor& mon = m.Screen();
        bool bars = true;
        for (int x = 0; x < 1920; ++x) bars &= mon.Frame()[500 * 1920 + x] == Rgb(kBars[x / 240]);
        Check(bars, "ENABLE = 0: the test pattern shows again (the color bars, edges exactly in place)");
    }

    std::printf(g_failures ? "\niris test: FAIL (%d)\n" : "\niris test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
