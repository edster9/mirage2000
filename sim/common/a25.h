// ============================================================================
// Mirage 2000 — the A25 stand-in (sim/common/a25.h)
// ============================================================================
// On the board, the A25 RISC-V is a sealed block inside the FPGA, with its own
// DDR3 controller and an AHB port into our logic. This class plays that whole
// block on the lab bench, clipped onto system_top's ahb_* pins like any other
// piece of lab equipment:
//
//      ┌──────────────── A25 (this class) ────────────────┐
//      │  Rv32: the CPU (rv32.h)                          │
//      │  DDR3: 512 MB at 0x0000_0000 (its own memory)    │──── ahb_* pins ────▶ system_top
//      │  AHB master: the ROM region + the EXTS window    │     (boot ROM, sysctl, UART ...)
//      │  a small instruction cache for code fetched there│
//      │  PLMT: the machine timer (0xE600_0000)            │◀─── cpu_irq pins (EXT_INT[15:0])
//      │  PLIC: the interrupt controller (0xE400_0000)     │
//      └──────────────────────────────────────────────────┘
//
// Timing: the CPU runs at 800 MHz (Sipeed's figure), our chips at 148.5 MHz:
// 5.39 CPU cycles per clock of ours. Instructions from the DDR3 take one cycle
// each (its caches would hide most of the DDR3's delay); an access to our chips
// is a real AHB transfer, clock by clock, and the CPU waits for it.
// ============================================================================
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

#include "rv32.h"

// The AHB pins, as the CPU drives them (the master's outputs) ...
struct AhbOut {
    bool hsel = false;
    uint32_t haddr = 0;
    uint8_t htrans = 0;          // 0 IDLE, 2 NONSEQ
    bool hwrite = false;
    uint8_t hsize = 0;           // 0 byte, 1 halfword, 2 word
    bool hready = true;
    uint32_t hwdata = 0;
};
// ... and as our logic answers (the slave's outputs).
struct AhbIn {
    uint32_t hrdata = 0;
    bool hreadyout = true;
};

class A25 : public Rv32Bus {
public:
    static constexpr uint32_t kDdrBase = 0x00000000u, kDdrSize = 512u << 20;
    // What the AE350 passes on to our logic (Gowin's manual, Table 3-1: docs/ae350-notes.md):
    // the ROM/flash instruction region (our boot ROM) and the extended AHB slave window (our
    // chips). Everything else in 0x8000_0000 .. 0xFFFF_FFFF is the AE350's own. Two ports, as on
    // the real AE350: the ROM port (ROM_H*) for the first, EXTS for the second (Day 5).
    static constexpr uint32_t kRomBase = 0x80000000u, kRomEnd = 0x90000000u;   // [base, end)
    static constexpr uint32_t kExtBase = 0xE8000000u, kExtEnd = 0xF0000000u;
    static bool OnOurPins(uint32_t a) { return (a >= kRomBase && a < kRomEnd) || (a >= kExtBase && a < kExtEnd); }
    static constexpr uint32_t kResetPc = 0x80000000u;                            // the boot ROM

    A25();
    ~A25() override;
    A25(const A25&) = delete;
    A25& operator=(const A25&) = delete;

    Rv32 cpu;

    // The reset button: the CPU starts over (the DDR3 keeps its contents, as real DRAM would).
    void Reset();

    // ---- Called by the Machine every clock of ours -------------------------------
    // Before the rising edge: drive the AHB pins (and see whether a transfer ends at this edge).
    void AhbEdge(const AhbIn& in, AhbOut& out);
    // After the edge: run the CPU for its share of this clock (5.39 cycles).
    void Run();

    // ---- The debugger --------------------------------------------------------------
    // Breakpoints: the CPU stops BEFORE running an instruction at one of these addresses.
    std::vector<uint32_t> breakpoints;
    bool at_breakpoint = false;          // stopped at one (cleared by Resume())
    void Resume() { at_breakpoint = false; skip_breakpoint_once_ = true; }
    // Read the DDR3 directly (debugger, loaders). Other addresses: false.
    bool PeekDdr(uint32_t addr, uint8_t& v) const;
    void LoadDdr(uint32_t addr, const uint8_t* bytes, size_t n);

    // ---- The AE350's own timer and interrupt controller (inside the block, not on our
    //      pins; Gowin's manual: docs/ae350-notes.md) -----------------------------------
    static constexpr uint32_t kPlicBase = 0xE4000000u, kPlicEnd = 0xE6000000u;
    static constexpr uint32_t kPlmtBase = 0xE6000000u, kPlmtEnd = 0xE6100000u;
    // mtime's clock: the AHB/APB clock, which is ours: one tick per clock (the manual doesn't
    // say; board day: 148,750,002 ticks counted in a second. We had assumed 10 MHz, RTC_CLK's).
    static constexpr double kMtimeHz = 148'500'000.0;
    // Our 16 interrupt lines (system_top's cpu_irq pins), every clock.
    void SetExtInterrupts(uint16_t lines) { ext_lines_ = lines; }
    // The PLIC source each line arrives on: GP0 = 4, GP1 .. GP15 = 11 .. 25 (Table 4-2).
    static constexpr int PlicSource(int line) { return line == 0 ? 4 : 10 + line; }
    uint64_t Mtime() const { return mtime_; }
    uint64_t Mtimecmp() const { return mtimecmp_; }

    // What the MEMORY holds (not the CPU's data cache): Iris's way to a screen in main memory.
    // 16 bytes at a time.
    void MemoryBeat(uint32_t addr, uint32_t out[4]) const {
        std::memcpy(out, ddr_ + addr, 16);
        const uint32_t line = addr / 32;
        for (const DirtyLine& w : dcache_[line % kDSets])
            if (w.line == line) std::memcpy(out, w.old + (addr & 16), 16);
    }

