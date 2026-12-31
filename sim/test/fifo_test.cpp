// ============================================================================
// Mirage 2000 — make test-fifo (sim/test/fifo_test.cpp)
// ============================================================================
// The block RAM queue between two clocks (boards/tang_console/async_ram_fifo.v): numbers go in on
// one clock and must come out on the other, each once, in order, whatever the two clocks' speeds;
// `wcount` never says less than there is, and a queue that's fed keeps up a beat a clock.
// (What a simulation can't show: a flip-flop caught in mid-change. The Gray codes are for that.)
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <random>

#include "Vasync_ram_fifo.h"
#include "verilated.h"

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    std::mt19937 rng(128);
    int errors = 0;
    struct { const char* name; int wt, rt, wp, rp; } runs[] = {         // half periods; % of clocks in use
        {"the board's clocks, 148.75 and 100 MHz, as much as goes", 336, 500, 100, 100},
        {"... now and then on both sides", 336, 500, 40, 50},
        {"a slow reader", 336, 500, 100, 20}, {"a slow writer", 500, 336, 30, 100},
        {"the same speed", 400, 401, 100, 100},
    };
    for (auto& r : runs) {
        auto* t = new Vasync_ram_fifo;
        uint64_t in = 0, out = 0, busy = 0, now = 0, wn = 0, rn = uint64_t(rng() % 300);
        int e = 0;
        auto word = [](uint64_t n, int i) { return uint32_t((n + 1) * 0x9E3779B97F4A7C15ull >> (7 * i)); };
        t->wrst = t->rrst = 1;
        while (now < 400'000'000 && e < 10) {
            const bool w = wn <= rn;
            now = w ? wn : rn;
            if (now > 20000) t->wrst = t->rrst = 0;
            if (w) {
                wn += uint64_t(r.wt);
                if (!t->wclk) {                                         // a rising edge: decide just before it
                    if (!t->wrst && t->wcount > 128) { ++e; std::printf("  FAIL  wcount %d\n", t->wcount); }
                    t->wr = !t->wrst && t->wcount < 112 && int(rng() % 100) < r.wp;
                    for (int i = 0; i < 5; ++i) t->wdata[i] = t->wr ? word(in, i) : rng();
                    t->wdata[4] &= 0xFFFF;
                    if (t->wr) ++in;
                    if (in - out > 128) { ++e; std::printf("  FAIL  more than 128 inside\n"); }
                }
                t->eval(); t->wclk = !t->wclk; t->eval();
            } else {
                rn += uint64_t(r.rt);
                if (!t->rclk) {
                    t->rd = int(rng() % 100) < r.rp; t->eval();
                    if (t->rd && !t->empty && !t->rrst) {
                        bool ok = out < in;
                        for (int i = 0; i < 5; ++i) ok = ok && t->rdata[i] == (i == 4 ? word(out, i) & 0xFFFF : word(out, i));
                        if (!ok) { ++e; std::printf("  FAIL  entry %llu\n", (unsigned long long)out); }
                        ++out;
                    }
                    ++busy;
                }
                t->eval(); t->rclk = !t->rclk; t->eval();
            }
        }
        const double rate = double(out) / double(busy);
        if (r.wp == 100 && r.rp == 100 && rate < 0.75) { ++e; std::printf("  FAIL  slow\n"); }
        std::printf("  %s  %s: %llu entries, %.2f a clock\n", e ? "FAIL" : "ok  ", r.name, (unsigned long long)out, rate);
        errors += e;
        delete t;
    }
    std::printf(errors ? "\nfifo test: FAIL\n" : "\nfifo test: PASS\n");
    return errors ? 1 : 0;
}
