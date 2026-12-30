// ============================================================================
// Mirage 2000 — a RISC-V CPU in C++ (sim/common/rv32.cpp)
// See rv32.h. The instruction set: "The RISC-V Instruction Set Manual",
// volume I (unprivileged) and volume II (privileged).
// ============================================================================
#include "rv32.h"

namespace {

// ---- Immediates, as the instruction formats scatter them --------------------
inline int32_t ImmI(uint32_t i) { return int32_t(i) >> 20; }
inline int32_t ImmS(uint32_t i) { return ((int32_t(i) >> 25) << 5) | int32_t((i >> 7) & 0x1F); }
inline int32_t ImmB(uint32_t i) {
    return (int32_t(i & 0x80000000u) >> 19) | int32_t((i & 0x80) << 4) | int32_t((i >> 20) & 0x7E0) |
           int32_t((i >> 7) & 0x1E);
}
inline int32_t ImmJ(uint32_t i) {
    return (int32_t(i & 0x80000000u) >> 11) | int32_t(i & 0xFF000) | int32_t((i >> 9) & 0x800) |
           int32_t((i >> 20) & 0x7FE);
}

// ---- Encoders (to turn a compressed instruction into its 32-bit twin) --------
inline uint32_t EncI(int32_t imm, uint32_t rs1, uint32_t f3, uint32_t rd, uint32_t op) {
    return (uint32_t(imm) & 0xFFF) << 20 | rs1 << 15 | f3 << 12 | rd << 7 | op;
}
inline uint32_t EncS(int32_t imm, uint32_t rs2, uint32_t rs1, uint32_t f3, uint32_t op) {
    return ((uint32_t(imm) >> 5) & 0x7F) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | (uint32_t(imm) & 0x1F) << 7 | op;
}
inline uint32_t EncB(int32_t imm, uint32_t rs2, uint32_t rs1, uint32_t f3) {
    const uint32_t u = uint32_t(imm);
    return ((u >> 12) & 1) << 31 | ((u >> 5) & 0x3F) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | ((u >> 1) & 0xF) << 8 |
           ((u >> 11) & 1) << 7 | 0x63;
}
inline uint32_t EncJ(int32_t imm, uint32_t rd) {
    const uint32_t u = uint32_t(imm);
    return ((u >> 20) & 1) << 31 | ((u >> 1) & 0x3FF) << 21 | ((u >> 11) & 1) << 20 | ((u >> 12) & 0xFF) << 12 |
           rd << 7 | 0x6F;
}
inline uint32_t EncR(uint32_t f7, uint32_t rs2, uint32_t rs1, uint32_t f3, uint32_t rd, uint32_t op) {
    return f7 << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | rd << 7 | op;
}
inline uint32_t Bit(uint32_t v, int b) { return (v >> b) & 1; }
inline int32_t SignExt(uint32_t v, int bits) { return int32_t(v << (32 - bits)) >> (32 - bits); }

// mstatus bits
constexpr uint32_t SIE = 1u << 1, MIE = 1u << 3, SPIE = 1u << 5, MPIE = 1u << 7, SPP = 1u << 8;
constexpr uint32_t MPP_SHIFT = 11, MPP = 3u << 11, MPRV = 1u << 17, SUM = 1u << 18, MXR = 1u << 19;
constexpr uint32_t TVM = 1u << 20, TW = 1u << 21, TSR = 1u << 22, FS = 3u << 13, SD = 1u << 31;
constexpr uint32_t kMstatusMask = SIE | MIE | SPIE | MPIE | SPP | MPP | FS | MPRV | SUM | MXR | TVM | TW | TSR;
constexpr uint32_t kSstatusMask = SIE | SPIE | SPP | FS | SUM | MXR;
// SD ("state dirty") summarizes FS == dirty; it's read-only, worked out when read.
inline uint32_t WithSd(uint32_t status) { return ((status & FS) == FS) ? (status | SD) : status; }
// interrupt bits (mip / mie)
constexpr uint32_t kSupervisorInts = (1u << 1) | (1u << 5) | (1u << 9);
constexpr uint32_t kAllInts = kSupervisorInts | (1u << 3) | (1u << 7) | (1u << 11);
// exceptions that may be delegated to S-mode (not "ecall from M", 11)
constexpr uint32_t kDelegableExceptions = 0xB3FF;

// trap causes
enum : uint32_t {
    kFetchFault = 1, kIllegal = 2, kBreakpoint = 3, kLoadMisaligned = 4, kLoadFault = 5,
    kStoreMisaligned = 6, kStoreFault = 7, kEcallU = 8,
};

}  // namespace

Rv32::Rv32(Rv32Bus& bus) : bus_(bus) { Reset(0); }

