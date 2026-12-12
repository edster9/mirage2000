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
//      │  AHB master: everything at 0x8000_0000..BFFF_FFFF│     (boot ROM, sysctl, UART ...)
//      │  a small instruction cache for code fetched there│
//      └──────────────────────────────────────────────────┘
//
// Timing: the CPU runs at 800 MHz (Sipeed's figure), our chips at 148.5 MHz:
// 5.39 CPU cycles per clock of ours. Instructions from the DDR3 take one cycle
// each (its caches would hide most of the DDR3's delay); an access to our chips
// is a real AHB transfer, clock by clock, and the CPU waits for it.
// ============================================================================
#pragma once

#include <cstdint>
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
    // chips). Everything else in 0x8000_0000 .. 0xFFFF_FFFF is the AE350's own. (On the real
    // A25 these are two ports, ROM and EXTS; the lab bench carries both on one set of AHB pins.)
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

    // Waiting for an AHB transfer to finish?
    bool Waiting() const { return phase_ != Phase::Idle; }

    // Statistics
    uint64_t ahb_transfers = 0, ahb_wait_clocks = 0, sleep_clocks = 0;

private:
    MemResult Read(uint32_t addr, int size, uint32_t& value, bool fetch) override;
    MemResult Write(uint32_t addr, int size, uint32_t value) override;
    void InstructionDone() override;
    void FenceI() override;

    // An AHB transfer of the current instruction (done, or the one in flight).
    struct Transfer {
        uint32_t addr = 0;
        int size = 4;
        bool write = false;
        uint32_t wdata = 0, rdata = 0;
    };
    MemResult DoTransfer(bool write, uint32_t addr, int size, uint32_t wdata, uint32_t& rdata);

    uint8_t* ddr_ = nullptr;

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

    uint32_t credit_ = 0;                // CPU cycles owed, 16.16 fixed point
    bool skip_breakpoint_once_ = false;
};