    // ... and Bella writing there. In a line the CPU has changed itself only the memory gets her
    // bytes: the CPU goes on seeing its own, and writes them over hers one day. That's what happens
    // when a driver forgets to clean the cache. (A line the CPU only READ would hide her bytes on
    // the real one as well; the model doesn't know which those are.)
    void MemoryWrite(uint32_t addr, const uint32_t data[4], uint16_t be) {
        uint8_t* to = ddr_ + addr;
        const uint32_t line = addr / 32;
        for (DirtyLine& w : dcache_[line % kDSets]) if (w.line == line) to = w.old + (addr & 16);
        if (be == 0xFFFF) { std::memcpy(to, data, 16); return; }
        for (int i = 0; i < 16; ++i) if (be >> i & 1) to[i] = uint8_t(data[i / 4] >> (8 * (i & 3)));
    }

    // Waiting for an AHB transfer to finish?
    bool Waiting() const { return phase_ != Phase::Idle; }
    // The transfer under way is for the boot ROM: the AE350's ROM port (ROM_H*), not EXTS.
    bool OnRomPort() const { return phase_ != Phase::Idle && cur_.addr >= kRomBase && cur_.addr < kRomEnd; }

    // Statistics
    // Atomic instructions on the DDR3: on the board one stops the CPU for good unless its
    // cache line is in the data cache (measured: sw/cpuprobe). Counted; the first few are printed.
    uint64_t atomics = 0;
    uint64_t ahb_transfers = 0, ahb_wait_clocks = 0, sleep_clocks = 0;
    // Lab equipment: M2K_TRACE_WRITES=lo-hi (hex) prints every bus write in that range (stderr).
    uint32_t trace_lo = 1, trace_hi = 0;

private:
    MemResult Read(uint32_t addr, int size, uint32_t& value, bool fetch) override;
    MemResult Write(uint32_t addr, int size, uint32_t value) override;
    void InstructionDone() override;
    bool MidInstruction() const override { return !done_.empty(); }
    void FenceI() override;
    void CacheCommand(uint32_t command, uint32_t addr) override;
    bool IsDevice(uint32_t addr) const override { return addr >= 0x80000000u; }
    uint32_t ExtraMisa() const override { return (1u << 13) | (1u << 23); }
    void Atomic(uint32_t pc, uint32_t addr) override;

    // An AHB transfer of the current instruction (done, or the one in flight).
    struct Transfer {
        uint32_t addr = 0;
        int size = 4;
        bool write = false;
        uint32_t wdata = 0, rdata = 0;
    };
    MemResult DoTransfer(bool write, uint32_t addr, int size, uint32_t wdata, uint32_t& rdata);

    uint8_t* ddr_ = nullptr;

    // The data cache, as far as OTHERS can see it: 32 KB, 4 ways, lines of 32 bytes, written back
    // only when their place is needed or on a command. The CPU always sees ddr_; for a line it
    // has written and not written back, what the memory itself still holds is kept here.
    // (Reads push lines out too on the real one: here only writes do, so lines stay longer.)
    struct DirtyLine { uint32_t line = ~0u; uint8_t old[32]; };
    static constexpr uint32_t kDSets = 256, kDWays = 4;
    DirtyLine dcache_[kDSets][kDWays];
    uint8_t d_next_[kDSets] = {};
    uint32_t d_last_ = ~0u;              // the line written last (the usual case: the same again)
    void Dirty(uint32_t line) {
        if (line == d_last_) return;
        d_last_ = line;
        auto& set = dcache_[line % kDSets];
        for (const DirtyLine& w : set) if (w.line == line) return;
        DirtyLine& w = set[d_next_[line % kDSets]++ % kDWays];
        w.line = line;
        std::memcpy(w.old, ddr_ + size_t(line) * 32, 32);
    }
    void CleanAll() {
        for (auto& set : dcache_) for (DirtyLine& w : set) w.line = ~0u;
        d_last_ = ~0u;
    }

    // The answers of the instruction being run, in order (it may run several times
    // while it waits: each transfer must happen exactly once).
    std::vector<Transfer> done_;
    size_t next_ = 0;                    // the next answer the re-run will ask for
    enum class Phase { Idle, Pending, Address, Data } phase_ = Phase::Idle;
    Transfer cur_;

    // Instruction cache for code fetched over AHB: direct-mapped, one word per line.
    static constexpr int kIcacheLines = 1024;
    uint32_t ic_tag_[kIcacheLines];      // word address + 1 (0 = empty)
    uint32_t ic_data_[kIcacheLines];

    // PLMT: mtime counts kMtimeHz; a timer interrupt while mtime >= mtimecmp.
    uint64_t mtime_ = 0, mtimecmp_ = ~0ull, mtime_frac_ = 0;
    MemResult PlmtAccess(bool write, uint32_t off, uint32_t& v);
    // PLIC: sources 1..31; two contexts: 0 = hart 0 in machine mode, 1 = in supervisor mode.
    uint16_t ext_lines_ = 0;
    uint32_t plic_priority_[32] = {}, plic_pending_ = 0, plic_inservice_ = 0;
    uint32_t plic_enable_[2] = {}, plic_threshold_[2] = {}, plic_feature_ = 0;
    MemResult PlicAccess(bool write, uint32_t off, uint32_t& v);
    int PlicBest(int ctx) const;         // the source a claim would get (0: none)
    void UpdateInterrupts();             // the CPU's mip lines from the timer and the PLIC

    uint32_t credit_ = 0;                // CPU cycles owed, 16.16 fixed point
    bool skip_breakpoint_once_ = false;
};