void Rv32::Reset(uint32_t start) {
    for (uint32_t& r : x) r = 0;
    for (uint64_t& r : f) r = 0;
    fflags = frm = 0;
    pc = start;
    priv = 3;
    sleeping = false;
    reserved_ = false;
    mstatus_ = medeleg_ = mideleg_ = mie_ = mip_ = mtvec_ = mscratch_ = mepc_ = mcause_ = mtval_ = 0;
    mstatus_ = MPP;                                               // (as the A25 comes out of reset)
    mcounteren_ = mcountinhibit_ = 0;
    stvec_ = sscratch_ = sepc_ = scause_ = stval_ = scounteren_ = satp_ = 0;
    for (uint32_t& p : pmpcfg_) p = 0;
    for (uint32_t& p : pmpaddr_) p = 0;
    tselect_ = 0;
}

// ============================================================================
// One instruction
// ============================================================================
Rv32::StepResult Rv32::Step() {
    // Interrupts come between instructions, never inside one. An instruction that
    // talks to our chips is tried again until its transfers are done (their answers
    // kept meanwhile); an interrupt taken between two tries would throw them away and
    // run the instruction again after it: a store to a chip sent twice (found on
    // Day 3: an SD card read lost a byte whenever the timer interrupted it).
    if (!bus_.MidInstruction() && CheckInterrupts()) {
        bus_.InstructionDone();
        return StepResult::Trapped;
    }
    if (sleeping) return StepResult::Sleeping;

    // ---- Fetch: 16 bits first; the low 2 bits say whether there are 16 more ----
    uint32_t lo = 0, hi = 0, inst, len;
    MemResult r = bus_.Read(pc, 2, lo, true);
    if (r == MemResult::Stall) return StepResult::Stalled;
    if (r == MemResult::Fault) {
        TakeTrap(kFetchFault, pc, false);
        bus_.InstructionDone();
        return StepResult::Trapped;
    }
    if ((lo & 3) != 3) {
        inst = ExpandCompressed(uint16_t(lo));
        len = 2;
        if (!inst) {
            TakeTrap(kIllegal, lo & 0xFFFF, false);
            bus_.InstructionDone();
            ++cycles;
            return StepResult::Trapped;
        }
    } else {
        r = bus_.Read(pc + 2, 2, hi, true);
        if (r == MemResult::Stall) return StepResult::Stalled;
        if (r == MemResult::Fault) {
            TakeTrap(kFetchFault, pc + 2, false);
            bus_.InstructionDone();
            return StepResult::Trapped;
        }
        inst = (lo & 0xFFFF) | (hi << 16);
        len = 4;
    }

    // ---- Execute ----
    uint32_t next = pc + len;
    Trap trap{0, 0};
    const Exec e = Execute(inst, len, next, trap);
    if (e == Exec::Stall) return StepResult::Stalled;
    ++cycles;
    if (e == Exec::Trap) {
        // An illegal instruction reports itself (the 16 original bits if compressed).
        if (trap.cause == kIllegal) trap.tval = len == 2 ? (lo & 0xFFFF) : inst;
        TakeTrap(trap.cause, trap.tval, false);
        bus_.InstructionDone();
        return StepResult::Trapped;
    }
    x[0] = 0;
    pc = next;
    if (!(mcountinhibit_ & 4) && !instret_written_) ++instret;
    instret_written_ = false;
    bus_.InstructionDone();
    return StepResult::Retired;
}

// Memory, through the bus. Misaligned accesses are allowed in the DDR3 (unless mmisc_ctl's bit 6
// is off) and become single-byte accesses; at our chips' addresses, chip RAM too, the A25
// refuses them, whatever that bit says (board day 2: AROS drew text that way and crashed).
Rv32::Exec Rv32::MemLoad(uint32_t addr, int size, uint32_t& v, Trap& trap) {
    MemResult res;
    if (addr % uint32_t(size) != 0 && !UnalignedOk(addr)) {
        trap = {kLoadMisaligned, addr};
        return Exec::Trap;
    }
    if (addr % uint32_t(size) == 0) {
        res = bus_.Read(addr, size, v, false);
    } else {
        v = 0;
        res = MemResult::Ok;
        for (int i = 0; i < size && res == MemResult::Ok; ++i) {
            uint32_t byte = 0;
            res = bus_.Read(addr + uint32_t(i), 1, byte, false);
            v |= (byte & 0xFF) << (8 * i);
        }
    }
    if (res == MemResult::Stall) return Exec::Stall;
    if (res == MemResult::Fault) {
        trap = {kLoadFault, addr};
        return Exec::Trap;
    }
    return Exec::Done;
}

Rv32::Exec Rv32::MemStore(uint32_t addr, int size, uint32_t v, Trap& trap) {
    MemResult res;
    if (addr % uint32_t(size) != 0 && !UnalignedOk(addr)) {
        trap = {kStoreMisaligned, addr};
        return Exec::Trap;
    }
    if (addr % uint32_t(size) == 0) {
        res = bus_.Write(addr, size, v);
    } else {
        res = MemResult::Ok;
        for (int i = 0; i < size && res == MemResult::Ok; ++i)
            res = bus_.Write(addr + uint32_t(i), 1, (v >> (8 * i)) & 0xFF);
    }
    if (res == MemResult::Stall) return Exec::Stall;
    if (res == MemResult::Fault) {
        trap = {kStoreFault, addr};
        return Exec::Trap;
    }
    if (reserved_ && (addr & ~3u) == reservation_) reserved_ = false;   // a store breaks a reservation
    return Exec::Done;
}

