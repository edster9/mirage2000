// ============================================================================
// Mirage 2000 — a RISC-V CPU in C++ (sim/common/rv32.h)
// ============================================================================
// The lab bench's stand-in for the A25, the hard RISC-V inside the FPGA
// (ROADMAP: "the CPU in the lab bench: our own C++ RISC-V model"). The real
// one is sealed: no Verilog of it exists to simulate. This model runs the same
// instruction set, one instruction at a time:
//
//   RV32I    the base: 32 registers of 32 bits, loads/stores, arithmetic, branches
//   M        multiply and divide
//   A        atomic memory operations (LR/SC, AMOs)
//   C        compressed instructions: the common ones in 16 bits instead of 32
//   Zicsr    the control and status registers (CSRs)
//   Zifencei FENCE.I
//   F, D     floating point, single and double precision (Phase 1b: rv32_fp.cpp)
//   privileged spec: machine, supervisor and user modes, traps and interrupts
//   (The MMU's address translation: later.)
//
// It never knows where memory is: every access goes through an Rv32Bus. A bus
// may answer at once (Ok), refuse (Fault: an access fault trap), or say "not
// yet" (Stall): it has started a transfer on the AHB pins and needs clocks.
// Then the instruction is abandoned WITHOUT changing anything, and run again
// from the start once the answer is there (the bus remembers the answers of the
// current instruction, so each transfer happens exactly once).
// ============================================================================
#pragma once

#include <cstdint>
#include <string>

enum class MemResult { Ok, Stall, Fault };

class Rv32Bus {
public:
    virtual ~Rv32Bus() = default;
    // size: 1, 2 or 4 bytes. `fetch`: an instruction fetch.
    virtual MemResult Read(uint32_t addr, int size, uint32_t& value, bool fetch) = 0;
    virtual MemResult Write(uint32_t addr, int size, uint32_t value) = 0;
    // The CPU finished (or trapped out of) an instruction: forget its answers.
    virtual void InstructionDone() {}
    // An instruction is part-way through its bus transfers (it will be tried again
    // when the next one is done): no interrupt may come in between.
    virtual bool MidInstruction() const { return false; }
    // Is this address a chip's, not memory the caches cover? The A25 traps on every unaligned
    // access there (measured on the board: sw/cpuprobe).
    virtual bool IsDevice(uint32_t) const { return false; }
    // Extensions the CPU block names in misa that the model doesn't have (the A25: N, X).
    virtual uint32_t ExtraMisa() const { return 0; }
    // An atomic instruction ran (amo*, lr, sc), at this pc, on this address.
    virtual void Atomic(uint32_t /*pc*/, uint32_t /*addr*/) {}
    // FENCE.I: instruction memory may have changed.
    virtual void FenceI() {}
    // Andes: a cache command (CSR mcctlcommand) for the address in mcctlbeginaddr.
    virtual void CacheCommand(uint32_t /*command*/, uint32_t /*addr*/) {}
};

class Rv32 {
public:
    explicit Rv32(Rv32Bus& bus);

    void Reset(uint32_t pc);

    enum class StepResult { Retired, Trapped, Stalled, Sleeping };
    // Run (or try to run) one instruction.
    StepResult Step();

    // ---- State (public: the debugger reads it) ----------------------------
    uint32_t x[32] = {};       // x0 is always 0
    uint64_t f[32] = {};       // the floating-point registers (64 bits: D; a single is "NaN-boxed")
    uint32_t fflags = 0;       // the accrued exceptions: NV DZ OF UF NX (fcsr bits 4..0)
    uint32_t frm = 0;          // the rounding mode for "dynamic" instructions (fcsr bits 7..5)
    uint32_t pc = 0;
    int priv = 3;              // 3 machine, 1 supervisor, 0 user
    bool sleeping = false;     // in WFI, waiting for an interrupt
    uint64_t cycles = 0, instret = 0;

    // The interrupt lines the CPU sees (set by the platform): bit numbers as in
    // mip: 3 machine software, 7 machine timer, 9 supervisor external, 11 machine external.
    uint32_t irq_lines = 0;

