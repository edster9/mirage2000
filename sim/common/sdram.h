// ============================================================================
// Mirage 2000 — the chip RAM on the lab bench: a model of the SDRAM module
// (sim/common/sdram.h)
// ============================================================================
// Mira's chip RAM plug (system_top's cr_* pins) ends the computer. On the board
// an SDRAM controller in the board's wrapper answers it, driving Sipeed's Tang
// SDRAM module (Winbond W9825G6KH: 16 data bits, 4 banks of 8,192 rows of 512
// words). On the lab bench, this class answers it, with that memory's TIMING,
// so the chips meet the same waits they will meet on the board:
//
//   - a 32-bit word is two 16-bit transfers: 2 of the SDRAM's clocks
//   - a read's answer comes CAS latency (2) + 2 clocks after its command, plus
//     the controller's own clocks (crossing between its clock and ours, both
//     ways: kOverheadClocks)
//   - a word in another row of its bank: close the open row (tRP) and open the
//     new one (tRCD) first; rows stay open after an access ("open rows")
//   - every 7.8 us all rows close for a REFRESH (tRP + tRFC)
//   - requests wait in a queue of 4 (cr_ready = room in it); answers come in order
//
// The SDRAM's clock: 133 MHz (Sipeed's figure for this module on the Tang
// Console's carrier); M2K_SDRAM_MHZ=n tries another (the board decides on board
// day). The contents are 32 MB of words (the chip's other 32 MB: not used).
// ============================================================================
#pragma once

#include <cstdint>
#include <deque>
#include <vector>

class Sdram {
public:
    static constexpr uint32_t kWords = 8u << 20;     // 32 MB of 32-bit words
    explicit Sdram(double master_hz);

    // One edge of the master clock. In: the plug's request as Mira presents it.
    // Out (for this edge): cr_ready, and an answer if one is due.
    void Edge(uint64_t cycle, bool req, bool we, uint32_t addr, uint32_t wdata, uint8_t wstrb,
              bool& ready, bool& rvalid, uint32_t& rdata);
    bool Ready() const { return queue_.size() < kQueue; }

    // The lab bench's own access (panels, tests): no timing.
    uint32_t Peek(uint32_t word) const { return mem_[word & (kWords - 1)]; }
    void Poke(uint32_t word, uint32_t v) { mem_[word & (kWords - 1)] = v; }

    // Statistics
    uint64_t reads = 0, writes = 0, row_misses = 0, refreshes = 0;
    double MHz() const { return 1000.0 / tck_; }

private:
    struct Request { bool we; uint32_t addr, wdata; uint8_t wstrb; };
    struct Answer { double at; uint32_t data; };
    static constexpr size_t kQueue = 4;
    static constexpr int kCasLatency = 2;
    static constexpr int kOverheadClocks = 4;        // the controller's clock crossings, there and back
    void Advance(double now);

    std::vector<uint32_t> mem_;
    std::deque<Request> queue_;
    std::deque<Answer> answers_;
    double ns_per_cycle_;                            // our master clock
    double tck_, trcd_ = 15.0, trp_ = 15.0, trfc_ = 60.0, trefi_ = 7800.0;
    double busy_until_ = 0, next_refresh_ = 7800.0;
    int open_row_[4] = {-1, -1, -1, -1};
};