Rv32::Exec Rv32::Execute(uint32_t inst, uint32_t len, uint32_t& next, Trap& trap) {
    const uint32_t op = inst & 0x7F, rd = (inst >> 7) & 31, f3 = (inst >> 12) & 7, rs1 = (inst >> 15) & 31,
                   rs2 = (inst >> 20) & 31, f7 = inst >> 25;
    const uint32_t a = x[rs1], b = x[rs2];
    auto illegal = [&]() {
        trap = {kIllegal, 0};
        return Exec::Trap;
    };
    auto set = [&](uint32_t v) {
        if (rd) x[rd] = v;
        return Exec::Done;
    };

    auto load = [&](uint32_t addr, int size, uint32_t& v) { return MemLoad(addr, size, v, trap); };
    auto store = [&](uint32_t addr, int size, uint32_t v) { return MemStore(addr, size, v, trap); };

    switch (op) {
        case 0x37: return set(inst & 0xFFFFF000u);                              // LUI
        case 0x17: return set(pc + (inst & 0xFFFFF000u));                       // AUIPC
        case 0x6F:                                                              // JAL
            next = pc + uint32_t(ImmJ(inst));
            return set(pc + len);
        case 0x67:                                                              // JALR
            if (f3) return illegal();
            next = (a + uint32_t(ImmI(inst))) & ~1u;
            return set(pc + len);
        case 0x63: {                                                            // branches
            bool take;
            switch (f3) {
                case 0: take = a == b; break;
                case 1: take = a != b; break;
                case 4: take = int32_t(a) < int32_t(b); break;
                case 5: take = int32_t(a) >= int32_t(b); break;
                case 6: take = a < b; break;
                case 7: take = a >= b; break;
                default: return illegal();
            }
            if (take) next = pc + uint32_t(ImmB(inst));
            return Exec::Done;
        }
        case 0x03: {                                                            // loads
            const uint32_t addr = a + uint32_t(ImmI(inst));
            uint32_t v = 0;
            Exec e;
            switch (f3) {
                case 0: e = load(addr, 1, v); v = uint32_t(SignExt(v & 0xFF, 8)); break;
                case 1: e = load(addr, 2, v); v = uint32_t(SignExt(v & 0xFFFF, 16)); break;
                case 2: e = load(addr, 4, v); break;
                case 4: e = load(addr, 1, v); v &= 0xFF; break;
                case 5: e = load(addr, 2, v); v &= 0xFFFF; break;
                default: return illegal();
            }
            if (e != Exec::Done) return e;
            return set(v);
        }
        case 0x23: {                                                            // stores
            const uint32_t addr = a + uint32_t(ImmS(inst));
            switch (f3) {
                case 0: return store(addr, 1, b & 0xFF);
                case 1: return store(addr, 2, b & 0xFFFF);
                case 2: return store(addr, 4, b);
                default: return illegal();
            }
        }
        case 0x13: {                                                            // OP-IMM
            const uint32_t imm = uint32_t(ImmI(inst)), sh = (inst >> 20) & 31;
            switch (f3) {
                case 0: return set(a + imm);
                case 2: return set(int32_t(a) < int32_t(imm) ? 1 : 0);
                case 3: return set(a < imm ? 1 : 0);
                case 4: return set(a ^ imm);
                case 6: return set(a | imm);
                case 7: return set(a & imm);
                case 1: if (f7) return illegal(); return set(a << sh);            // (RV32: shamt[5] must be 0)
                default:
                    if (f7 == 0) return set(a >> sh);
                    if (f7 == 0x20) return set(uint32_t(int32_t(a) >> sh));
                    return illegal();
            }
        }
        case 0x33: {                                                            // OP
            if (f7 == 1) {                                                      // M: multiply, divide
                const int32_t sa = int32_t(a), sb = int32_t(b);
                switch (f3) {
                    case 0: return set(a * b);
                    case 1: return set(uint32_t((int64_t(sa) * int64_t(sb)) >> 32));
                    case 2: return set(uint32_t((int64_t(sa) * int64_t(uint64_t(b))) >> 32));
                    case 3: return set(uint32_t((uint64_t(a) * uint64_t(b)) >> 32));
                    case 4: return set(b == 0 ? ~0u : (sa == INT32_MIN && sb == -1) ? a : uint32_t(sa / sb));
                    case 5: return set(b == 0 ? ~0u : a / b);
                    case 6: return set(b == 0 ? a : (sa == INT32_MIN && sb == -1) ? 0 : uint32_t(sa % sb));
                    default: return set(b == 0 ? a : a % b);
                }
            }
            if (f7 != 0 && !(f7 == 0x20 && (f3 == 0 || f3 == 5))) return illegal();
            switch (f3) {
                case 0: return set(f7 ? a - b : a + b);
                case 1: return set(a << (b & 31));
                case 2: return set(int32_t(a) < int32_t(b) ? 1 : 0);
                case 3: return set(a < b ? 1 : 0);
                case 4: return set(a ^ b);
                case 5: return set(f7 ? uint32_t(int32_t(a) >> (b & 31)) : a >> (b & 31));
                case 6: return set(a | b);
                default: return set(a & b);
            }
        }
        case 0x0F:                                                              // FENCE, FENCE.I
            if (f3 == 1) bus_.FenceI();
            else if (f3 != 0) return illegal();
            return Exec::Done;
        case 0x2F: {                                                            // A: atomics
            if (f3 != 2) return illegal();
            const uint32_t f5 = inst >> 27;
            if (a & 3) {
                trap = {f5 == 2 ? kLoadMisaligned : kStoreMisaligned, a};
                return Exec::Trap;
            }
            bus_.Atomic(pc, a);
            if (f5 == 2) {                                                      // LR.W
                if (rs2) return illegal();
                uint32_t v;
                const Exec e = load(a, 4, v);
                if (e != Exec::Done) return e;
                reserved_ = true;
                reservation_ = a;
                return set(v);
            }
            if (f5 == 3) {                                                      // SC.W
                if (!reserved_ || reservation_ != a) {
                    reserved_ = false;
                    return set(1);
                }
                const Exec e = store(a, 4, b);
                if (e != Exec::Done) return e;
                reserved_ = false;
                return set(0);
            }
            uint32_t old;
            Exec e = load(a, 4, old);
            if (e != Exec::Done) return e;
            uint32_t nv;
            switch (f5) {
                case 0x01: nv = b; break;                                       // AMOSWAP
                case 0x00: nv = old + b; break;                                 // AMOADD
                case 0x04: nv = old ^ b; break;                                 // AMOXOR
                case 0x0C: nv = old & b; break;                                 // AMOAND
                case 0x08: nv = old | b; break;                                 // AMOOR
                case 0x10: nv = int32_t(old) < int32_t(b) ? old : b; break;     // AMOMIN
                case 0x14: nv = int32_t(old) > int32_t(b) ? old : b; break;     // AMOMAX
                case 0x18: nv = old < b ? old : b; break;                       // AMOMINU
                case 0x1C: nv = old > b ? old : b; break;                       // AMOMAXU
                default: return illegal();
            }
            e = store(a, 4, nv);
            if (e != Exec::Done) return e;
            return set(old);
        }
        case 0x07: case 0x27: case 0x43: case 0x47: case 0x4B: case 0x4F: case 0x53:
            return ExecuteFp(inst, trap);                                       // F, D
        case 0x73: {                                                            // SYSTEM
            if (f3 == 0) {
                if (inst == 0x00000073) {                                       // ECALL
                    trap = {kEcallU + uint32_t(priv), 0};
                    return Exec::Trap;
                }
                if (inst == 0x00100073) {                                       // EBREAK
                    trap = {kBreakpoint, pc};
                    return Exec::Trap;
                }
                if (inst == 0x30200073) {                                       // MRET
                    if (priv < 3) return illegal();
                    const int to = int((mstatus_ & MPP) >> MPP_SHIFT);
                    mstatus_ = (mstatus_ & ~(MIE | MPIE | MPP)) | ((mstatus_ & MPIE) ? MIE : 0) | MPIE;
                    if (to != 3) mstatus_ &= ~MPRV;
                    priv = to;
                    next = mepc_;
                    return Exec::Done;
                }
                if (inst == 0x10200073) {                                       // SRET
                    if (priv < 1 || (priv == 1 && (mstatus_ & TSR))) return illegal();
                    const int to = (mstatus_ & SPP) ? 1 : 0;
                    mstatus_ = (mstatus_ & ~(SIE | SPIE | SPP)) | ((mstatus_ & SPIE) ? SIE : 0) | SPIE;
                    mstatus_ &= ~MPRV;
                    priv = to;
                    next = sepc_;
                    return Exec::Done;
                }
                if (inst == 0x10500073) {                                       // WFI
                    if (priv == 0 || (priv < 3 && (mstatus_ & TW))) return illegal();
                    sleeping = true;
                    return Exec::Done;
                }
                if ((inst & 0xFE007FFF) == 0x12000073) {                        // SFENCE.VMA
                    if (priv < 1 || (priv == 1 && (mstatus_ & TVM))) return illegal();
                    return Exec::Done;                                          // (no TLB yet)
                }
                return illegal();
            }
            if (f3 == 4) return illegal();
            // CSRRW / CSRRS / CSRRC, and their immediate forms (the "rs1" field is the value)
            const uint32_t csr = inst >> 20;
            const uint32_t src = (f3 & 4) ? rs1 : a;
            const bool writes = (f3 & 3) == 1 || rs1 != 0;
            const bool reads = (f3 & 3) != 1 || rd != 0;
            if (int((csr >> 8) & 3) > priv) return illegal();                   // too privileged
            if (writes && (csr >> 10) == 3) return illegal();                   // read-only
            uint32_t old = 0;
            if ((reads || !writes) && !CsrRead(csr, old)) return illegal();
            if (writes) {
                uint32_t nv = src;
                if ((f3 & 3) == 2) nv = old | src;
                if ((f3 & 3) == 3) nv = old & ~src;
                if (!reads && !CsrRead(csr, old)) return illegal();             // (exists?)
                if (!CsrWrite(csr, nv)) return illegal();
            }
            return set(old);
        }
        default:
            return illegal();
    }
}

