// ============================================================================
// Mirage 2000 — the A25 stand-in (sim/common/a25.cpp)
// See a25.h.
// ============================================================================
#include "a25.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

// 800 MHz / 74.25 MHz = 10.7744 CPU cycles per clock of ours, in 16.16 fixed point.
static constexpr uint32_t kCyclesPerClock = uint32_t(800.0 / 74.25 * 65536.0 + 0.5);

A25::A25() : cpu(*this) {
    // 512 MB: calloc asks the system for zeroed pages, which it hands out only as
    // they're first touched, so an unused DDR3 costs (almost) nothing.
    ddr_ = static_cast<uint8_t*>(std::calloc(kDdrSize, 1));
    Reset();
}

A25::~A25() { std::free(ddr_); }

void A25::Reset() {
    cpu.Reset(kResetPc);
    done_.clear();
    next_ = 0;
    phase_ = Phase::Idle;
    std::fill(std::begin(ic_tag_), std::end(ic_tag_), 0u);
    credit_ = 0;
    at_breakpoint = false;
    skip_breakpoint_once_ = false;
}

bool A25::PeekDdr(uint32_t addr, uint8_t& v) const {
    if (addr >= kDdrSize) return false;
    v = ddr_[addr];
    return true;
}

void A25::LoadDdr(uint32_t addr, const uint8_t* bytes, size_t n) {
    if (addr < kDdrSize) std::memcpy(ddr_ + addr, bytes, std::min<size_t>(n, kDdrSize - addr));
}

// ============================================================================
// The CPU's memory accesses
// ============================================================================
MemResult A25::Read(uint32_t addr, int size, uint32_t& v, bool fetch) {
    if (addr < kDdrSize && addr + uint32_t(size) <= kDdrSize) {           // the DDR3: at once
        v = 0;
        std::memcpy(&v, ddr_ + addr, size_t(size));
        return MemResult::Ok;
    }
    if (addr >= kAhbBase && addr < kAhbEnd) {                             // our chips: over AHB
        if (fetch) {
            // Code comes in whole words through the instruction cache.
            const uint32_t word = addr & ~3u;
            const int line = int((word >> 2) % kIcacheLines);
            if (ic_tag_[line] != word + 1) {
                uint32_t data;
                const MemResult r = DoTransfer(false, word, 4, 0, data);
                if (r != MemResult::Ok) return r;
                ic_tag_[line] = word + 1;
                ic_data_[line] = data;
                // The cache holds it now: a re-run of this instruction finds it there,
                // so the answer leaves the list.
                done_.erase(done_.begin() + long(next_ - 1));
                --next_;
            }
            v = (ic_data_[line] >> (8 * (addr & 3))) & (size == 4 ? ~0u : (1u << (8 * size)) - 1);
            return MemResult::Ok;
        }
        return DoTransfer(false, addr, size, 0, v);
    }
    return MemResult::Fault;                                              // nothing there
}

MemResult A25::Write(uint32_t addr, int size, uint32_t v) {
    if (addr < kDdrSize && addr + uint32_t(size) <= kDdrSize) {
        std::memcpy(ddr_ + addr, &v, size_t(size));
        return MemResult::Ok;
    }
    if (addr >= kAhbBase && addr < kAhbEnd) {
        uint32_t unused;
        const MemResult r = DoTransfer(true, addr, size, v, unused);
        if (r == MemResult::Ok) {
            const uint32_t word = addr & ~3u;                             // code there is stale now
            const int line = int((word >> 2) % kIcacheLines);
            if (ic_tag_[line] == word + 1) ic_tag_[line] = 0;
        }
        return r;
    }
    return MemResult::Fault;
}

// An AHB transfer: answered from this instruction's earlier tries, or started now
// ("not yet": the instruction will run again when it's done).
MemResult A25::DoTransfer(bool write, uint32_t addr, int size, uint32_t wdata, uint32_t& rdata) {
    if (next_ < done_.size()) {
        const Transfer& t = done_[next_++];
        rdata = (t.rdata >> (8 * (addr & 3))) & (size == 4 ? ~0u : (1u << (8 * size)) - 1);
        return MemResult::Ok;
    }
    if (phase_ == Phase::Idle) {
        cur_ = Transfer{addr, size, write, wdata, 0};
        phase_ = Phase::Pending;
    }
    return MemResult::Stall;
}

void A25::InstructionDone() {
    done_.clear();
    next_ = 0;
}

void A25::FenceI() { std::fill(std::begin(ic_tag_), std::end(ic_tag_), 0u); }

// ============================================================================
// The AHB pins, one edge at a time
// ============================================================================
//   Pending  -> drive the address phase (it's taken at this edge)
//   Address  -> the data phase begins: drive HWDATA (a write's data)
//   Data     -> wait for HREADYOUT: the transfer ends at the first edge where it's 1
void A25::AhbEdge(const AhbIn& in, AhbOut& out) {
    out.hready = in.hreadyout;
    out.hsel = false;
    out.htrans = 0;
    switch (phase_) {
        case Phase::Idle: break;
        case Phase::Pending:
            if (!in.hreadyout) break;                    // (the slave isn't ready for a new address)
            out.hsel = true;
            out.htrans = 2;                              // NONSEQ
            out.haddr = cur_.addr;
            out.hwrite = cur_.write;
            out.hsize = uint8_t(cur_.size == 1 ? 0 : cur_.size == 2 ? 1 : 2);
            phase_ = Phase::Address;
            break;
        case Phase::Address:
            out.hwdata = cur_.wdata << (8 * (cur_.addr & 3));   // the bytes in their lanes
            phase_ = Phase::Data;
            break;
        case Phase::Data:
            if (in.hreadyout) {                          // this edge ends the transfer
                cur_.rdata = in.hrdata;
                done_.push_back(cur_);
                phase_ = Phase::Idle;
                ++ahb_transfers;
            } else {
                ++ahb_wait_clocks;
            }
            break;
    }
}

void A25::Run() {
    credit_ += kCyclesPerClock;
    while (credit_ >= 65536) {
        if (phase_ != Phase::Idle) {                     // waiting for our chips
            credit_ = 0;
            return;
        }
        if (at_breakpoint) {
            credit_ = 0;
            return;
        }
        // A breakpoint here? (Checked before the instruction's first try only.)
        if (done_.empty() && !breakpoints.empty() &&
            std::find(breakpoints.begin(), breakpoints.end(), cpu.pc) != breakpoints.end()) {
            if (!skip_breakpoint_once_) {
                at_breakpoint = true;
                credit_ = 0;
                return;
            }
        }
        next_ = 0;                                       // (each try asks for the answers from the start)
        const Rv32::StepResult r = cpu.Step();
        if (r == Rv32::StepResult::Stalled) continue;    // a transfer is starting: the loop stops above
        skip_breakpoint_once_ = false;
        if (r == Rv32::StepResult::Sleeping) {
            ++sleep_clocks;
            credit_ = 0;
            return;
        }
        credit_ -= 65536;                                // one cycle an instruction
    }
}
