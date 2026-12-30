// ============================================================================
// Mirage 2000 — the CPU model's floating point: F and D (sim/common/rv32_fp.cpp)
// ============================================================================
// Floating point follows IEEE 754, and so does the PC's own FPU (x86 SSE), down to
// when underflow is flagged. So the arithmetic itself runs on the PC: the rounding
// mode the instruction asks for is set first, and the five exception flags the
// PC's FPU raised are read back afterwards:
//
//   NV invalid (0 x infinity, sqrt(-1) ...)   DZ divide by zero   OF overflow
//   UF underflow (too small to be exact)      NX inexact (the result was rounded)
//
// What RISC-V does differently from x86 is done here by hand:
//   - every NaN result is THE canonical NaN (x86 passes a NaN's payload on)
//   - converting to an integer saturates (x86 returns 0x8000_0000 for everything bad)
//   - fmin/fmax prefer a number over a NaN; -0 is smaller than +0
//   - comparisons: flt/fle flag any NaN, feq only a signaling one
//   - registers are 64 bits (D); a single-precision value lives in the low half
//     with the high half all ones ("NaN-boxed"); a badly boxed one reads as NaN
// This file is compiled with -frounding-math, so the compiler keeps each
// operation where it's written, between setting the rounding mode and reading
// the flags.
// ============================================================================
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "rv32.h"