// ============================================================================
// Compressed instructions -> their 32-bit twins (RV32C, with F and D's loads/stores)
// ============================================================================
uint32_t Rv32::ExpandCompressed(uint16_t c) {
    const uint32_t q = c & 3, f3 = (c >> 13) & 7;
    const uint32_t rd = (c >> 7) & 31, rs2 = (c >> 2) & 31;       // full register numbers
    const uint32_t rdp = ((c >> 2) & 7) + 8, rs1p = ((c >> 7) & 7) + 8;   // x8..x15
    const int32_t imm6 = SignExt((Bit(c, 12) << 5) | ((c >> 2) & 31), 6);
    const uint32_t shamt = (Bit(c, 12) << 5) | ((c >> 2) & 31);
    const uint32_t lw_imm = (((c >> 10) & 7) << 3) | (Bit(c, 6) << 2) | (Bit(c, 5) << 6);
    const uint32_t ld_imm = (((c >> 10) & 7) << 3) | (((c >> 5) & 3) << 6);
    const int32_t j_imm = SignExt((Bit(c, 12) << 11) | (Bit(c, 11) << 4) | (((c >> 9) & 3) << 8) | (Bit(c, 8) << 10) |
                                      (Bit(c, 7) << 6) | (Bit(c, 6) << 7) | (((c >> 3) & 7) << 1) | (Bit(c, 2) << 5),
                                  12);
    const int32_t b_imm = SignExt((Bit(c, 12) << 8) | (((c >> 10) & 3) << 3) | (((c >> 5) & 3) << 6) |
                                      (((c >> 3) & 3) << 1) | (Bit(c, 2) << 5),
                                  9);
    switch (q) {
        case 0:
            switch (f3) {
                case 0: {                                                       // C.ADDI4SPN
                    const uint32_t imm = (((c >> 11) & 3) << 4) | (((c >> 7) & 15) << 6) | (Bit(c, 6) << 2) |
                                         (Bit(c, 5) << 3);
                    return imm ? EncI(int32_t(imm), 2, 0, rdp, 0x13) : 0;
                }
                case 1: return EncI(int32_t(ld_imm), rs1p, 3, rdp, 0x07);      // C.FLD
                case 2: return EncI(int32_t(lw_imm), rs1p, 2, rdp, 0x03);      // C.LW
                case 3: return EncI(int32_t(lw_imm), rs1p, 2, rdp, 0x07);      // C.FLW
                case 5: return EncS(int32_t(ld_imm), rdp, rs1p, 3, 0x27);      // C.FSD
                case 6: return EncS(int32_t(lw_imm), rdp, rs1p, 2, 0x23);      // C.SW
                case 7: return EncS(int32_t(lw_imm), rdp, rs1p, 2, 0x27);      // C.FSW
                default: return 0;
            }
        case 1:
            switch (f3) {
                case 0: return EncI(imm6, rd, 0, rd, 0x13);                    // C.ADDI (C.NOP)
                case 1: return EncJ(j_imm, 1);                                 // C.JAL
                case 2: return EncI(imm6, 0, 0, rd, 0x13);                     // C.LI
                case 3:
                    if (rd == 2) {                                             // C.ADDI16SP
                        const int32_t imm = SignExt((Bit(c, 12) << 9) | (Bit(c, 6) << 4) | (Bit(c, 5) << 6) |
                                                        (((c >> 3) & 3) << 7) | (Bit(c, 2) << 5),
                                                    10);
                        return imm ? EncI(imm, 2, 0, 2, 0x13) : 0;
                    }
                    if (imm6 == 0) return 0;                                   // C.LUI
                    return (uint32_t(imm6) << 12) | rd << 7 | 0x37;
                case 4: {
                    const uint32_t f2 = (c >> 10) & 3;
                    if (f2 == 0) return Bit(c, 12) ? 0 : EncR(0, shamt, rs1p, 5, rs1p, 0x13);      // C.SRLI
                    if (f2 == 1) return Bit(c, 12) ? 0 : EncR(0x20, shamt, rs1p, 5, rs1p, 0x13);   // C.SRAI
                    if (f2 == 2) return EncI(imm6, rs1p, 7, rs1p, 0x13);                           // C.ANDI
                    if (Bit(c, 12)) return 0;                                                       // (RV64 only)
                    static const uint32_t kF3[4] = {0, 4, 6, 7}, kF7[4] = {0x20, 0, 0, 0};        // SUB XOR OR AND
                    const uint32_t k = (c >> 5) & 3;
                    return EncR(kF7[k], rdp, rs1p, kF3[k], rs1p, 0x33);
                }
                case 5: return EncJ(j_imm, 0);                                 // C.J
                case 6: return EncB(b_imm, 0, rs1p, 0);                        // C.BEQZ
                default: return EncB(b_imm, 0, rs1p, 1);                       // C.BNEZ
            }
        default:  // q == 2
            switch (f3) {
                case 0: return Bit(c, 12) ? 0 : EncR(0, shamt & 31, rd, 1, rd, 0x13);   // C.SLLI
                case 1: {                                                       // C.FLDSP
                    const uint32_t imm = (Bit(c, 12) << 5) | (((c >> 5) & 3) << 3) | (((c >> 2) & 7) << 6);
                    return EncI(int32_t(imm), 2, 3, rd, 0x07);
                }
                case 3: {                                                       // C.FLWSP
                    const uint32_t imm = (Bit(c, 12) << 5) | (((c >> 4) & 7) << 2) | (((c >> 2) & 3) << 6);
                    return EncI(int32_t(imm), 2, 2, rd, 0x07);
                }
                case 5: {                                                       // C.FSDSP
                    const uint32_t imm = (((c >> 10) & 7) << 3) | (((c >> 7) & 7) << 6);
                    return EncS(int32_t(imm), rs2, 2, 3, 0x27);
                }
                case 7: {                                                       // C.FSWSP
                    const uint32_t imm = (((c >> 9) & 15) << 2) | (((c >> 7) & 3) << 6);
                    return EncS(int32_t(imm), rs2, 2, 2, 0x27);
                }
                case 2: {                                                       // C.LWSP
                    if (!rd) return 0;
                    const uint32_t imm = (Bit(c, 12) << 5) | (((c >> 4) & 7) << 2) | (((c >> 2) & 3) << 6);
                    return EncI(int32_t(imm), 2, 2, rd, 0x03);
                }
                case 4:
                    if (!Bit(c, 12)) {
                        if (rs2 == 0) return rd ? EncI(0, rd, 0, 0, 0x67) : 0;  // C.JR
                        return EncR(0, rs2, 0, 0, rd, 0x33);                    // C.MV
                    }
                    if (rs2 == 0) return rd ? EncI(0, rd, 0, 1, 0x67) : 0x00100073;   // C.JALR / C.EBREAK
                    return EncR(0, rs2, rd, 0, rd, 0x33);                       // C.ADD
                case 6: {                                                       // C.SWSP
                    const uint32_t imm = (((c >> 9) & 15) << 2) | (((c >> 7) & 3) << 6);
                    return EncS(int32_t(imm), rs2, 2, 2, 0x23);
                }
                default: return 0;
            }
    }
}

