// ============================================================================
// Mirage 2000 — make test-sdram32 (sim/test/sdram32_test.cpp)
// ============================================================================
// The board's SDRAM controller (boards/tang_console/sdram32.v: Mira's chip RAM
// plug to Sipeed's SDRAM module), tested before the board arrives: the
// controller simulated, the chip a model at its pins (the Winbond W9825G6KH's
// datasheet, as the commands and their timings go), the plug driven as Mira
// would drive it.
//
//   - two clocks, as on the board: ours (148.5 MHz) and the controller's (100)
//   - the chip checks every rule it is given: a command to a closed bank, a row
//     opened too soon after closing (tRP) or after the last open (tRC), a READ or
//     WRITE too soon after opening (tRCD), a row closed too soon (tRAS, or after
//     a write: tWR), a REFRESH with a row open or too soon (tRFC), refreshes too
//     far apart (8,192 rows in 64 ms), the data lines driven by both sides
//   - the plug: random reads and writes (random byte masks), scattered and in
//     runs the way Iris fetches a line, every answer checked in order against a
//     shadow copy of the memory
//
// What this can't check: the analog timing at the pins (setup and hold, the
// clock's phase): the model hands the controller its data exactly CAS latency
// + 1 clocks after the READ, the ideal for the inverted clock. Board day.
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "Vsdram32.h"
#include "verilated.h"

static int g_errors = 0;
static void Error(uint64_t n, const std::string& what) {
    if (g_errors < 20) std::printf("  FAIL  (SDRAM clock %llu) %s\n", (unsigned long long)n, what.c_str());
    ++g_errors;
}

// ---- The chip ---------------------------------------------------------------------
constexpr double kTck = 10.0;                        // ns (100 MHz: the controller's clock on the board)
constexpr int Clocks(double ns) { return int(ns / kTck + 0.999); }   // a minimum (ns) in clocks, rounded up
struct Chip {
    // The datasheet's minimums
    static constexpr int tRCD = Clocks(15), tRP = Clocks(15), tRAS = Clocks(42), tRC = Clocks(60), tWR = 2,
                         tRFC = Clocks(60);
    std::vector<uint16_t> mem = std::vector<uint16_t>(16u << 20, 0);   // 16 M words: 32 MB
    int cl = 0, bl = 0;
    bool moded = false;
    struct Bank { bool open = false; int row = 0; int64_t act = -100, pre = -100, wr = -100; } bank[4];
    int64_t last_refresh = -1, refreshes = 0, first_refresh = -1;
    int64_t max_refresh_gap = 0;
    // read data on its way: (the controller clock it's taken at, the word)
    std::deque<std::pair<int64_t, uint16_t>> out;
    // a write's later words: (clock, address, mask expected)
    std::deque<std::pair<int64_t, uint32_t>> wnext;
    uint64_t reads = 0, writes = 0, activates = 0;

    static uint32_t Addr(int row, int b, int col) { return uint32_t(row) << 11 | uint32_t(b) << 9 | uint32_t(col); }

    // The data lines as the controller sees them at the edge of clock n.
    uint16_t DataAt(int64_t n, bool& driven) {
        while (!out.empty() && out.front().first < n) out.pop_front();
        driven = !out.empty() && out.front().first == n;
        return driven ? out.front().second : 0xDEAD;
    }

