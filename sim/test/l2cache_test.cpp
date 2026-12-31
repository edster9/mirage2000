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
// Bella, the blitter, reads and writes too, all over the CPU's lines (but not the very bytes the CPU
// is busy with: nobody could say what's right then). Bytes she has to leave alone are often just those.
// Every byte read is compared with a plain copy of memory. The addresses crowd
// into a few sets, so lines keep being thrown out and coming back.
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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

// ---- Bella, at her port: up to 512 bytes at a time, read or written ----
struct Bella {
    int every = 0;
    bool asking = false, we = false; uint32_t at = 0, n = 0; uint64_t next = 0;
    struct Piece { uint32_t at; uint64_t d[2]; uint16_t be; uint64_t since; };      // (be: for a read, which words count)
    std::deque<Piece> out, want;                                // still to be written; answers still to come
    uint64_t pieces_r = 0, pieces_w = 0, asked = 0;
    uint32_t from = 0; bool all = false; uint32_t word = 0;                        // for measuring: from here on; every byte
} g_bella;
static std::unordered_map<uint32_t, int> g_cpu, g_hers;         // words the CPU has in its queue; words Bella's busy with
static void Drop(std::unordered_map<uint32_t, int>& m, uint32_t w) { auto i = m.find(w); if (i != m.end() && --i->second == 0) m.erase(i); }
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
    if (!g_bella.asking && g_bella.every && g_clock >= g_bella.next && g_bella.want.size() < 64 && g_bella.out.empty()) {
        Bella& b = g_bella;
        if (!b.from) b.we = Random(2);
        b.at = (b.from ? b.from : Address()) >> 4;
        const uint32_t room = 31 - (b.at & 31);
        b.n = b.from ? 31 : Random(4) ? Random(room + 1) : Random(room < 3 ? room + 1 : 4);
        if (b.from) b.from += 512;
        if (b.word) { b.we = true; b.at = b.word >> 4; b.n = 0; }
        for (uint32_t i = 0; i <= b.n; ++i) {
            Bella::Piece p{(b.at + i) << 4, {uint64_t(g_rng()) << 32 | g_rng(), uint64_t(g_rng()) << 32 | g_rng()}, 0, 0};
            p.be = b.all || Random(2) ? 0xFFFF : uint16_t(g_rng());
            if (b.word) p.be = b.word & 8 ? 0xFF00 : 0x00FF;
            for (uint32_t h = 0; h < 2; ++h) {
                const uint32_t w = (p.at >> 3) + h;
                if (g_cpu.count(w)) p.be &= h ? 0x00FF : 0xFF00;                    // the CPU's: not to be touched
                if (!((p.be >> (8 * h)) & 0xFF)) continue;
                ++g_hers[w];
                if (!b.we) p.d[h] = g_want.Get(w << 3);                             // (she may write it herself before it has come)
                else {
                    uint64_t m = 0; for (int k = 0; k < 8; ++k) if (p.be >> (8 * h + uint32_t(k)) & 1) m |= 0xFFull << (8 * k);
                    g_want.Put(w << 3, p.d[h], m); g_when[w] = g_clock;
                }
            }
            (b.we ? b.out : b.want).push_back(p);
        }
        b.asking = true; ++b.asked;
        b.next = g_clock + uint64_t(b.every);
    }
    {
        Bella& b = g_bella;
        top->b_req = b.asking; top->b_we = b.asking ? b.we : Random(2);
        top->b_at = b.asking ? b.at : g_rng() & 0xFFFFFF; top->b_n = b.asking ? uint8_t(b.n) : uint8_t(Random(32));
        top->b_have = !b.out.empty() && (b.all || Random(8));       // (now and then the queue is slow to show it)
        for (int i = 0; i < 4; ++i) top->b_wdata[i] = b.out.empty() ? uint32_t(g_rng()) : uint32_t(b.out.front().d[i / 2] >> (32 * (i & 1)));
        top->b_wbe = b.out.empty() ? uint16_t(g_rng()) : b.out.front().be;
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

    if (top->b_valid) {
        if (g_bella.want.empty() || (g_bella.asking && !g_bella.we && g_bella.want.size() <= g_bella.n + 1)) Error("Bella gets an answer without a question");
        else {
            const Bella::Piece& p = g_bella.want.front();
            for (uint32_t h = 0; h < 2; ++h) if ((p.be >> (8 * h)) & 0xFF) {
                const uint64_t got = uint64_t(top->s_data[2 * h + 1]) << 32 | top->s_data[2 * h];
                if (got != p.d[h]) Error("Bella reads old data at " + std::to_string(p.at + 8 * h));
                Drop(g_hers, (p.at >> 3) + h);
            }
            g_bella.want.pop_front(); ++g_bella.pieces_r;
        }
    }
    if (top->b_valid && top->s_valid) Error("one answer for two");
    if (top->b_wtake) {
        if (!top->b_have) Error("a piece is taken that isn't there");
        else if (!top->m_en || !top->m_we) Error("a piece is taken, but not written");
    }

    // what happens at this edge
    if (answer) g_mem.q.pop_front();
    if (top->m_en) {
        if (!top->m_ready) Error("a command while the controller can't take one");
        const uint32_t a = uint32_t(top->m_addr) << 4;
        if (top->m_we) {
            uint64_t m[2] = {0, 0};
            for (int k = 0; k < 16; ++k) if (!(top->m_wmask >> k & 1)) m[k / 8] |= 0xFFull << (8 * (k & 7));
            g_ddr.Put(a, uint64_t(top->m_wdata[1]) << 32 | top->m_wdata[0], m[0]);
            g_ddr.Put(a + 8, uint64_t(top->m_wdata[3]) << 32 | top->m_wdata[2], m[1]);
            if (top->b_wtake && !g_bella.out.empty()) {
                const Bella::Piece& p = g_bella.out.front();
                if (p.at != a) Error("Bella's piece goes to the wrong place");
                for (uint32_t h = 0; h < 2; ++h) if ((p.be >> (8 * h)) & 0xFF) { Drop(g_hers, (p.at >> 3) + h); g_when[(p.at >> 3) + h] = g_clock; }
                g_bella.out.pop_front(); ++g_bella.pieces_w;
            }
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
            Drop(g_cpu, b.addr >> 3);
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
    if (top->b_take) {
        if (!g_bella.asking) Error("Bella's port takes what wasn't asked");
        g_bella.asking = false;
    }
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
    // (not what Bella's busy with: her turn first)
    auto hers = [&] { const uint32_t lo = (wrap ? a & ~(wrap - 1) : a) >> 3, hi = ((wrap ? a | (wrap - 1) : a + uint32_t(n) * step - 1)) >> 3;
                      for (uint32_t w = lo; w <= hi; ++w) if (g_hers.count(w)) return true; return false; };
    for (int i = 0; hers() && g_errors < 20; ++i) { if (i == 100000) Error("Bella never gets done"); Clock(); }
    for (int i = 0; i < n; ++i) {
        const uint32_t b = wrap ? (a & ~(wrap - 1)) | ((a + uint32_t(i) * step) & (wrap - 1)) : a + uint32_t(i) * step;
        ++g_cpu[b >> 3];
        g_todo.push_back({b, size, write, i ? 3 : 2, burst, R64(), i ? (busy && !Random(4) ? 1 + int(Random(3)) : 0) : idle});
    }
}
static bool g_tight = false;                                    // everybody in the same 1 KB for a while, then in the next
static uint32_t Address() {
    if (g_tight) return 0xA000000 + uint32_t(g_clock / 4096 % 512) * 1024 + Random(1024);
    switch (Random(4)) {
        case 0:  return (Random(12) << 16 | Random(4) << 6 | Random(64));                      // few sets, 12 lines each for 4 ways
        case 1:  return (Random(4096) << 16 | Random(3) << 6 | Random(64));                    // ... thousands of lines each
        case 2:  return Random(0x40000);                                                        // about as much as the cache holds
        default: return Random(0x10000000);                                                     // anywhere
    }
}
// Reads in order, from one to three places at once, now and then a write into (or just ahead of) what's
// being read: what the fetching ahead lives on
static void Streams(int idle_max) {
    const int streams = 1 + int(Random(3)), n = 3 + int(Random(14));
    uint32_t at[3]; for (auto& a : at) a = Address() & ~31u;
    for (int i = 0; i < n; ++i) for (int s = 0; s < streams; ++s) {
        const uint32_t a = (at[s] + uint32_t(i) * 32) & 0x0FFFFFFF;
        const int idle = idle_max ? int(Random(uint32_t(idle_max) + 1)) : 0;
        if (!Random(8)) { const int z = int(Random(4)); Burst((a + Random(128)) & 0x0FFFFFFF & ~((1u << z) - 1), z, 1, 0, true, idle, false); }
        if (!Random(12)) Burst((a + 32 * Random(6)) & 0x0FFFFFFF, 3, 4, 2, true, 0, false);
        Burst(a | (Random(3) ? 0 : 8 * Random(4)), 3, 4, 2, false, idle, false);
    }
}
static void Mix(int n, int kind, int idle_max) {
    for (int i = 0; i < n; ++i) {
        if (!Random(24)) Streams(Random(2) ? idle_max : 20);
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
    // L2_PART=1..4: a quarter of the work each (make test-l2 runs them side by side); without it, everything
    const int part = std::getenv("L2_PART") ? std::atoi(std::getenv("L2_PART")) : 0;
    g_rng.seed(256 + uint32_t(part));
    top = new Vl2cache;
    top->rst = 1; for (int i = 0; i < 10; ++i) Clock();
    top->rst = 0;
    // memory starts the same on both sides (Memory::Fresh)
    struct { const char* name; int ready, latency, jitter, kind, idle, n, scan, bella = 0; bool tight = false; } runs[] = {
        {"the L1 caches' lines, one after the other", 100, 25, 0, 0, 0, 60000, 0},
        {"... a slow, irregular DDR3",                 40, 20, 40, 0, 6, 40000, 0},
        {"everything AHB allows, a quick DDR3",       100, 8, 0, 1, 0, 60000, 0},
        {"everything AHB allows, a slow DDR3",         30, 15, 60, 1, 10, 60000, 0},
        {"the same with Iris reading a true-colour desktop", 100, 25, 0, 1, 4, 60000, 412},
        {"... and Iris asking all the time, a quick DDR3",    100, 8, 0, 1, 0, 40000, 1},
        {"... and a slow, irregular one",                      40, 20, 40, 1, 10, 40000, 1},
        {"Bella works beside the CPU",                        100, 25, 0, 1, 4, 60000, 0, 60},
        {"... without a pause, a quick DDR3",                 100, 8, 0, 1, 0, 60000, 0, 1},
        {"... with Iris, a slow, irregular DDR3",              40, 20, 40, 1, 10, 60000, 412, 1},
        {"... all three as much as they can",                 100, 25, 0, 0, 0, 60000, 1, 1},
        {"the CPU and Bella in the same few lines",           100, 8, 0, 1, 0, 60000, 0, 1, true},
        {"... with pauses, a slow DDR3",                       60, 25, 10, 1, 20, 40000, 0, 90, true},
    };
    for (auto& r : runs) {
        const int at = int(&r - runs);
        if (part && part != (at < 4 ? 1 : at < 7 ? 2 : at < 9 || at >= 11 ? 3 : 4)) continue;
        g_mem.ready = r.ready; g_mem.latency = r.latency; g_mem.jitter = r.jitter;
        g_scan.every = r.scan; g_bella.every = r.bella;
        const uint64_t br = g_bella.pieces_r, bw = g_bella.pieces_w;
        const uint64_t pc = g_scan.pieces, yg = g_scan.young;
        const uint64_t b = g_beats, rd = g_mem.reads, wr = g_mem.writes; const int e = g_errors;
        g_tight = r.tight;
        Mix(r.n, r.kind, r.idle);
        g_tight = false;
        Check(g_errors == e, std::string(r.name) + ": " + std::to_string(g_beats - b) + " transfers; the DDR3: " +
              std::to_string((g_mem.reads - rd) / 4) + " lines read, " + std::to_string((g_mem.writes - wr) / 4) + " written" +
              (r.scan ? "; Iris: " + std::to_string((g_scan.pieces - pc) / 32) + " x 512 bytes (" + std::to_string(g_scan.young - yg) + " words just being written)" : "") +
              (r.bella ? "; Bella: " + std::to_string((g_bella.pieces_r - br) / 64) + " KB read, " + std::to_string((g_bella.pieces_w - bw) / 64) + " KB written" : ""));
        if (g_errors >= 20) break;
    }
    g_bella.every = 0;
    for (int i = 0; i < 20000; ++i) Clock();
    // Aimed: a line has been fetched ahead; Bella writes one word of it while the CPU reads the word beside it,
    // at every moment around her write; then the CPU reads hers
    if (g_errors < 20) {
        const int e = g_errors;
        g_mem.ready = 100; g_mem.jitter = 0; g_mem.latency = 25; g_scan.every = 0;
        uint32_t a = 0xB000000;
        for (int round = 0; round < 6; ++round) for (int d = 0; d < 60; ++d, a += 1024) {
            const uint32_t line = a + 64 * 3, half = 32 * (round & 1), w = 8 * uint32_t(round / 2);
            for (uint32_t i = 0; i < 6; ++i) Burst(a + 32 * i, 3, 4, 2, false, 14, false);
            Run();
            for (int i = 0; i < (round < 3 ? 100 : 12); ++i) Clock();                       // (it's there; or still coming)
            g_bella.word = line + half + w; g_bella.every = 1; g_bella.next = g_clock; Clock(); g_bella.every = 0;
            for (int i = 0; i < d; ++i) Clock();
            Burst(line + half + (w ^ 24), 3, 1, 0, false, 0, false);
            Run();
            Burst(line + half + w, 3, 1, 0, false, 0, false);                               // (waits until she's done)
            Run();
        }
        g_bella.word = 0;
        Check(g_errors == e, "Bella writes into a line fetched ahead, the CPU reads beside it, at every moment");
    }
    Check(!g_bella.asking && g_bella.out.empty() && g_bella.want.empty() && g_hers.empty(), "Bella got everything she asked for");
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
    }
    if (g_errors < 20 && (part == 0 || part == 1)) {
        const int e = g_errors;
        // how quick it is
        for (int k = 0; k < 4; ++k) {                               // Bella alone; then with the CPU's changed lines in her way
            if (k & 2) { for (uint32_t a = 0x7000000; a < 0x7020000; a += 32) { Burst(a, 3, 4, 2, true, 0, false); if (g_todo.size() > 300) Run(); } Run(); }
            const uint64_t t = g_clock, p = g_bella.pieces_r + g_bella.pieces_w;
            g_bella.all = true; g_bella.we = k & 1; g_bella.from = 0x7000000; g_bella.every = 1;
            while (g_bella.pieces_r + g_bella.pieces_w < p + 0x20000 / 16 - 64 && g_errors < 20) Clock();
            g_bella.every = 0; g_bella.from = 0;
            std::printf("        Bella %s 128 KB%s: %.0f clocks for 512 bytes\n", k & 1 ? "writes" : "reads", k & 2 ? " the CPU just wrote" : "", double(g_clock - t) / (0x20000 / 512 - 2));
            for (int i = 0; i < 5000; ++i) Clock();
        }
        Check(g_errors == e, "and nothing went wrong meanwhile");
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
        // As the board's CPU does it: 14 clocks between two requests, the DDR3 answers after ~35. Its own cache
        // reads a line before writing it, and gives the changed one back 32 KB later.
        g_mem.latency = 35;
        auto board = [&](const char* name, uint32_t bytes, int src, int dst, int passes, uint32_t scatter = 0) {
            uint64_t t = 0, rd = 0, wr = 0;
            for (int p = 0; p < passes; ++p) {
                t = g_clock; rd = g_mem.reads; wr = g_mem.writes;
                for (uint32_t i = 0; i < bytes; i += 32) {
                    const uint32_t o = scatter ? (i / 32 * 0x9E3779B1u) % scatter & ~31u : i;
                    if (src) Burst(0x8000000 + o, 3, 4, 2, false, 14, false);
                    if (dst) { Burst(0x9000000 + o, 3, 4, 2, false, 14, false); if (i >= 32768) Burst(0x9000000 + i - 32768, 3, 4, 2, true, 2, false); }
                    if (g_todo.size() > 60) Run();
                }
                Run();
            }
            const double c = double(g_clock - t) / (bytes / 32);
            std::printf("        %-34s %5.1f clocks for 32 bytes = %3.0f MB/s (the DDR3: %.2f reads, %.2f writes of 64 bytes for each 64)\n", name, c, 3200 / c,
                        double(g_mem.reads - rd) * 16 / bytes, double(g_mem.writes - wr) * 16 / bytes);
        };
        std::printf("      as on the board:\n");
        board("reading 1 MB", 0x100000, 1, 0, 2);
        board("filling 1 MB", 0x100000, 0, 1, 2);
        board("copying 1 MB", 0x100000, 1, 1, 2);
        board("reading 64 KB (hits)", 0x10000, 1, 0, 2);
        board("filling 64 KB (hits)", 0x10000, 0, 1, 2);
        board("copying 64 KB (hits)", 0x10000, 1, 1, 2);
        board("32 bytes here and there in 8 MB", 0x40000, 1, 0, 1, 0x800000);
    }
    std::printf(g_errors ? "\nl2cache test: FAIL\n" : "\nl2cache test: PASS\n");
    return g_errors ? 1 : 0;
}