// ============================================================================
// Traps and interrupts
// ============================================================================
void Rv32::TakeTrap(uint32_t cause, uint32_t tval, bool interrupt) {
    ++traps;
    if (interrupt) ++interrupts;
    last_trap_cause = cause | (interrupt ? 0x80000000u : 0);
    last_trap_pc = pc;
    last_trap_tval = tval;
    sleeping = false;
    reserved_ = false;
    // Delegated to supervisor mode? (Only traps that happen below machine mode.)
    const uint32_t deleg = interrupt ? mideleg_ : medeleg_;
    if (priv <= 1 && ((deleg >> cause) & 1)) {
        scause_ = last_trap_cause;
        sepc_ = pc;
        stval_ = tval;
        mstatus_ = (mstatus_ & ~(SPP | SPIE | SIE)) | (priv ? SPP : 0) | ((mstatus_ & SIE) ? SPIE : 0);
        priv = 1;
        pc = (stvec_ & ~3u) + ((interrupt && (stvec_ & 1)) ? 4 * cause : 0);
        return;
    }
    mcause_ = last_trap_cause;
    mepc_ = pc;
    mtval_ = tval;
    mstatus_ = (mstatus_ & ~(MPP | MPIE | MIE)) | (uint32_t(priv) << MPP_SHIFT) | ((mstatus_ & MIE) ? MPIE : 0);
    priv = 3;
    pc = (mtvec_ & ~3u) + ((interrupt && (mtvec_ & 1)) ? 4 * cause : 0);
}

