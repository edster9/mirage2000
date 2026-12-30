// ============================================================================
// Mirage 2000 — the A25 stand-in (sim/common/a25.cpp)
// See a25.h.
// ============================================================================
#include "a25.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// 800 MHz / 148.5 MHz = 5.3872 CPU cycles per clock of ours, in 16.16 fixed point.
static constexpr uint32_t kCyclesPerClock = uint32_t(800.0 / 148.5 * 65536.0 + 0.5);
// mtime ticks per clock of ours (one, on this CPU), in 32.32 fixed point.
static constexpr uint64_t kMtimePerClock = uint64_t(A25::kMtimeHz / 148.5e6 * 4294967296.0 + 0.5);

A25::A25() : cpu(*this) {
    if (const char* t = std::getenv("M2K_TRACE_WRITES"))
        if (std::sscanf(t, "%x-%x", &trace_lo, &trace_hi) != 2) trace_lo = 1, trace_hi = 0;
    // 512 MB: calloc asks the system for zeroed pages, which it hands out only as
    // they're first touched, so an unused DDR3 costs (almost) nothing.
    ddr_ = static_cast<uint8_t*>(std::calloc(kDdrSize, 1));
    // The machine's own 128 MB start full of noise, as real DRAM does (board day 2: software that
    // forgets to set its memory works on zeroes and fails on the board). The same noise each time.
    if (!std::getenv("M2K_ZERO_RAM")) {
        uint64_t r = 0x9E3779B97F4A7C15ull;
        for (size_t i = 0; i < (128u << 20); i += 8) {
            r ^= r << 13; r ^= r >> 7; r ^= r << 17;
            std::memcpy(ddr_ + i, &r, 8);
        }
    }
    Reset();
}

A25::~A25() { std::free(ddr_); }

void A25::Atomic(uint32_t pc, uint32_t addr) {
    if (addr < kDdrSize && atomics++ < 5)
        std::fprintf(stderr, "a25: atomic instruction at %08X on %08X: on the board it can stop the CPU\n", pc, addr);
}

void A25::Reset() {
    cpu.Reset(kResetPc);
    done_.clear();
    next_ = 0;
    phase_ = Phase::Idle;
    std::fill(std::begin(ic_tag_), std::end(ic_tag_), 0u);
    credit_ = 0;
    at_breakpoint = false;
    skip_breakpoint_once_ = false;
    mtime_ = 0;
    mtimecmp_ = ~0ull;
    mtime_frac_ = 0;
    plic_pending_ = plic_inservice_ = plic_feature_ = 0;
    std::fill(std::begin(plic_priority_), std::end(plic_priority_), 0u);
    plic_enable_[0] = plic_enable_[1] = plic_threshold_[0] = plic_threshold_[1] = 0;
    cpu.irq_lines = 0;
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
    if (!fetch && size == 4 && addr >= kPlicBase && addr < kPlmtEnd)      // the AE350's own: at once
        return addr < kPlmtBase ? PlicAccess(false, addr - kPlicBase, v) : PlmtAccess(false, addr - kPlmtBase, v);
    if (OnOurPins(addr)) {                             // our chips: over AHB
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
        Dirty(addr / 32);
        std::memcpy(ddr_ + addr, &v, size_t(size));
        return MemResult::Ok;
    }
    if (size == 4 && addr >= kPlicBase && addr < kPlmtEnd)
        return addr < kPlmtBase ? PlicAccess(true, addr - kPlicBase, v) : PlmtAccess(true, addr - kPlmtBase, v);
    if (OnOurPins(addr)) {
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

void A25::FenceI() {
    std::fill(std::begin(ic_tag_), std::end(ic_tag_), 0u);
    CleanAll();                                        // (measured on the board: it writes the data cache back)
}

// The commands of Andes's cache control (mcctlcommand) that the data cache knows.
void A25::CacheCommand(uint32_t command, uint32_t addr) {
    switch (command) {
        case 0:                                        // forget one line, not written back: the memory's again
            for (DirtyLine& w : dcache_[addr / 32 % kDSets])
                if (w.line == addr / 32) { std::memcpy(ddr_ + size_t(w.line) * 32, w.old, 32); w.line = ~0u; }
            d_last_ = ~0u;
            break;
        case 1: case 2: {                              // write one line back (2: and forget it)
            for (DirtyLine& w : dcache_[addr / 32 % kDSets]) if (w.line == addr / 32) w.line = ~0u;
            d_last_ = ~0u;
            break;
        }
        case 6: case 7: CleanAll(); break;             // write everything back (6: and forget it)
        default: break;
    }
}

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
            // HWDATA stays on the bus for the whole data phase, wait states and all (AHB's rule,
            // which the real A25 keeps). Until Day 5 the model put it there for one clock only,
            // and our bridge happened to read it on that clock; board prep's bridge reads it a
            // clock later, and got zeros.
            out.hwdata = cur_.wdata << (8 * (cur_.addr & 3));
            if (in.hreadyout) {                          // this edge ends the transfer
                cur_.rdata = in.hrdata;
                if (cur_.write && cur_.addr >= trace_lo && cur_.addr <= trace_hi)
                    std::fprintf(stderr, "[bus] write %08x = %08x (%d bytes)\n", cur_.addr, cur_.wdata, cur_.size);
                done_.push_back(cur_);
                phase_ = Phase::Idle;
                ++ahb_transfers;
            } else {
                ++ahb_wait_clocks;
            }
            break;
    }
}