    // The pins at clock n (the controller's outputs after its edge n: the chip takes
    // them half a clock later, on its own inverted clock).
    void Command(int64_t n, bool cs_n, bool ras_n, bool cas_n, bool we_n, int ba, int a, int dqm, bool oe,
                 uint16_t dq) {
        // a write burst's later words
        if (!wnext.empty() && wnext.front().first == n) {
            const uint32_t addr = wnext.front().second;
            wnext.pop_front();
            if (!oe) Error(n, "a WRITE burst's second word: the data lines aren't driven");
            uint16_t& m = mem[addr];
            if (!(dqm & 1)) m = uint16_t((m & 0xFF00) | (dq & 0x00FF));
            if (!(dqm & 2)) m = uint16_t((m & 0x00FF) | (dq & 0xFF00));
        }
        bool chip_drives;
        DataAt(n + 1, chip_drives);
        if (oe && chip_drives) Error(n, "both drive the data lines (a write over a read's data)");
        if (cs_n) return;
        const int cmd = (ras_n ? 4 : 0) | (cas_n ? 2 : 0) | (we_n ? 1 : 0);
        Bank& bk = bank[ba & 3];
        switch (cmd) {
            case 7: break;                                       // NOP
            case 3: {                                            // ACTIVE
                if (bk.open) Error(n, "ACTIVE on a bank with a row open");
                if (n - bk.pre < tRP) Error(n, "ACTIVE too soon after PRECHARGE (tRP)");
                if (n - bk.act < tRC) Error(n, "ACTIVE too soon after the bank's last ACTIVE (tRC)");
                if (!moded) Error(n, "ACTIVE before the mode register was set");
                bk.open = true; bk.row = a & 0x1FFF; bk.act = n;
                ++activates;
                break;
            }
            case 5: case 4: {                                    // READ, WRITE
                const bool write = cmd == 4;
                if (!bk.open) { Error(n, write ? "WRITE to a closed bank" : "READ from a closed bank"); break; }
                if (n - bk.act < tRCD) Error(n, "READ/WRITE too soon after ACTIVE (tRCD)");
                if (a & (1 << 10)) Error(n, "auto-precharge isn't expected (A10 set)");
                const int col = a & 0x1FF;
                if (col & 1) Error(n, "a burst of 2 starting at an odd column");
                const uint32_t base = Addr(bk.row, ba & 3, col);
                if (write) {
                    if (!oe) Error(n, "a WRITE without its data on the lines");
                    uint16_t& m = mem[base];
                    if (!(dqm & 1)) m = uint16_t((m & 0xFF00) | (dq & 0x00FF));
                    if (!(dqm & 2)) m = uint16_t((m & 0x00FF) | (dq & 0xFF00));
                    for (int k = 1; k < bl; ++k) wnext.push_back({n + k, base + uint32_t(k)});
                    bk.wr = n + bl - 1;
                    ++writes;
                } else {
                    for (int k = 0; k < bl; ++k) out.push_back({n + cl + 1 + k, mem[base + uint32_t(k)]});
                    ++reads;
                }
                break;
            }
            case 2: {                                            // PRECHARGE
                for (int b = 0; b < 4; ++b) {
                    if (!(a & (1 << 10)) && b != (ba & 3)) continue;
                    Bank& p = bank[b];
                    if (p.open) {
                        if (n - p.act < tRAS) Error(n, "PRECHARGE too soon after ACTIVE (tRAS)");
                        if (n - p.wr <= tWR) Error(n, "PRECHARGE too soon after a write's last data (tWR)");
                        p.pre = n;
                    }
                    p.open = false;
                }
                break;
            }
            case 1: {                                            // REFRESH
                for (auto& p : bank) {
                    if (p.open) Error(n, "REFRESH with a row open");
                    if (n - p.pre < tRP) Error(n, "REFRESH too soon after PRECHARGE (tRP)");
                }
                if (last_refresh >= 0) {
                    if (n - last_refresh < tRFC) Error(n, "REFRESH too soon after the last one (tRFC)");
                    if (moded) max_refresh_gap = std::max(max_refresh_gap, n - last_refresh);
                }
                if (moded && first_refresh < 0) first_refresh = n;
                last_refresh = n;
                ++refreshes;
                break;
            }
            case 0: {                                            // LOAD MODE
                for (auto& p : bank) if (p.open) Error(n, "LOAD MODE with a row open");
                cl = (a >> 4) & 7;
                bl = 1 << (a & 7);
                moded = true;
                if (cl != 2 && cl != 3) Error(n, "CAS latency " + std::to_string(cl));
                if (bl != 2) Error(n, "burst length " + std::to_string(bl) + " (2 expected)");
                break;
            }
            default: Error(n, "an unknown command " + std::to_string(cmd));
        }
    }
};

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    Vsdram32 top;
    Chip chip;
    std::mt19937 rng(2026);

    // Two clocks: ours (148.5 MHz) and the controller's (100 MHz), in picoseconds.
    const int64_t P1 = 6734, P2 = 10000;
    int64_t t1 = 0, t2 = 0, n2 = 0, n1 = 0;
    std::vector<uint32_t> shadow(8u << 20, 0);         // the 32-bit words, as Mira sees them
    std::deque<uint32_t> expect;                       // reads' answers, in order
    uint64_t checked = 0, wrong = 0, issued_r = 0, issued_w = 0;

    // The plug's traffic: a request is presented until it's taken.
    bool have = false;
    bool r_we = false;
    uint32_t r_addr = 0, r_wdata = 0;
    uint8_t r_strb = 0;
    int run_left = 0;
    uint32_t run_addr = 0;
    auto next_request = [&]() {
        if (run_left == 0 && (rng() % 400) == 0) {      // an Iris-like run: a line, word after word
            run_left = 64 + int(rng() % 900);
            run_addr = rng() & ((8u << 20) - 1);
        }
        if (run_left > 0) {
            --run_left;
            r_we = false;
            r_addr = run_addr++ & ((8u << 20) - 1);
        } else {
            r_we = (rng() % 2) == 0;
            // scattered, but within a few rows most of the time (the CPU drawing)
            r_addr = (rng() % 8) ? (0x123400u + (rng() % 4096)) : (rng() & ((8u << 20) - 1));
            r_wdata = rng();
            r_strb = uint8_t(1 + rng() % 15);
        }
        have = true;
    };

    const uint64_t kRequests = 400000;
    top.reset = 1;
    top.clk = 0;
    top.clk2 = 0;
    top.eval();
    const int64_t kEnd = 40'000'000'000LL;             // 40 ms of board time at most
    bool done = false;
    while (!done && std::min(t1, t2) < kEnd) {
        if (t1 <= t2) {
            // ---- our clock's edge ----
            if (n1 == 20) top.reset = 0;
            top.cr_req = have;
            top.cr_we = r_we;
            top.cr_addr = r_addr;
            top.cr_wdata = r_wdata;
            top.cr_wstrb = r_strb;
            const bool taken = have && top.cr_ready && !top.reset;
            const bool rvalid = top.cr_rvalid;
            const uint32_t rdata = top.cr_rdata;
            top.clk = 1;
            top.eval();
            if (rvalid) {
                if (expect.empty()) {
                    Error(n2, "an answer nobody asked for");
                } else {
                    if (rdata != expect.front()) {
                        if (wrong < 5)
                            std::printf("  FAIL  read %llu: 0x%08x, expected 0x%08x\n", (unsigned long long)checked,
                                        rdata, expect.front());
                        ++wrong;
                    }
                    expect.pop_front();
                    ++checked;
                }
            }
            if (taken) {
                if (r_we) {
                    uint32_t& s = shadow[r_addr];
                    for (int i = 0; i < 4; ++i)
                        if (r_strb >> i & 1) s = (s & ~(0xFFu << (8 * i))) | (r_wdata & (0xFFu << (8 * i)));
                    ++issued_w;
                } else {
                    expect.push_back(shadow[r_addr]);
                    ++issued_r;
                }
                have = false;
            }
            // now and then a pause (so the refreshes meet an idle controller too)
            if (!have && !top.reset && issued_r + issued_w < kRequests && (rng() % 64) != 0) next_request();
            if (issued_r + issued_w >= kRequests && expect.empty()) done = true;
            top.clk = 0;
            top.eval();
            t1 += P1;
            ++n1;
        } else {
            // ---- the controller's clock's edge ----
            bool driven;
            top.sdram_dq_in = chip.DataAt(n2, driven);
            top.clk2 = 1;
            top.eval();
            chip.Command(n2, top.sdram_cs_n, top.sdram_ras_n, top.sdram_cas_n, top.sdram_we_n, top.sdram_ba,
                         top.sdram_a, top.sdram_dqm, top.sdram_dq_oen == 0, top.sdram_dq_out);
            top.clk2 = 0;
            top.eval();
            t2 += P2;
            ++n2;
        }
    }
    top.final();

    // Refresh: the chip needs 8,192 rows refreshed every 64 ms: one REFRESH every 7.8 us on average.
    const double ms = double(t2) / 1e9;
    const double gap_us = double(chip.max_refresh_gap) * kTck / 1000.0;
    std::printf("SDRAM controller (boards/tang_console/sdram32.v), %.1f ms of board time:\n", ms);
    std::printf("  %llu reads and %llu writes through the plug; %llu answers checked\n", (unsigned long long)issued_r,
                (unsigned long long)issued_w, (unsigned long long)checked);
    std::printf("  the chip saw %llu READs, %llu WRITEs, %llu row opens, %lld refreshes (the longest gap %.2f us)\n",
                (unsigned long long)chip.reads, (unsigned long long)chip.writes, (unsigned long long)chip.activates,
                (long long)chip.refreshes, gap_us);
    auto check = [](bool ok, const std::string& what) {
        std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
        if (!ok) ++g_errors;
    };
    check(done, "every request answered (" + std::to_string(issued_r + issued_w) + " of " + std::to_string(kRequests) + ")");
    check(wrong == 0 && checked == issued_r, "every read gives what was written, in order (" + std::to_string(wrong) + " wrong)");
    check(chip.moded && chip.cl == 2 && chip.bl == 2, "the chip's mode: CAS latency 2, bursts of 2");
    check(gap_us <= 15.6, "refreshes never more than two intervals apart (7.8 us each)");
    check(chip.refreshes >= int64_t(ms * 1000.0 / 7.8) - 2, "enough refreshes for the time run (8,192 rows in 64 ms)");
    std::printf(g_errors ? "\nsdram32 test: FAIL (%d)\n" : "\nsdram32 test: PASS\n", g_errors);
    return g_errors ? 1 : 0;
}