bool Rv32::CheckInterrupts() {
    const uint32_t pending = Mip() & mie_;
    if (!pending) return false;
    sleeping = false;                             // anything pending wakes a WFI
    const uint32_t m_ints = pending & ~mideleg_, s_ints = pending & mideleg_;
    uint32_t take = 0;
    if (priv < 3 || (mstatus_ & MIE)) take = m_ints;
    if (!take && (priv < 1 || (priv == 1 && (mstatus_ & SIE)))) take = s_ints;
    if (!take) return false;
    for (uint32_t cause : {11u, 3u, 7u, 9u, 1u, 5u})   // the priority order
        if ((take >> cause) & 1) {
            TakeTrap(cause, 0, true);
            return true;
        }
    return false;
}

// ============================================================================
// Control and status registers
// ============================================================================
bool Rv32::PeekCsr(uint32_t num, uint32_t& v) const {
    return const_cast<Rv32*>(this)->CsrRead(num, v);   // (our reads have no side effects)
}

bool Rv32::CsrRead(uint32_t n, uint32_t& v) {
    // The counters: cycle and instret (user versions need mcounteren/scounteren permission).
    auto counter = [&](uint64_t value, bool high, uint32_t bit) {
        if (priv < 3 && !((mcounteren_ >> bit) & 1)) return false;
        if (priv < 1 && !((scounteren_ >> bit) & 1)) return false;
        v = high ? uint32_t(value >> 32) : uint32_t(value);
        return true;
    };
    switch (n) {
        case 0x001: if (!FpOn()) return false; v = fflags; return true;          // fflags
        case 0x002: if (!FpOn()) return false; v = frm; return true;             // frm
        case 0x003: if (!FpOn()) return false; v = (frm << 5) | fflags; return true;   // fcsr
        case 0xC00: return counter(cycles, false, 0);
        case 0xC80: return counter(cycles, true, 0);
        case 0xC02: return counter(instret, false, 2);
        case 0xC82: return counter(instret, true, 2);
        case 0xB00: v = uint32_t(cycles); return true;
        case 0xB80: v = uint32_t(cycles >> 32); return true;
        case 0xB02: v = uint32_t(instret); return true;
        case 0xB82: v = uint32_t(instret >> 32); return true;
        case 0x300: v = WithSd(mstatus_); return true;
        case 0x301: v = kMisa | bus_.ExtraMisa(); return true;
        case 0x302: v = medeleg_; return true;
        case 0x303: v = mideleg_; return true;
        case 0x304: v = mie_; return true;
        case 0x305: v = mtvec_; return true;
        case 0x306: v = mcounteren_; return true;
        case 0x310: v = 0; return true;                           // mstatush
        case 0x30A: case 0x31A: v = 0; return true;               // menvcfg(h)
        case 0x320: v = mcountinhibit_; return true;
        case 0x340: v = mscratch_; return true;
        case 0x341: v = mepc_; return true;
        case 0x342: v = mcause_; return true;
        case 0x343: v = mtval_; return true;
        case 0x344: v = Mip(); return true;
        case 0xF11: v = kMvendorid; return true;
        case 0xF12: v = 0x80000A25; return true;                  // marchid: the A25 (these two from the board)
        case 0xF13: v = 0x160; return true;                       // mimpid
        case 0xF14: case 0xF15: v = 0; return true;               // mhartid, mconfigptr
        case 0x100: v = WithSd(mstatus_ & kSstatusMask); return true;
        case 0x104: v = mie_ & mideleg_; return true;
        case 0x105: v = stvec_; return true;
        case 0x106: v = scounteren_; return true;
        case 0x10A: v = 0; return true;                           // senvcfg
        case 0x140: v = sscratch_; return true;
        case 0x141: v = sepc_; return true;
        case 0x142: v = scause_; return true;
        case 0x143: v = stval_; return true;
        case 0x144: v = Mip() & mideleg_; return true;
        case 0x180:
            if (priv == 1 && (mstatus_ & TVM)) return false;
            v = satp_;
            return true;
        case 0x7A0: v = tselect_; return true;                    // debug triggers: none
        case 0x7D0: v = mmisc_ctl_; return true;                  // Andes: bit 6, unaligned accesses
        case 0xFC2: v = 0x2007F039; return true;                  // Andes: what this core has (from the board)
        case 0x7CB: v = mcctl_addr_; return true;                 // Andes: cache commands: the address
        case 0x7CC: case 0x7CD: v = 0; return true;
        case 0x7CA: v = mcache_ctl_; return true;                 // Andes: the caches' switches (bit 0 I, 1 D)
        case 0x7A1: case 0x7A2: case 0x7A3: v = 0; return true;
        case 0x7A4: v = 1; return true;                           // tinfo: "type 0" (no triggers)
        default:
            if (n >= 0x3A0 && n <= 0x3A3) { v = pmpcfg_[n - 0x3A0]; return true; }
            if (n >= 0x3B0 && n <= 0x3BF) { v = pmpaddr_[n - 0x3B0]; return true; }
            if ((n >= 0xB03 && n <= 0xB1F) || (n >= 0xB83 && n <= 0xB9F) || (n >= 0x323 && n <= 0x33F)) {
                v = 0;                                            // performance counters: not counting
                return true;
            }
            if ((n >= 0xC03 && n <= 0xC1F) || (n >= 0xC83 && n <= 0xC9F)) return counter(0, false, n & 31);
            return false;                                         // (includes `time`: not in hardware)
    }
}

