// ============================================================================
// Mirage 2000 — make test-l2 (sim/test/l2cache_test.cpp)
// ============================================================================
// The board's second-level cache (boards/tang_console/l2cache.v) between a model
// of the CPU's memory port and a model of Gowin's DDR3 controller.
//
// The CPU side does what the A25 may do on AHB, and much it hopefully doesn't:
//   the L1 caches' traffic (4 words of 8 bytes, wrapping or not), single
//   transfers of 1 to 8 bytes, long bursts across lines, bursts of smaller words,
//   BUSY pauses inside bursts, idle clocks or none at all in between
// The DDR3 side takes commands when it likes, answers late, in order.
// Every byte read is compared with a plain copy of memory. The addresses crowd
// into a few sets, so lines keep being thrown out and coming back.
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <deque>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "Vl2cache.h"
#include "verilated.h"

static int g_errors = 0;
static uint64_t g_clock = 0;
static void Error(const std::string& w) {
    if (g_errors < 20) std::printf("  FAIL  (clock %llu) %s\n", (unsigned long long)g_clock, w.c_str());
    ++g_errors;
}
static void Check(bool ok, const std::string& w) { std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", w.c_str()); if (!ok) ++g_errors; }
static std::mt19937 g_rng(256);
static uint32_t Random(uint32_t n) { return g_rng() % n; }

// Memory nobody wrote yet holds a pattern of its own address
struct Memory {
    std::unordered_map<uint32_t, uint64_t> w;                   // by 8-byte word
    static uint64_t Fresh(uint32_t a) { return (uint64_t(a) * 0x9E3779B97F4A7C15ull) ^ 0x0123456789ABCDEFull; }
    uint64_t Get(uint32_t a) const { auto i = w.find(a >> 3); return i == w.end() ? Fresh(a >> 3) : i->second; }
    void Put(uint32_t a, uint64_t v, uint64_t mask) { w[a >> 3] = (Get(a) & ~mask) | (v & mask); }
};
static Memory g_want, g_ddr;

// ---- Gowin's DDR3 controller ----
struct Ddr {
    int ready = 100, latency = 25, jitter = 0;                  // % of clocks it takes a command; clocks to the answer
    struct Answer { uint64_t at; uint64_t lo, hi; };
    std::deque<Answer> q;
    uint64_t reads = 0, writes = 0;
} g_mem;

static Vl2cache* top;

// ---- The CPU ----
struct Beat { uint32_t addr; int size; bool write; int trans; int burst; uint64_t data; int idle; };   // idle: IDLE (or BUSY) clocks before it
static std::deque<Beat> g_todo;
struct Phase { bool on = false; Beat b; uint64_t since = 0; bool first = false; } g_data;
static uint64_t g_beats = 0, g_waits = 0;

// ---- Iris, at the scan port: 512 bytes at a time ----
// What must come: what the CPU has written. (Something written in the last few thousand clocks
// may still be on its way in either direction: then the old value is right too.)
struct Scan {
    int every = 0;                                              // a new request this often (0: never)
    bool asking = false; uint32_t at = 0; uint64_t next = 0;
    std::deque<uint32_t> want;                                  // the 16-byte pieces still to come
    uint64_t pieces = 0, young = 0;
    uint32_t from = 0;                                          // != 0: from here on, one after the other
} g_scan;
static std::unordered_map<uint32_t, uint64_t> g_when;           // when a word was last written
static uint32_t Address();
static uint64_t Mask(const Beat& b) {
    const int bytes = 1 << b.size, sh = 8 * int(b.addr & 7);
    return (bytes == 8 ? ~0ull : ((1ull << (8 * bytes)) - 1)) << sh;
}

static void Clock() {
    // the address phase on the wires
    Beat* next = g_todo.empty() ? nullptr : &g_todo.front();
    const bool pause = next && next->idle > 0;
    if (next && !pause) {
        top->haddr = next->addr | (Random(2) ? 0 : 0); top->htrans = uint8_t(next->trans); top->hwrite = next->write;
        top->hsize = uint8_t(next->size); top->hburst = uint8_t(next->burst);
    } else if (next && next->trans == 3) {                      // BUSY, with the address to come
        top->haddr = next->addr; top->htrans = 1; top->hwrite = next->write; top->hsize = uint8_t(next->size); top->hburst = uint8_t(next->burst);
    } else {
        top->haddr = g_rng(); top->htrans = 0; top->hwrite = uint8_t(Random(2)); top->hsize = uint8_t(Random(4)); top->hburst = uint8_t(Random(8));
    }
    // the data phase: a write's bytes, garbage in the lanes that don't count
    const uint64_t junk = uint64_t(g_rng()) << 32 | g_rng();
    top->hwdata = g_data.on && g_data.b.write ? (g_data.b.data & Mask(g_data.b)) | (junk & ~Mask(g_data.b)) : junk;
    // the DDR3
    top->m_ready = int(Random(100)) < g_mem.ready;
    const bool answer = !g_mem.q.empty() && g_mem.q.front().at <= g_clock;
    top->m_rvalid = answer;
    for (int i = 0; i < 4; ++i) top->m_rdata[i] = uint32_t(g_rng());
    if (answer) {
        const auto& a = g_mem.q.front();
        top->m_rdata[0] = uint32_t(a.lo); top->m_rdata[1] = uint32_t(a.lo >> 32); top->m_rdata[2] = uint32_t(a.hi); top->m_rdata[3] = uint32_t(a.hi >> 32);
    }
    if (!g_scan.asking && g_scan.every && g_clock >= g_scan.next && g_scan.want.size() < 32) {
        g_scan.asking = true;
        g_scan.at = (g_scan.from ? g_scan.from : Address()) >> 9;
        if (g_scan.from) g_scan.from += 512;
        g_scan.next = g_clock + uint64_t(g_scan.every);
    }
    top->s_req = g_scan.asking; top->s_at = g_scan.asking ? g_scan.at : g_rng() & 0x7FFFF;
    top->clk = 0; top->eval();
    if (top->s_valid) {
        if (g_scan.want.empty()) Error("the scan port answers without a question");
        else {
            for (int h = 0; h < 2; ++h) {
                const uint32_t a = g_scan.want.front() + uint32_t(h) * 8;
                const uint64_t got = uint64_t(top->s_data[2 * h + 1]) << 32 | top->s_data[2 * h];
                if (got != g_want.Get(a)) {
                    const auto w = g_when.find(a >> 3);
                    if (w != g_when.end() && g_clock - w->second < 3000) ++g_scan.young;
                    else Error("the scan port: old data at " + std::to_string(a));
                }
            }
            g_scan.want.pop_front(); ++g_scan.pieces;
        }
    }

    // what happens at this edge
    if (answer) g_mem.q.pop_front();
    if (top->m_en) {
        if (!top->m_ready) Error("a command while the controller can't take one");
        const uint32_t a = uint32_t(top->m_addr) << 4;
        if (top->m_we) {
            g_ddr.Put(a, uint64_t(top->m_wdata[1]) << 32 | top->m_wdata[0], ~0ull);
            g_ddr.Put(a + 8, uint64_t(top->m_wdata[3]) << 32 | top->m_wdata[2], ~0ull);
            ++g_mem.writes;
        } else {
            uint64_t at = g_clock + uint64_t(g_mem.latency) + (g_mem.jitter ? Random(uint32_t(g_mem.jitter)) : 0);
            if (!g_mem.q.empty() && at <= g_mem.q.back().at) at = g_mem.q.back().at + 1;
            g_mem.q.push_back({at, g_ddr.Get(a), g_ddr.Get(a + 8)});
            ++g_mem.reads;
        }
    }
    static uint64_t stuck = 0;
    if (top->hreadyout) {
        stuck = 0;
        if (g_data.on) {
            const Beat& b = g_data.b;
            if (b.write) { g_want.Put(b.addr, b.data, Mask(b)); g_when[b.addr >> 3] = g_clock; }
            else if ((top->hrdata ^ g_want.Get(b.addr)) & Mask(b)) {
                char s[160];
                std::snprintf(s, sizeof s, "read %08x (size %d): %016llx, not %016llx", b.addr, b.size,
                              (unsigned long long)(top->hrdata & Mask(b)), (unsigned long long)(g_want.Get(b.addr) & Mask(b)));
                Error(s);
            }
            ++g_beats;
        }
        g_data.on = false;
        if (next && !pause) { g_data.on = true; g_data.b = *next; g_todo.pop_front(); }
        else if (pause) --next->idle;
    } else {
        if (g_data.on) ++g_waits;
        if (++stuck == 5000) { Error("hreadyout stays low"); g_todo.clear(); }
    }
    top->clk = 1; top->eval();
    ++g_clock;
    if (top->s_take) {
        if (!g_scan.asking) Error("the scan port takes what wasn't asked");
        g_scan.asking = false;
        for (uint32_t i = 0; i < 32; ++i) g_scan.want.push_back((g_scan.at << 9) + 16 * i);
    }
}
static bool Run() { while ((!g_todo.empty() || g_data.on) && g_errors < 20) Clock(); return g_errors == 0; }

static uint64_t R64() { return uint64_t(g_rng()) << 32 | g_rng(); }
static void Burst(uint32_t a, int size, int n, int burst, bool write, int idle, bool busy) {
    const uint32_t step = 1u << size, wrap = burst == 2 || burst == 4 || burst == 6 ? step * uint32_t(n) : 0;
    for (int i = 0; i < n; ++i) {
        const uint32_t b = wrap ? (a & ~(wrap - 1)) | ((a + uint32_t(i) * step) & (wrap - 1)) : a + uint32_t(i) * step;
        g_todo.push_back({b, size, write, i ? 3 : 2, burst, R64(), i ? (busy && !Random(4) ? 1 + int(Random(3)) : 0) : idle});
    }
}
static uint32_t Address() {
    switch (Random(4)) {
        case 0:  return (Random(12) << 16 | Random(4) << 6 | Random(64));                      // few sets, 12 lines each for 4 ways
        case 1:  return (Random(4096) << 16 | Random(3) << 6 | Random(64));                    // ... thousands of lines each
        case 2:  return Random(0x40000);                                                        // about as much as the cache holds
        default: return Random(0x10000000);                                                     // anywhere
    }
}
static void Mix(int n, int kind, int idle_max) {
    for (int i = 0; i < n; ++i) {
        const uint32_t a = Address();
        const bool w = Random(5) < 2;
        const int idle = Random(3) ? 0 : int(Random(uint32_t(idle_max) + 1));
        switch (kind == 0 ? Random(2) : Random(8)) {
            case 0:  Burst(a & ~7u, 3, 4, 2, w, idle, false); break;                            // WRAP4: a cache line, the wanted word first
            case 1:  Burst(a & ~31u, 3, 4, 3, w, idle, false); break;                           // INCR4
            case 2:  { const int s = int(Random(4)); Burst(a & ~((1u << s) - 1), s, 1, 0, w, idle, false); break; }
            case 3:  { const int s = int(Random(4)); Burst(a & ~((1u << s) - 1), s, 1 + int(Random(30)), 1, w, idle, true); break; }   // INCR
            case 4:  Burst(a & ~3u, 2, 8, 4, w, idle, true); break;                             // WRAP8 of words
            case 5:  Burst(a & ~7u, 3, 8, 4, w, idle, true); break;                             // WRAP8 of 8 bytes: two half lines
            case 6:  Burst(a & ~7u, 3, 4, 2, w, idle, true); break;
            default: Burst(a & ~7u, 3, 4, 2, true, 0, false); Burst(a & ~7u, 3, 4, 2, false, 0, false); break;  // written, read at once
        }
        if (!Random(3)) { const uint32_t c = Address() & ~7u; Burst(c, 3, 4, 2, false, 0, false); Burst(c ^ 0x10000, 3, 4, 2, true, 0, false); }
        if (g_todo.size() > 300 && !Run()) return;
    }
    Run();
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vl2cache;
    top->rst = 1; for (int i = 0; i < 10; ++i) Clock();
    top->rst = 0;
    // memory starts the same on both sides (Memory::Fresh)
    struct { const char* name; int ready, latency, jitter, kind, idle, n, scan; } runs[] = {
        {"the L1 caches' lines, one after the other", 100, 25, 0, 0, 0, 60000, 0},
        {"... a slow, irregular DDR3",                 40, 20, 40, 0, 6, 40000, 0},
        {"everything AHB allows, a quick DDR3",       100, 8, 0, 1, 0, 60000, 0},
        {"everything AHB allows, a slow DDR3",         30, 15, 60, 1, 10, 60000, 0},
        {"the same with Iris reading a true-colour desktop", 100, 25, 0, 1, 4, 60000, 412},
        {"... and Iris asking all the time, a quick DDR3",    100, 8, 0, 1, 0, 40000, 1},
        {"... and a slow, irregular one",                      40, 20, 40, 1, 10, 40000, 1},
    };
    for (auto& r : runs) {
        g_mem.ready = r.ready; g_mem.latency = r.latency; g_mem.jitter = r.jitter;
        g_scan.every = r.scan;
        const uint64_t pc = g_scan.pieces, yg = g_scan.young;
        const uint64_t b = g_beats, rd = g_mem.reads, wr = g_mem.writes; const int e = g_errors;
        Mix(r.n, r.kind, r.idle);
        Check(g_errors == e, std::string(r.name) + ": " + std::to_string(g_beats - b) + " transfers; the DDR3: " +
              std::to_string((g_mem.reads - rd) / 4) + " lines read, " + std::to_string((g_mem.writes - wr) / 4) + " written" +
              (r.scan ? "; Iris: " + std::to_string((g_scan.pieces - pc) / 32) + " x 512 bytes (" + std::to_string(g_scan.young - yg) + " words just being written)" : ""));
        if (g_errors >= 20) break;
    }
    // the picture of memory at rest: written, a moment later read by Iris, exactly right
    if (g_errors < 20) {
        const int e = g_errors;
        g_mem.ready = 100; g_mem.jitter = 0; g_mem.latency = 25; g_scan.every = 0;
        for (uint32_t a = 0x6000000; a < 0x6000000 + 0x30000; a += 32) { if (Random(3)) Burst(a, 3, 4, 2, true, 0, false); if (g_todo.size() > 300) Run(); }
        Run();
        for (int i = 0; i < 4000; ++i) Clock();
        const uint64_t yg = g_scan.young, pc = g_scan.pieces, t = g_clock;
        g_scan.from = 0x6000000; g_scan.every = 1;
        while (g_scan.pieces < pc + 0x30000 / 16) Clock();
        g_scan.every = 0;
        Check(g_errors == e && g_scan.young == yg, "192 KB just written, then read by Iris: every word right (" +
              std::to_string(double(g_clock - t) / (0x30000 / 512)) + " clocks for 512 bytes, all of it changed)");
        while (g_scan.asking || !g_scan.want.empty()) Clock();
        const uint64_t t2 = g_clock, p2 = g_scan.pieces;
        g_scan.from = 0x6000000; g_scan.every = 1;
        while (g_scan.pieces < p2 + 0x30000 / 16) Clock();
        g_scan.every = 0; g_scan.from = 0;
        std::printf("        (again, nothing changed: %.0f clocks for 512 bytes)\n", double(g_clock - t2) / (0x30000 / 512));
        while (g_scan.asking || !g_scan.want.empty()) Clock();
    }
    // everything ever written, read back
    if (g_errors < 20) {
        std::vector<uint32_t> all; for (auto& p : g_want.w) all.push_back(p.first << 3);
        const int e = g_errors;
        g_mem.ready = 100; g_mem.jitter = 0; g_mem.latency = 25;
        for (uint32_t a : all) { Burst(a, 3, 1, 0, false, 0, false); if (g_todo.size() > 300) Run(); }
        Run();
        Check(g_errors == e, "all " + std::to_string(all.size()) + " words ever written read back right");
        // how quick it is
        auto time = [&](const char* name, uint32_t from, uint32_t bytes, bool w, int passes) {
            for (int p = 0; p < passes; ++p) {
                const uint64_t t = g_clock;
                for (uint32_t a = from; a < from + bytes; a += 32) { Burst(a, 3, 4, 2, w, 0, false); if (g_todo.size() > 300) Run(); }
                Run();
                if (p == passes - 1) std::printf("        %s: %.1f clocks for 32 bytes\n", name, double(g_clock - t) / (bytes / 32));
            }
        };
        time("reading 128 KB again (hits)", 0x3000000, 0x20000, false, 2);
        time("reading 1 MB (misses, the DDR3 answers after 25)", 0x4000000, 0x100000, false, 1);
        time("writing 128 KB again (hits)", 0x3000000, 0x20000, true, 2);
        time("writing 1 MB", 0x5000000, 0x100000, true, 1);
    }
    std::printf(g_errors ? "\nl2cache test: FAIL\n" : "\nl2cache test: PASS\n");
    return g_errors ? 1 : 0;
}