    // Read a CSR for the debugger (no privilege checks, no side effects).
    bool PeekCsr(uint32_t num, uint32_t& value) const;

    // The last trap taken (for the debugger and the tests).
    uint32_t last_trap_cause = 0, last_trap_pc = 0, last_trap_tval = 0;
    uint64_t traps = 0;        // every trap: exceptions and interrupts
    uint64_t interrupts = 0;   // ... of which interrupts (so exceptions = traps - interrupts)

    // A compressed (16-bit) instruction's 32-bit twin; 0 = illegal. (The CPU runs C
    // instructions this way; the disassembler shows them this way too.)
    static uint32_t ExpandCompressed(uint16_t c);
    static const char* RegName(int r);     // "zero", "ra", "sp", ...
    static const char* FpRegName(int r);   // "ft0", "fs0", "fa0", ...
    static const char* CauseName(uint32_t cause);

    // Values the identification CSRs report (stand-ins until read from the real chip).
    static constexpr uint32_t kMisa = (1u << 30) | (1u << 0) /*A*/ | (1u << 2) /*C*/ | (1u << 3) /*D*/ |
                                      (1u << 5) /*F*/ | (1u << 8) /*I*/ | (1u << 12) /*M*/ | (1u << 18) /*S*/ |
                                      (1u << 20) /*U*/;
    static constexpr uint32_t kMvendorid = 0x31E;          // Andes Technology's JEDEC ID

private:
    // One instruction; false = it must be retried (the bus stalled).
    struct Trap { uint32_t cause, tval; };
    enum class Exec { Done, Stall, Trap };
    Exec Execute(uint32_t inst, uint32_t len, uint32_t& next_pc, Trap& trap);
    Exec ExecuteFp(uint32_t inst, Trap& trap);           // the F and D instructions (rv32_fp.cpp)
    // Memory through the bus (misaligned: byte by byte); a fault fills `trap`.
    Exec MemLoad(uint32_t addr, int size, uint32_t& v, Trap& trap);
    Exec MemStore(uint32_t addr, int size, uint32_t v, Trap& trap);
    // The FPU's state in mstatus.FS: 0 off (FP instructions are illegal), 1 initial,
    // 2 clean, 3 dirty (changed since the OS last saved it: it knows to save it again).
    bool FpOn() const { return (mstatus_ >> 13) & 3; }
    // Does the CPU do an unaligned access here by itself? (else it traps)
    bool UnalignedOk(uint32_t addr) const { return (mmisc_ctl_ & 0x40) && !bus_.IsDevice(addr); }
    void FpDirty() { mstatus_ |= 3u << 13; }

    void TakeTrap(uint32_t cause, uint32_t tval, bool interrupt);
    bool CheckInterrupts();

    // CSRs
    bool CsrRead(uint32_t num, uint32_t& value);    // false = illegal
    bool CsrWrite(uint32_t num, uint32_t value);
    uint32_t Mip() const { return mip_ | (irq_lines & ((1u << 3) | (1u << 7) | (1u << 9) | (1u << 11))); }

    Rv32Bus& bus_;

    // LR/SC: the reservation (one word)
    bool reserved_ = false;
    uint32_t reservation_ = 0;

    uint32_t mcctl_addr_ = 0;
    uint32_t mcache_ctl_ = 0, mmisc_ctl_ = 0x48;     // (after a reset, as read on the board)
    uint32_t mstatus_ = 0, medeleg_ = 0, mideleg_ = 0, mie_ = 0, mip_ = 0, mtvec_ = 0, mscratch_ = 0, mepc_ = 0,
             mcause_ = 0, mtval_ = 0, mcounteren_ = 0, mcountinhibit_ = 0;
    uint32_t stvec_ = 0, sscratch_ = 0, sepc_ = 0, scause_ = 0, stval_ = 0, scounteren_ = 0, satp_ = 0;
    uint32_t pmpcfg_[4] = {}, pmpaddr_[16] = {};
    uint32_t tselect_ = 0;
    bool instret_written_ = false;   // a CSR write to minstret: this instruction doesn't count
};