bool Rv32::CsrWrite(uint32_t n, uint32_t v) {
    switch (n) {
        case 0x001: if (!FpOn()) return false; fflags = v & 31; FpDirty(); return true;
        case 0x002: if (!FpOn()) return false; frm = v & 7; FpDirty(); return true;
        case 0x003: if (!FpOn()) return false; fflags = v & 31; frm = (v >> 5) & 7; FpDirty(); return true;
        case 0xB00: cycles = (cycles & 0xFFFFFFFF00000000ull) | v; return true;
        case 0xB80: cycles = (cycles & 0xFFFFFFFFull) | (uint64_t(v) << 32); return true;
        case 0xB02: instret = (instret & 0xFFFFFFFF00000000ull) | v; instret_written_ = true; return true;
        case 0xB82: instret = (instret & 0xFFFFFFFFull) | (uint64_t(v) << 32); instret_written_ = true; return true;
        case 0x300: {
            uint32_t nv = (mstatus_ & ~kMstatusMask) | (v & kMstatusMask);
            if (((nv & MPP) >> MPP_SHIFT) == 2) nv &= ~MPP;       // MPP 2 doesn't exist: user mode
            mstatus_ = nv;
            return true;
        }
        case 0x301: return true;                                  // misa: fixed
        case 0x302: medeleg_ = v & kDelegableExceptions; return true;
        case 0x303: mideleg_ = v & kSupervisorInts; return true;
        case 0x304: mie_ = v & kAllInts; return true;
        case 0x305: mtvec_ = v & ((v & 2) ? ~3u : ~2u); return true;   // mode 0 or 1
        case 0x306: mcounteren_ = v; return true;
        case 0x310: case 0x30A: case 0x31A: return true;
        case 0x320: mcountinhibit_ = v & 5; return true;
        case 0x340: mscratch_ = v; return true;
        case 0x341: mepc_ = v & ~1u; return true;
        case 0x342: mcause_ = v; return true;
        case 0x343: mtval_ = v; return true;
        case 0x344: mip_ = (mip_ & ~kSupervisorInts) | (v & kSupervisorInts); return true;
        case 0x100: mstatus_ = (mstatus_ & ~kSstatusMask) | (v & kSstatusMask); return true;
        case 0x104: mie_ = (mie_ & ~mideleg_) | (v & mideleg_); return true;
        case 0x105: stvec_ = v & ((v & 2) ? ~3u : ~2u); return true;
        case 0x106: scounteren_ = v; return true;
        case 0x10A: return true;
        case 0x140: sscratch_ = v; return true;
        case 0x141: sepc_ = v & ~1u; return true;
        case 0x142: scause_ = v; return true;
        case 0x143: stval_ = v; return true;
        case 0x144: mip_ = (mip_ & ~(2u & mideleg_)) | (v & 2u & mideleg_); return true;   // SSIP only
        case 0x180:
            if (priv == 1 && (mstatus_ & TVM)) return false;
            satp_ = v & 0x7FFFFFFFu;                              // Bare only, for now (no MMU yet)
            return true;
        case 0x7A0: case 0x7A1: case 0x7A2: case 0x7A3: return true;   // no triggers: writes ignored
        case 0x7D0: mmisc_ctl_ = v & 0x14E; return true;
        case 0x7CB: mcctl_addr_ = v; return true;
        case 0x7CC:                                               // ... and the command
            bus_.CacheCommand(v, mcctl_addr_);
            if (v <= 5 || (v >= 8 && v <= 13)) mcctl_addr_ += 32;  // (one line: on to the next)
            return true;
        case 0x7CD: return true;
        case 0x7CA: mcache_ctl_ = v & 0x1FF; return true;         // (kept, not acted on: our model's are always on)
        default:
            if (n >= 0x3A0 && n <= 0x3A3) { pmpcfg_[n - 0x3A0] = v; return true; }
            if (n >= 0x3B0 && n <= 0x3BF) { pmpaddr_[n - 0x3B0] = v; return true; }
            if ((n >= 0xB03 && n <= 0xB1F) || (n >= 0xB83 && n <= 0xB9F) || (n >= 0x323 && n <= 0x33F)) return true;
            return false;
    }
}