namespace {

constexpr uint32_t kIllegal = 2;
constexpr uint32_t kNaN32 = 0x7FC00000u;                 // the canonical NaNs
constexpr uint64_t kNaN64 = 0x7FF8000000000000ull;
constexpr uint64_t kBox = 0xFFFFFFFF00000000ull;         // the NaN-box around a single
constexpr uint32_t NV = 0x10, DZ = 0x08, OF = 0x04, UF = 0x02, NX = 0x01;

float F32(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
uint32_t B32(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }
double F64(uint64_t b) { double f; std::memcpy(&f, &b, 8); return f; }
uint64_t B64(double f) { uint64_t b; std::memcpy(&b, &f, 8); return b; }

bool IsNaN32(uint32_t b) { return (b & 0x7F800000u) == 0x7F800000u && (b & 0x007FFFFFu); }
bool IsSNaN32(uint32_t b) { return IsNaN32(b) && !(b & 0x00400000u); }
bool IsNaN64(uint64_t b) { return (b & 0x7FF0000000000000ull) == 0x7FF0000000000000ull && (b & 0x000FFFFFFFFFFFFFull); }
bool IsSNaN64(uint64_t b) { return IsNaN64(b) && !(b & 0x0008000000000000ull); }
uint32_t Canon32(uint32_t b) { return IsNaN32(b) ? kNaN32 : b; }
uint64_t Canon64(uint64_t b) { return IsNaN64(b) ? kNaN64 : b; }

// The PC's FPU: run `op` under RISC-V rounding mode `rm`, return the RISC-V flags.
// (rm 4, "nearest, ties away from zero", has no x86 twin: it's run as nearest-even,
// which differs only on an exact tie. No test or compiled code we know uses it.)
template <typename Op>
uint32_t HostFp(uint32_t rm, Op op) {
    static const int kModes[5] = {FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD, FE_TONEAREST};
    std::feclearexcept(FE_ALL_EXCEPT);
    std::fesetround(kModes[rm < 5 ? rm : 0]);
    op();
    const int e = std::fetestexcept(FE_ALL_EXCEPT);
    std::fesetround(FE_TONEAREST);
    return ((e & FE_INVALID) ? NV : 0) | ((e & FE_DIVBYZERO) ? DZ : 0) | ((e & FE_OVERFLOW) ? OF : 0) |
           ((e & FE_UNDERFLOW) ? UF : 0) | ((e & FE_INEXACT) ? NX : 0);
}

// fclass: one bit for what kind of number it is.
uint32_t Classify(bool neg, bool inf, bool zero, bool subnormal, bool nan, bool snan) {
    if (nan) return snan ? 1u << 8 : 1u << 9;
    if (inf) return neg ? 1u << 0 : 1u << 7;
    if (zero) return neg ? 1u << 3 : 1u << 4;
    if (subnormal) return neg ? 1u << 2 : 1u << 5;
    return neg ? 1u << 1 : 1u << 6;
}

// A float or double to a 32-bit integer, RISC-V style: round as asked, saturate
// when out of range (NV), NaN counts as "too big".
uint32_t ToInt(double x, bool is_nan, bool unsig, uint32_t rm, uint32_t& flags) {
    if (is_nan) {
        flags |= NV;
        return unsig ? 0xFFFFFFFFu : 0x7FFFFFFFu;
    }
    double r;
    if (rm == 4) {
        r = std::round(x);                                  // ties away from zero
    } else {
        static const int kModes[4] = {FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD};
        std::fesetround(kModes[rm]);
        r = std::nearbyint(x);
        std::fesetround(FE_TONEAREST);
    }
    if (unsig) {
        if (r > 4294967295.0) { flags |= NV; return 0xFFFFFFFFu; }
        if (r < 0.0) { flags |= NV; return 0; }             // (-0.0 isn't < 0: a small negative rounds to 0)
        if (r != x) flags |= NX;
        return uint32_t(r);
    }
    if (r > 2147483647.0) { flags |= NV; return 0x7FFFFFFFu; }
    if (r < -2147483648.0) { flags |= NV; return 0x80000000u; }
    if (r != x) flags |= NX;
    return uint32_t(int32_t(r));
}

}  // namespace

Rv32::Exec Rv32::ExecuteFp(uint32_t inst, Trap& trap) {
    auto illegal = [&]() {
        trap = {kIllegal, 0};
        return Exec::Trap;
    };
    if (!FpOn()) return illegal();                          // mstatus.FS = off: no FPU
    const uint32_t op = inst & 0x7F, rd = (inst >> 7) & 31, f3 = (inst >> 12) & 7, rs1 = (inst >> 15) & 31,
                   rs2 = (inst >> 20) & 31, f7 = inst >> 25;
    const uint32_t a = x[rs1];

    // A single from a register: the low half, if properly boxed (else the canonical NaN).
    auto s = [&](uint32_t r) { return (f[r] >> 32) == 0xFFFFFFFFu ? uint32_t(f[r]) : kNaN32; };
    auto put_s = [&](uint32_t bits) { f[rd] = kBox | bits; FpDirty(); return Exec::Done; };
    auto put_d = [&](uint64_t bits) { f[rd] = bits; FpDirty(); return Exec::Done; };
    // (an integer result changes no FP register: a "clean" FPU stays clean unless a flag was
    //  raised; the A25 does that, sw/cpuprobe)
    const uint32_t flags_before = fflags;
    auto put_x = [&](uint32_t v) {
        if (rd) x[rd] = v;
        if (((mstatus_ >> 13) & 3) != 2 || fflags != flags_before) FpDirty();
        return Exec::Done;
    };
    // The rounding mode: the instruction's own, or "dynamic" (7): frm's. 5, 6 (and 7 in frm): reserved.
    uint32_t rm = f3;
    if (rm == 7) rm = frm;

    // ---- Loads and stores (flw, fld, fsw, fsd) ----
    if (op == 0x07) {
        const uint32_t addr = a + uint32_t(int32_t(inst) >> 20);
        uint32_t lo = 0, hi = 0;
        if (f3 == 2) {
            const Exec e = MemLoad(addr, 4, lo, trap);
            if (e != Exec::Done) return e;
            return put_s(lo);
        }
        if (f3 != 3) return illegal();
        if ((addr & 7) && !UnalignedOk(addr)) { trap = {4 /* load misaligned */, addr}; return Exec::Trap; }
        Exec e = MemLoad(addr, 4, lo, trap);
        if (e != Exec::Done) return e;
        e = MemLoad(addr + 4, 4, hi, trap);
        if (e != Exec::Done) return e;
        return put_d(lo | (uint64_t(hi) << 32));
    }
    if (op == 0x27) {
        const uint32_t addr = a + uint32_t(((int32_t(inst) >> 25) << 5) | int32_t((inst >> 7) & 0x1F));
        if (f3 == 2) return MemStore(addr, 4, uint32_t(f[rs2]), trap);
        if (f3 != 3) return illegal();
        if ((addr & 7) && !UnalignedOk(addr)) { trap = {6 /* store misaligned */, addr}; return Exec::Trap; }
        const Exec e = MemStore(addr, 4, uint32_t(f[rs2]), trap);
        if (e != Exec::Done) return e;
        return MemStore(addr + 4, 4, uint32_t(f[rs2] >> 32), trap);
    }

    if (rm >= 5) return illegal();
    const uint32_t fmt = (inst >> 25) & 3;                  // 0 single, 1 double

    // ---- Fused multiply-add: fmadd, fmsub, fnmsub, fnmadd (one rounding at the end) ----
    if (op == 0x43 || op == 0x47 || op == 0x4B || op == 0x4F) {
        const uint32_t rs3 = inst >> 27;
        const bool neg_prod = op == 0x4B || op == 0x4F, neg_add = op == 0x47 || op == 0x4F;
        if (fmt == 0) {
            float p = F32(s(rs1)), q = F32(s(rs2)), c = F32(s(rs3));
            volatile float r;
            fflags |= HostFp(rm, [&] { r = std::fma(neg_prod ? -p : p, q, neg_add ? -c : c); });
            return put_s(Canon32(B32(r)));
        }
        if (fmt != 1) return illegal();
        double p = F64(f[rs1]), q = F64(f[rs2]), c = F64(f[rs3]);
        volatile double r;
        fflags |= HostFp(rm, [&] { r = std::fma(neg_prod ? -p : p, q, neg_add ? -c : c); });
        return put_d(Canon64(B64(r)));
    }
    if (op != 0x53) return illegal();

    if (fmt == 0) {
        // ======================= single precision =======================
        const uint32_t ab = s(rs1), bb = s(rs2);
        const float fa = F32(ab), fb = F32(bb);
        volatile float r;
        switch (f7) {
            case 0x00: fflags |= HostFp(rm, [&] { r = fa + fb; }); return put_s(Canon32(B32(r)));
            case 0x04: fflags |= HostFp(rm, [&] { r = fa - fb; }); return put_s(Canon32(B32(r)));
            case 0x08: fflags |= HostFp(rm, [&] { r = fa * fb; }); return put_s(Canon32(B32(r)));
            case 0x0C: fflags |= HostFp(rm, [&] { r = fa / fb; }); return put_s(Canon32(B32(r)));
            case 0x2C:
                if (rs2) return illegal();
                fflags |= HostFp(rm, [&] { r = std::sqrt(fa); });
                return put_s(Canon32(B32(r)));
            case 0x10: {                                    // fsgnj, fsgnjn, fsgnjx: sign games
                const uint32_t sign = f3 == 0 ? (bb & 0x80000000u) : f3 == 1 ? (~bb & 0x80000000u)
                                    : f3 == 2 ? ((ab ^ bb) & 0x80000000u) : 0xFFFFFFFFu;
                if (sign == 0xFFFFFFFFu) return illegal();
                return put_s((ab & 0x7FFFFFFFu) | sign);
            }
            case 0x14: {                                    // fmin, fmax
                if (f3 > 1) return illegal();
                if (IsSNaN32(ab) || IsSNaN32(bb)) fflags |= NV;
                uint32_t res;
                if (IsNaN32(ab) && IsNaN32(bb)) res = kNaN32;
                else if (IsNaN32(ab)) res = bb;
                else if (IsNaN32(bb)) res = ab;
                else if (fa == fb) res = f3 == 0 ? (ab | bb) : (ab & bb);   // (only +0/-0 differ)
                else res = (f3 == 0) == (fa < fb) ? ab : bb;
                FpDirty();
                return put_s(res);
            }
            case 0x50: {                                    // fle, flt, feq
                const bool nan = IsNaN32(ab) || IsNaN32(bb);
                if (f3 == 2) {
                    if (IsSNaN32(ab) || IsSNaN32(bb)) fflags |= NV;
                    return put_x(!nan && fa == fb);
                }
                if (f3 > 1) return illegal();
                if (nan) { fflags |= NV; return put_x(0); }
                return put_x(f3 == 1 ? fa < fb : fa <= fb);
            }
            case 0x60: {                                    // fcvt.w.s, fcvt.wu.s
                if (rs2 > 1) return illegal();
                uint32_t fl = 0;
                const uint32_t v = ToInt(double(fa), IsNaN32(ab), rs2 == 1, rm, fl);
                fflags |= fl;
                return put_x(v);
            }
            case 0x68:                                      // fcvt.s.w, fcvt.s.wu
                if (rs2 > 1) return illegal();
                fflags |= HostFp(rm, [&] { r = rs2 ? float(a) : float(int32_t(a)); });
                return put_s(B32(r));
            case 0x70:
                if (rs2) return illegal();
                if (f3 == 0) { if (rd) x[rd] = uint32_t(f[rs1]); return Exec::Done; }   // fmv.x.w: the raw bits
                if (f3 == 1)                                // fclass.s
                    return put_x(Classify(ab >> 31, (ab & 0x7FFFFFFFu) == 0x7F800000u, (ab & 0x7FFFFFFFu) == 0,
                                          (ab & 0x7F800000u) == 0 && (ab & 0x007FFFFFu), IsNaN32(ab), IsSNaN32(ab)));
                return illegal();
            case 0x78:                                      // fmv.w.x
                if (rs2 || f3) return illegal();
                return put_s(a);
            case 0x20: {                                    // fcvt.s.d
                if (rs2 != 1) return illegal();
                const double d = F64(f[rs1]);
                fflags |= HostFp(rm, [&] { r = float(d); });
                return put_s(Canon32(B32(r)));
            }
            default: return illegal();
        }
    }
    if (fmt != 1) return illegal();

    // ======================= double precision =======================
    const uint64_t ab = f[rs1], bb = f[rs2];
    const double fa = F64(ab), fb = F64(bb);
    volatile double r;
    switch (f7) {
        case 0x01: fflags |= HostFp(rm, [&] { r = fa + fb; }); return put_d(Canon64(B64(r)));
        case 0x05: fflags |= HostFp(rm, [&] { r = fa - fb; }); return put_d(Canon64(B64(r)));
        case 0x09: fflags |= HostFp(rm, [&] { r = fa * fb; }); return put_d(Canon64(B64(r)));
        case 0x0D: fflags |= HostFp(rm, [&] { r = fa / fb; }); return put_d(Canon64(B64(r)));
        case 0x2D:
            if (rs2) return illegal();
            fflags |= HostFp(rm, [&] { r = std::sqrt(fa); });
            return put_d(Canon64(B64(r)));
        case 0x11: {
            constexpr uint64_t S = 1ull << 63;
            uint64_t sign;
            if (f3 == 0) sign = bb & S;
            else if (f3 == 1) sign = ~bb & S;
            else if (f3 == 2) sign = (ab ^ bb) & S;
            else return illegal();
            return put_d((ab & ~S) | sign);
        }
        case 0x15: {
            if (f3 > 1) return illegal();
            if (IsSNaN64(ab) || IsSNaN64(bb)) fflags |= NV;
            uint64_t res;
            if (IsNaN64(ab) && IsNaN64(bb)) res = kNaN64;
            else if (IsNaN64(ab)) res = bb;
            else if (IsNaN64(bb)) res = ab;
            else if (fa == fb) res = f3 == 0 ? (ab | bb) : (ab & bb);
            else res = (f3 == 0) == (fa < fb) ? ab : bb;
            return put_d(res);
        }
        case 0x51: {
            const bool nan = IsNaN64(ab) || IsNaN64(bb);
            if (f3 == 2) {
                if (IsSNaN64(ab) || IsSNaN64(bb)) fflags |= NV;
                return put_x(!nan && fa == fb);
            }
            if (f3 > 1) return illegal();
            if (nan) { fflags |= NV; return put_x(0); }
            return put_x(f3 == 1 ? fa < fb : fa <= fb);
        }
        case 0x61: {                                        // fcvt.w.d, fcvt.wu.d
            if (rs2 > 1) return illegal();
            uint32_t fl = 0;
            const uint32_t v = ToInt(fa, IsNaN64(ab), rs2 == 1, rm, fl);
            fflags |= fl;
            return put_x(v);
        }
        case 0x69:                                          // fcvt.d.w, fcvt.d.wu (always exact)
            if (rs2 > 1) return illegal();
            return put_d(B64(rs2 ? double(a) : double(int32_t(a))));
        case 0x71: {
            if (rs2 || f3 != 1) return illegal();           // fclass.d (RV32 has no fmv.x.d)
            const uint64_t mag = ab & 0x7FFFFFFFFFFFFFFFull;
            return put_x(Classify(ab >> 63, mag == 0x7FF0000000000000ull, mag == 0,
                                  (ab & 0x7FF0000000000000ull) == 0 && (ab & 0x000FFFFFFFFFFFFFull), IsNaN64(ab),
                                  IsSNaN64(ab)));
        }
        case 0x21: {                                        // fcvt.d.s
            if (rs2 != 0) return illegal();
            const float sv = F32(s(rs1));
            fflags |= HostFp(rm, [&] { r = double(sv); });
            return put_d(Canon64(B64(r)));
        }
        default: return illegal();
    }
}