// ============================================================================
// The AE350's machine timer (PLMT) and interrupt controller (PLIC)
// ============================================================================
// PLMT registers (manual, Table 15-1): +0x00/+0x04 mtime (low, high),
// +0x08/+0x0C mtimecmp for hart 0. Harts 1-3's compare registers don't exist here.
MemResult A25::PlmtAccess(bool write, uint32_t off, uint32_t& v) {
    if (!write) {
        switch (off) {
            case 0x0: v = uint32_t(mtime_); break;
            case 0x4: v = uint32_t(mtime_ >> 32); break;
            case 0x8: v = uint32_t(mtimecmp_); break;
            case 0xC: v = uint32_t(mtimecmp_ >> 32); break;
            default:  v = 0; break;
        }
        return MemResult::Ok;
    }
    switch (off) {
        case 0x0: mtime_ = (mtime_ & 0xFFFFFFFF00000000ull) | v; break;
        case 0x4: mtime_ = (mtime_ & 0xFFFFFFFFull) | uint64_t(v) << 32; break;
        case 0x8: mtimecmp_ = (mtimecmp_ & 0xFFFFFFFF00000000ull) | v; break;
        case 0xC: mtimecmp_ = (mtimecmp_ & 0xFFFFFFFFull) | uint64_t(v) << 32; break;
        default: break;
    }
    UpdateInterrupts();                                  // (a new mtimecmp clears the interrupt at once)
    return MemResult::Ok;
}

// PLIC registers: the standard RISC-V layout (what AROS's riscv64-sbi/kernel_plic.c
// programs), plus Andes' feature register at +0:
//   +0x000000          feature enable (Andes: bit 0 preemption, bit 1 vectored; kept, not acted on)
//   +0x000000 + 4*n    priority of source n (n = 1..31); 0 = never
//   +0x001000          pending bits
//   +0x002000 + 0x80*c enable bits, context c (0 = machine mode, 1 = supervisor mode)
//   +0x200000 + 0x1000*c  threshold: only priorities above it get through
//   +0x200004 + 0x1000*c  read: CLAIM (the best pending source, now "in service");
//                         write: COMPLETE (that source may interrupt again)
// Our lines are level-triggered: while a line is 1 and its source isn't in service,
// the source is pending; claiming clears it until the complete.
int A25::PlicBest(int ctx) const {
    uint32_t cand = plic_pending_ & plic_enable_[ctx] & ~1u;
    int best = 0;
    uint32_t best_pri = plic_threshold_[ctx];
    while (cand) {
        const int s = __builtin_ctz(cand);
        cand &= cand - 1;
        if (plic_priority_[s] > best_pri) {               // (a tie keeps the lower number)
            best = s;
            best_pri = plic_priority_[s];
        }
    }
    return best;
}

MemResult A25::PlicAccess(bool write, uint32_t off, uint32_t& v) {
    if (off < 0x1000) {                                   // feature / priorities
        const uint32_t n = off / 4;
        if (n == 0) { if (write) plic_feature_ = v & 3; else v = plic_feature_; }
        else if (n < 32) { if (write) plic_priority_[n] = v & 0xFF; else v = plic_priority_[n]; }
        else if (!write) v = 0;
    } else if (off == 0x1000) {
        if (!write) v = plic_pending_;
    } else if (off == 0x2000 || off == 0x2080) {
        const int c = off == 0x2000 ? 0 : 1;
        if (write) plic_enable_[c] = v & ~1u; else v = plic_enable_[c];
    } else if (off == 0x200000 || off == 0x201000) {
        const int c = off == 0x200000 ? 0 : 1;
        if (write) plic_threshold_[c] = v & 0xFF; else v = plic_threshold_[c];
    } else if (off == 0x200004 || off == 0x201004) {
        const int c = off == 0x200004 ? 0 : 1;
        if (write) {                                      // COMPLETE
            if (v > 0 && v < 32) plic_inservice_ &= ~(1u << v);
        } else {                                          // CLAIM
            const int s = PlicBest(c);
            if (s) {
                plic_pending_ &= ~(1u << s);
                plic_inservice_ |= 1u << s;
            }
            v = uint32_t(s);
        }
    } else if (!write) {
        v = 0;
    }
    UpdateInterrupts();
    return MemResult::Ok;
}

void A25::UpdateInterrupts() {
    // The gateways: a line that's 1 makes its source pending, unless it's in service.
    if (ext_lines_) {
        for (uint32_t lines = ext_lines_; lines; lines &= lines - 1) {
            const int s = PlicSource(__builtin_ctz(lines));
            if (!(plic_inservice_ >> s & 1)) plic_pending_ |= 1u << s;
        }
    }
    uint32_t mip = 0;
    if (mtime_ >= mtimecmp_) mip |= 1u << 7;              // MTIP
    if (PlicBest(1)) mip |= 1u << 9;                      // SEIP
    if (PlicBest(0)) mip |= 1u << 11;                     // MEIP
    cpu.irq_lines = mip;
}

void A25::Run() {
    // The machine timer counts whatever the CPU is doing (32.32 fixed point).
    mtime_frac_ += kMtimePerClock;
    mtime_ += mtime_frac_ >> 32;
    mtime_frac_ &= 0xFFFFFFFFull;
    UpdateInterrupts();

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