// ============================================================================
// Names
// ============================================================================
const char* Rv32::RegName(int r) {
    static const char* kNames[32] = {"zero", "ra", "sp", "gp", "tp",  "t0",  "t1", "t2", "s0", "s1", "a0",
                                     "a1",   "a2", "a3", "a4", "a5",  "a6",  "a7", "s2", "s3", "s4", "s5",
                                     "s6",   "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
    return kNames[r & 31];
}

const char* Rv32::FpRegName(int r) {
    static const char* kNames[32] = {"ft0", "ft1", "ft2",  "ft3",  "ft4", "ft5", "ft6",  "ft7",
                                     "fs0", "fs1", "fa0",  "fa1",  "fa2", "fa3", "fa4",  "fa5",
                                     "fa6", "fa7", "fs2",  "fs3",  "fs4", "fs5", "fs6",  "fs7",
                                     "fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11"};
    return kNames[r & 31];
}

const char* Rv32::CauseName(uint32_t cause) {
    if (cause & 0x80000000u) {
        switch (cause & 31) {
            case 1: return "supervisor software interrupt";
            case 3: return "machine software interrupt";
            case 5: return "supervisor timer interrupt";
            case 7: return "machine timer interrupt";
            case 9: return "supervisor external interrupt";
            case 11: return "machine external interrupt";
            default: return "interrupt";
        }
    }
    switch (cause) {
        case 0: return "instruction address misaligned";
        case 1: return "instruction access fault";
        case 2: return "illegal instruction";
        case 3: return "breakpoint";
        case 4: return "load address misaligned";
        case 5: return "load access fault";
        case 6: return "store address misaligned";
        case 7: return "store access fault";
        case 8: return "ecall from user mode";
        case 9: return "ecall from supervisor mode";
        case 11: return "ecall from machine mode";
        default: return "exception";
    }
}
