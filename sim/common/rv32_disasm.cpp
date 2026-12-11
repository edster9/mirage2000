// ============================================================================
// Mirage 2000 — RISC-V disassembler (sim/common/rv32_disasm.cpp)
// ============================================================================
#include "rv32_disasm.h"

#include <cstdarg>
#include <cstdio>

#include "rv32.h"

namespace {

std::string Fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string Fmt(const char* f, ...) {
    char buf[96];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}
const char* R(uint32_t r) { return Rv32::RegName(int(r)); }
const char* F(uint32_t r) { return Rv32::FpRegName(int(r)); }
const char* Rm(uint32_t rm) {                     // a rounding mode written into the instruction
    static const char* kRm[8] = {", rne", ", rtz", ", rdn", ", rup", ", rmm", ", rm5?", ", rm6?", ""};
    return kRm[rm & 7];
}

const char* CsrName(uint32_t n) {
    switch (n) {
        case 0xC00: return "cycle";     case 0xC01: return "time";      case 0xC02: return "instret";
        case 0xC80: return "cycleh";    case 0xC82: return "instreth";
        case 0x100: return "sstatus";   case 0x104: return "sie";       case 0x105: return "stvec";
        case 0x140: return "sscratch";  case 0x141: return "sepc";      case 0x142: return "scause";
        case 0x143: return "stval";     case 0x144: return "sip";       case 0x180: return "satp";
        case 0x300: return "mstatus";   case 0x301: return "misa";      case 0x302: return "medeleg";
        case 0x303: return "mideleg";   case 0x304: return "mie";       case 0x305: return "mtvec";
        case 0x306: return "mcounteren"; case 0x340: return "mscratch"; case 0x341: return "mepc";
        case 0x342: return "mcause";    case 0x343: return "mtval";     case 0x344: return "mip";
        case 0xB00: return "mcycle";    case 0xB02: return "minstret";  case 0xF11: return "mvendorid";
        case 0xF12: return "marchid";   case 0xF13: return "mimpid";    case 0xF14: return "mhartid";
        default: return nullptr;
    }
}

std::string Csr(uint32_t n) {
    const char* name = CsrName(n);
    return name ? name : Fmt("0x%03x", n);
}

int32_t ImmI(uint32_t i) { return int32_t(i) >> 20; }
int32_t ImmS(uint32_t i) { return ((int32_t(i) >> 25) << 5) | int32_t((i >> 7) & 0x1F); }
int32_t ImmB(uint32_t i) {
    return (int32_t(i & 0x80000000u) >> 19) | int32_t((i & 0x80) << 4) | int32_t((i >> 20) & 0x7E0) |
           int32_t((i >> 7) & 0x1E);
}
int32_t ImmJ(uint32_t i) {
    return (int32_t(i & 0x80000000u) >> 11) | int32_t(i & 0xFF000) | int32_t((i >> 9) & 0x800) |
           int32_t((i >> 20) & 0x7FE);
}

std::string Disasm32(uint32_t i, uint32_t pc) {
    const uint32_t op = i & 0x7F, rd = (i >> 7) & 31, f3 = (i >> 12) & 7, rs1 = (i >> 15) & 31, rs2 = (i >> 20) & 31,
                   f7 = i >> 25;
    switch (op) {
        case 0x37: return Fmt("lui %s, 0x%x", R(rd), i >> 12);
        case 0x17: return Fmt("auipc %s, 0x%x", R(rd), i >> 12);
        case 0x6F:
            if (rd == 0) return Fmt("j 0x%08x", pc + uint32_t(ImmJ(i)));
            if (rd == 1) return Fmt("jal 0x%08x", pc + uint32_t(ImmJ(i)));
            return Fmt("jal %s, 0x%08x", R(rd), pc + uint32_t(ImmJ(i)));
        case 0x67:
            if (rd == 0 && rs1 == 1 && ImmI(i) == 0) return "ret";
            if (rd == 0 && ImmI(i) == 0) return Fmt("jr %s", R(rs1));
            return Fmt("jalr %s, %d(%s)", R(rd), ImmI(i), R(rs1));
        case 0x63: {
            static const char* kB[8] = {"beq", "bne", "?", "?", "blt", "bge", "bltu", "bgeu"};
            const uint32_t t = pc + uint32_t(ImmB(i));
            if (rs2 == 0 && (f3 == 0 || f3 == 1)) return Fmt("%s %s, 0x%08x", f3 ? "bnez" : "beqz", R(rs1), t);
            return Fmt("%s %s, %s, 0x%08x", kB[f3], R(rs1), R(rs2), t);
        }
        case 0x03: {
            static const char* kL[8] = {"lb", "lh", "lw", "?", "lbu", "lhu", "?", "?"};
            return Fmt("%s %s, %d(%s)", kL[f3], R(rd), ImmI(i), R(rs1));
        }
        case 0x23: {
            static const char* kS[8] = {"sb", "sh", "sw", "?", "?", "?", "?", "?"};
            return Fmt("%s %s, %d(%s)", kS[f3], R(rs2), ImmS(i), R(rs1));
        }
        case 0x13: {
            const int32_t imm = ImmI(i);
            if (f3 == 0) {
                if (rd == 0 && rs1 == 0 && imm == 0) return "nop";
                if (rs1 == 0) return Fmt("li %s, %d", R(rd), imm);
                if (imm == 0) return Fmt("mv %s, %s", R(rd), R(rs1));
                return Fmt("addi %s, %s, %d", R(rd), R(rs1), imm);
            }
            if (f3 == 1) return Fmt("slli %s, %s, %u", R(rd), R(rs1), rs2);
            if (f3 == 5) return Fmt("%s %s, %s, %u", f7 ? "srai" : "srli", R(rd), R(rs1), rs2);
            static const char* kI[8] = {"addi", "slli", "slti", "sltiu", "xori", "srli", "ori", "andi"};
            if (f3 == 4 && imm == -1) return Fmt("not %s, %s", R(rd), R(rs1));
            if (f3 == 3 && imm == 1) return Fmt("seqz %s, %s", R(rd), R(rs1));
            return Fmt("%s %s, %s, %d", kI[f3], R(rd), R(rs1), imm);
        }
        case 0x33: {
            static const char* kR[8] = {"add", "sll", "slt", "sltu", "xor", "srl", "or", "and"};
            static const char* kM[8] = {"mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"};
            const char* n = f7 == 1 ? kM[f3] : (f7 == 0x20 ? (f3 == 0 ? "sub" : "sra") : kR[f3]);
            if (f7 == 0x20 && f3 == 0 && rs1 == 0) return Fmt("neg %s, %s", R(rd), R(rs2));
            if (f7 == 0 && f3 == 3 && rs1 == 0) return Fmt("snez %s, %s", R(rd), R(rs2));
            return Fmt("%s %s, %s, %s", n, R(rd), R(rs1), R(rs2));
        }
        case 0x0F: return f3 == 1 ? "fence.i" : "fence";
        case 0x2F: {
            const uint32_t f5 = i >> 27;
            if (f5 == 2) return Fmt("lr.w %s, (%s)", R(rd), R(rs1));
            if (f5 == 3) return Fmt("sc.w %s, %s, (%s)", R(rd), R(rs2), R(rs1));
            const char* n = "amo?";
            switch (f5) {
                case 0x01: n = "amoswap.w"; break; case 0x00: n = "amoadd.w"; break;
                case 0x04: n = "amoxor.w"; break;  case 0x0C: n = "amoand.w"; break;
                case 0x08: n = "amoor.w"; break;   case 0x10: n = "amomin.w"; break;
                case 0x14: n = "amomax.w"; break;  case 0x18: n = "amominu.w"; break;
                case 0x1C: n = "amomaxu.w"; break;
            }
            return Fmt("%s %s, %s, (%s)", n, R(rd), R(rs2), R(rs1));
        }
        case 0x73: {
            if (i == 0x00000073) return "ecall";
            if (i == 0x00100073) return "ebreak";
            if (i == 0x30200073) return "mret";
            if (i == 0x10200073) return "sret";
            if (i == 0x10500073) return "wfi";
            if ((i & 0xFE007FFF) == 0x12000073) return "sfence.vma";
            const uint32_t csr = i >> 20;
            static const char* kC[8] = {"?", "csrrw", "csrrs", "csrrc", "?", "csrrwi", "csrrsi", "csrrci"};
            if (f3 == 2 && rs1 == 0) return Fmt("csrr %s, %s", R(rd), Csr(csr).c_str());
            if (f3 == 1 && rd == 0) return Fmt("csrw %s, %s", Csr(csr).c_str(), R(rs1));
            if (f3 >= 5) return Fmt("%s %s, %s, %u", kC[f3], R(rd), Csr(csr).c_str(), rs1);
            return Fmt("%s %s, %s, %s", kC[f3], R(rd), Csr(csr).c_str(), R(rs1));
        }
        case 0x07: return Fmt("%s %s, %d(%s)", f3 == 3 ? "fld" : "flw", F(rd), ImmI(i), R(rs1));
        case 0x27: return Fmt("%s %s, %d(%s)", f3 == 3 ? "fsd" : "fsw", F(rs2), ImmS(i), R(rs1));
        case 0x43: case 0x47: case 0x4B: case 0x4F: {
            static const char* kOp[4] = {"fmadd", "fmsub", "fnmsub", "fnmadd"};
            return Fmt("%s.%s %s, %s, %s, %s%s", kOp[(op >> 2) & 3], (f7 & 3) ? "d" : "s", F(rd), F(rs1), F(rs2),
                       F(i >> 27), Rm(f3));
        }
        case 0x53: {
            const char* t = (f7 & 1) ? "d" : "s";
            switch (f7 & ~1u) {
                case 0x00: return Fmt("fadd.%s %s, %s, %s%s", t, F(rd), F(rs1), F(rs2), Rm(f3));
                case 0x04: return Fmt("fsub.%s %s, %s, %s%s", t, F(rd), F(rs1), F(rs2), Rm(f3));
                case 0x08: return Fmt("fmul.%s %s, %s, %s%s", t, F(rd), F(rs1), F(rs2), Rm(f3));
                case 0x0C: return Fmt("fdiv.%s %s, %s, %s%s", t, F(rd), F(rs1), F(rs2), Rm(f3));
                case 0x2C: return Fmt("fsqrt.%s %s, %s%s", t, F(rd), F(rs1), Rm(f3));
                case 0x10:
                    if (rs1 == rs2) {
                        static const char* kP[3] = {"fmv", "fneg", "fabs"};
                        if (f3 < 3) return Fmt("%s.%s %s, %s", kP[f3], t, F(rd), F(rs1));
                    }
                    return Fmt("fsgnj%s.%s %s, %s, %s", f3 == 0 ? "" : f3 == 1 ? "n" : "x", t, F(rd), F(rs1), F(rs2));
                case 0x14: return Fmt("f%s.%s %s, %s, %s", f3 ? "max" : "min", t, F(rd), F(rs1), F(rs2));
                case 0x50: {
                    static const char* kC[3] = {"fle", "flt", "feq"};
                    return Fmt("%s.%s %s, %s, %s", f3 < 3 ? kC[f3] : "f?", t, R(rd), F(rs1), F(rs2));
                }
                case 0x60: return Fmt("fcvt.w%s.%s %s, %s%s", rs2 ? "u" : "", t, R(rd), F(rs1), Rm(f3));
                case 0x68:                         // (to a double it's always exact: no rounding mode shown)
                    return Fmt("fcvt.%s.w%s %s, %s%s", t, rs2 ? "u" : "", F(rd), R(rs1), (f7 & 1) ? "" : Rm(f3));
                case 0x70:
                    if (f3 == 1) return Fmt("fclass.%s %s, %s", t, R(rd), F(rs1));
                    return Fmt("fmv.x.w %s, %s", R(rd), F(rs1));
                case 0x78: return Fmt("fmv.w.x %s, %s", F(rd), R(rs1));
                case 0x20: return Fmt("fcvt.%s.%s %s, %s%s", t, rs2 ? "d" : "s", F(rd), F(rs1), Rm(f3));
                default: break;
            }
            return Fmt(".word 0x%08x", i);
        }
        default: return Fmt(".word 0x%08x", i);
    }
}

}  // namespace

std::string DisassembleRv32(uint32_t bits, uint32_t pc, int* len) {
    if ((bits & 3) != 3) {
        *len = 2;
        const uint32_t full = Rv32::ExpandCompressed(uint16_t(bits));
        if (!full) return Fmt(".half 0x%04x", bits & 0xFFFF);
        return "c." + Disasm32(full, pc);
    }
    *len = 4;
    return Disasm32(bits, pc);
}
