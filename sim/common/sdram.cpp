// ============================================================================
// Mirage 2000 — the chip RAM on the lab bench (sim/common/sdram.cpp). See sdram.h.
// ============================================================================
#include "sdram.h"

#include <algorithm>
#include <cstdlib>

Sdram::Sdram(double master_hz) : mem_(kWords, 0u), ns_per_cycle_(1e9 / master_hz) {
    double mhz = 133.0;
    if (const char* e = std::getenv("M2K_SDRAM_MHZ")) mhz = std::max(10.0, std::atof(e));
    tck_ = 1000.0 / mhz;
}

void Sdram::Edge(uint64_t cycle, bool req, bool we, uint32_t addr, uint32_t wdata, uint8_t wstrb,
                 bool& ready, bool& rvalid, uint32_t& rdata) {
    const double now = double(cycle) * ns_per_cycle_;
    // This edge's answer (one at most), and whether a request can be taken.
    rvalid = false;
    if (!answers_.empty() && answers_.front().at <= now) {
        rvalid = true;
        rdata = answers_.front().data;
        answers_.pop_front();
    }
    ready = Ready();
    if (req && ready) queue_.push_back({we, addr & (kWords - 1), wdata, wstrb});
    Advance(now);
}

// The SDRAM's command bus: one request after another, as soon as it's free.
void Sdram::Advance(double now) {
    // Refreshes that came due while nothing was asked happened then, unseen (rows closed).
    if (now - next_refresh_ > trefi_ && busy_until_ <= now) {
        const double n = double(int64_t((now - next_refresh_) / trefi_));
        next_refresh_ += n * trefi_;
        refreshes += uint64_t(n);
        std::fill(std::begin(open_row_), std::end(open_row_), -1);
    }
    while (!queue_.empty() && busy_until_ <= now) {
        if (now >= next_refresh_) {                  // all rows close; a refresh
            busy_until_ = std::max(busy_until_, now) + trp_ + trfc_;
            std::fill(std::begin(open_row_), std::end(open_row_), -1);
            next_refresh_ += trefi_;
            ++refreshes;
            continue;
        }
        const Request r = queue_.front();
        queue_.pop_front();
        // The 32-bit word as two 16-bit words: {row 13, bank 2, column 9}.
        const uint32_t w16 = r.addr * 2;
        const int bank = int((w16 >> 9) & 3), row = int(w16 >> 11);
        double t = std::max(busy_until_, now);
        if (open_row_[bank] != row) {
            t += (open_row_[bank] >= 0 ? trp_ : 0.0) + trcd_;
            open_row_[bank] = row;
            ++row_misses;
        }
        uint32_t& m = mem_[r.addr];
        if (r.we) {
            for (int i = 0; i < 4; ++i)
                if (r.wstrb >> i & 1) m = (m & ~(0xFFu << (8 * i))) | (r.wdata & (0xFFu << (8 * i)));
            ++writes;
        } else {
            answers_.push_back({t + (kCasLatency + 2 + kOverheadClocks) * tck_, m});
            ++reads;
        }
        busy_until_ = t + 2 * tck_;                  // two 16-bit transfers
    }
}
