// ============================================================================
// Mirage 2000 — cpuprobe: ask the real CPU (sw/cpuprobe/cpuprobe.c)
// ============================================================================
// Our CPU model (sim/common/rv32.cpp) is ours: where it's kinder than the A25 on
// the board, software passes every test on the PC and crashes on the board. This
// tiny "Kickstart" tries such things one by one and prints what the CPU does, on
// the serial port. It runs on the board and in the simulator (make test-cpuprobe),
// and the two should print the same.
//   make build/sw/cpuprobe.kick; sw/tools/sendkick.py build/sw/cpuprobe.kick 10
// ============================================================================
#include <stdint.h>
#include "mirage2000.h"

static void putch(char c) { while (!(UART_STATUS & UART_TX_READY)) {} UART_DATA = (uint8_t)c; }
static void puts_(const char *s) { for (; *s; s++) { if (*s == '\n') putch('\r'); putch(*s); } }
static void hex(uint32_t v) { for (int i = 28; i >= 0; i -= 4) putch("0123456789abcdef"[(v >> i) & 15]); }
static void show(const char *name, uint32_t v) { puts_(name); hex(v); puts_("\n"); }

// ---- Traps: note the cause and step over the instruction -----------------------
volatile uint32_t trap_cause, trap_tval, trap_count;
__attribute__((naked, aligned(4))) void trap_entry(void) {
    __asm__ volatile(
        "addi sp, sp, -16\n sw t0, 0(sp)\n sw t1, 4(sp)\n sw t2, 8(sp)\n"
        "csrr t0, mcause\n la t1, trap_cause\n sw t0, 0(t1)\n"
        "csrr t0, mtval\n  la t1, trap_tval\n  sw t0, 0(t1)\n"
        "la t1, trap_count\n lw t0, 0(t1)\n addi t0, t0, 1\n sw t0, 0(t1)\n"
        "csrr t0, mepc\n lhu t1, 0(t0)\n andi t1, t1, 3\n li t2, 3\n addi t0, t0, 2\n"
        "bne t1, t2, 1f\n addi t0, t0, 2\n 1: csrw mepc, t0\n"
        "lw t0, 0(sp)\n lw t1, 4(sp)\n lw t2, 8(sp)\n addi sp, sp, 16\n mret\n");
}
#define CSR_R(n)    ({ uint32_t v_; __asm__ volatile("csrr %0, " #n : "=r"(v_)); v_; })
#define CSR_W(n, v) __asm__ volatile("csrw " #n ", %0" :: "r"((uint32_t)(v)))
#define CSR_S(n, v) __asm__ volatile("csrs " #n ", %0" :: "r"((uint32_t)(v)))
#define CSR_C(n, v) __asm__ volatile("csrc " #n ", %0" :: "r"((uint32_t)(v)))

static void result(const char *name) {        // "ok", or which exception
    puts_(name);
    if (!trap_count) puts_("ok");
    else { puts_("TRAP cause "); hex(trap_cause); puts_(" tval "); hex(trap_tval); }
    trap_count = 0;
}

// ---- Unaligned loads and stores ---------------------------------------------------
static void unaligned(const char *where, volatile uint8_t *m) {
    for (int off = 1; off <= 3; off++) {
        uint32_t v;
        puts_(where); puts_(" +"); putch((char)('0' + off));
        for (int i = 0; i < 12; i++) m[i] = (uint8_t)(0x10 + i);
        v = 0; __asm__ volatile("lw %0, 0(%1)" : "+r"(v) : "r"(m + off));  result("  lw "); putch(' '); hex(v);
        v = 0; __asm__ volatile("lhu %0, 0(%1)" : "+r"(v) : "r"(m + off)); result("  lhu "); putch(' '); hex(v);
        __asm__ volatile("sw %0, 0(%1)" :: "r"(0xA1B2C3D4u), "r"(m + off) : "memory"); result("  sw ");
        putch(' '); for (int i = 0; i < 8; i++) { putch("0123456789abcdef"[m[i] >> 4]); putch("0123456789abcdef"[m[i] & 15]); }
        __asm__ volatile("sh %0, 0(%1)" :: "r"(0x5566u), "r"(m + off) : "memory"); result("  sh ");
        putch(' '); for (int i = 0; i < 8; i++) { putch("0123456789abcdef"[m[i] >> 4]); putch("0123456789abcdef"[m[i] & 15]); }
        puts_("\n");
    }
}
static void unaligned_double(const char *where, volatile uint32_t *m) {
    double d = 1.5; volatile uint32_t *p = m + 1;
    puts_(where);
    __asm__ volatile("fsd %0, 0(%1)" :: "f"(d), "r"(p) : "memory"); result(" fsd +4 ");
    __asm__ volatile("fld %0, 0(%1)" : "+f"(d) : "r"(p));           result("  fld +4 ");
    puts_(d == 1.5 && m[2] == 0x3FF80000u ? "  right\n" : "  WRONG\n");
}

static uint32_t fs(void) { return (CSR_R(mstatus) >> 13) & 3; }
static void fs_set(uint32_t v) { CSR_C(mstatus, 3u << 13); CSR_S(mstatus, v << 13); }
static uint32_t *const ddr = (uint32_t *)0x07900000u;       // (a fixed address: it's in the answers)

void kickstart_main(uint32_t source) {
    (void)source;
    CSR_W(mtvec, (uint32_t)trap_entry);
    puts_("\n=== cpuprobe ===\n");
    show("misa      ", CSR_R(misa));      show("mstatus   ", CSR_R(mstatus));
    show("marchid   ", CSR_R(marchid));   show("mimpid    ", CSR_R(mimpid));
    show("mcache_ctl", CSR_R(0x7CA));     show("mmisc_ctl ", CSR_R(0x7D0));
    show("mmsc_cfg  ", CSR_R(0xFC2));     trap_count = 0;

    puts_("-- floating point: every rounding mode (frm), then what marks the FPU \"dirty\"\n");
    for (uint32_t rm = 0; rm < 8; rm++) {
        double a = 3.25, b = 1.1, r; int32_t n;
        puts_("frm "); putch((char)('0' + rm)); CSR_W(frm, rm);
        __asm__ volatile("fadd.d %0, %1, %2" : "=f"(r) : "f"(a), "f"(b));  result("  add ");
        __asm__ volatile("fmul.d %0, %1, %2" : "=f"(r) : "f"(a), "f"(b));  result("  mul ");
        __asm__ volatile("fdiv.d %0, %1, %2" : "=f"(r) : "f"(a), "f"(b));  result("  div ");
        __asm__ volatile("fcvt.w.d %0, %1, rtz" : "=r"(n) : "f"(a));       result("  cvt,rtz ");
        puts_("\n");
    }
    // The flags (fflags) and the rounding mode (frm) share one register, fcsr: does touching one
    // leave the other alone? (The sequences of AROS's lrint().) Each line: fcsr after the step.
    puts_("-- fcsr, step by step\n");
    for (uint32_t start = 0; start < 0x90; start += 0x24) {
        double big = 1e30, x = 2.5; int32_t n; uint32_t v;
#define STEP(name, ...) do { __VA_ARGS__; v = CSR_R(fcsr); puts_(name); hex(v); } while (0)
        STEP("csrw fcsr ", CSR_W(fcsr, start));
        STEP(" csrw fflags,0 ", CSR_W(fflags, 0));
        STEP(" cvt big ", __asm__ volatile("fcvt.w.d %0, %1, rtz" : "=r"(n) : "f"(big)));
        STEP(" cvt 2.5 ", __asm__ volatile("fcvt.w.d %0, %1, rtz" : "=r"(n) : "f"(x)));
        STEP(" csrc fflags,1 ", CSR_C(fflags, 1));
        STEP(" csrs fflags,10 ", CSR_S(fflags, 0x10));
        STEP(" csrs fflags,1f ", CSR_S(fflags, 0x1F));
        STEP(" csrc fflags,1f ", CSR_C(fflags, 0x1F));
        STEP(" csrs fflags,0 ", __asm__ volatile("csrrs x0, fflags, %0" :: "r"(0)));
        STEP(" csrs frm,1 ", CSR_S(frm, 1));
        STEP(" csrw frm,2 ", CSR_W(frm, 2));
        puts_("\n");
        // lrint() itself, without anything in between
        uint32_t t;
        CSR_W(fcsr, start);
        __asm__ volatile("frcsr %1\n fsflags zero\n fcvt.w.d %0, %3, rtz\n frcsr %2\n andi %2, %2, 16\n beqz %2, 1f\n"
                         "li %2, 1\n csrc fflags, %2\n 1: frcsr %2\n fscsr %1\n andi %2, %2, 31\n csrs fflags, %2\n"
                         : "=&r"(n), "=&r"(v), "=&r"(t) : "f"(x));
        show("lrint's steps in a row: fcsr ", CSR_R(fcsr));
    }
    trap_count = 0;
    CSR_W(fcsr, 0); trap_count = 0;
    { double a = 3.25, b = 1.1; volatile double m = 2.0;
#define DIRTY(name, ...) do { for (uint32_t s_ = 1; s_ <= 2; s_++) { fs_set(s_); __VA_ARGS__; uint32_t f_ = fs(); \
        puts_(s_ == 1 ? name : "  "); putch((char)('0' + s_)); puts_(" -> "); putch((char)('0' + f_)); } puts_("\n"); } while (0)
      puts_("mstatus.FS (1 initial, 2 clean, 3 dirty) before -> after\n");
      DIRTY("fmul.d       ", __asm__ volatile("fmul.d %0, %0, %1" : "+f"(a) : "f"(b)));
      DIRTY("fld          ", __asm__ volatile("fld %0, 0(%1)" : "=f"(a) : "r"(&m)));
      DIRTY("fsd          ", __asm__ volatile("fsd %0, 0(%1)" :: "f"(a), "r"(&m) : "memory"));
      DIRTY("flt.d        ", { int t; __asm__ volatile("flt.d %0, %1, %2" : "=r"(t) : "f"(a), "f"(b)); });
      DIRTY("csrw fcsr    ", CSR_W(fcsr, 0));
      DIRTY("csrw frm     ", CSR_W(frm, 0));
    }
    trap_count = 0; fs_set(1);

    volatile uint8_t *chip = (volatile uint8_t *)0xE9F00000u;
    for (int on = 0; on < 2; on++) {
        if (on) CSR_S(0x7D0, 1u << 6); else CSR_C(0x7D0, 1u << 6);
        show(on ? "-- unaligned, the switch ON: mmisc_ctl " : "-- unaligned, the switch OFF: mmisc_ctl ", CSR_R(0x7D0));
        unaligned("DDR3", (volatile uint8_t *)ddr);
        unaligned("chip", chip);
        unaligned_double("DDR3", (volatile uint32_t *)ddr);
        unaligned_double("chip", (volatile uint32_t *)chip);
    }
    // AROS's task switch loads the FPU's 32 registers and fcsr from memory. On the board fcsr came
    // back as the low byte of the ADDRESS (board day 2), so here is that very sequence and its
    // relatives. The area's address ends in a0; its fcsr word holds 41. Right: 41 every time.
    puts_("-- a fault of the A25 (our model has none; right: 41, or 01 for the flags): in the cache, then not\n");
    { static uint8_t room[1024] __attribute__((aligned(256)));
      static volatile uint32_t sweep[32768];                       // 128 KB: reading it empties the cache
      uint8_t *area = room + 0xA0; uint32_t o, o2;
      *(volatile uint32_t *)(area + 256) = 0x41;
#define F1(op, n, off) op " f" #n ", " #off "(%2)\n"
#define FLDS F1("fld",0,0) F1("fld",1,8) F1("fld",2,16) F1("fld",3,24) F1("fld",4,32) F1("fld",5,40) F1("fld",6,48) F1("fld",7,56) \
             F1("fld",8,64) F1("fld",9,72) F1("fld",10,80) F1("fld",11,88) F1("fld",12,96) F1("fld",13,104) F1("fld",14,112) F1("fld",15,120)
#define FCLOB "f0","f1","f2","f3","f4","f5","f6","f7","f8","f9","f10","f11","f12","f13","f14","f15"
#define SEQ(name, code) do { puts_(name); for (int cold_ = 0; cold_ < 2; cold_++) for (int k_ = 0; k_ < 3; k_++) { \
        volatile uint32_t slot = (uint32_t)area; \
        if (cold_) { for (int i_ = 0; i_ < 32768; i_ += 4) (void)sweep[i_]; } else (void)*(volatile uint32_t *)(area + 256); \
        CSR_W(fcsr, 0); \
        __asm__ volatile(code "frcsr %0\n nop\n nop\n nop\n nop\n frcsr %1\n" : "=&r"(o), "=&r"(o2) : "r"(area), "r"(&slot) : "t1", "t2", FCLOB, "memory"); \
        puts_(k_ ? " " : cold_ ? "  | " : " "); hex(o); if (o2 != o) { puts_("/"); hex(o2); } } puts_("\n"); } while (0)
      SEQ("as in the kernel            ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fscsr t1\n" FLDS);
      SEQ("no fld after                ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fscsr t1\n");
      SEQ("one fld after               ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fscsr t1\n fld f0, 0(%2)\n");
      SEQ("a nop before fscsr          ", "lw t1, 0(%3)\n lw t1, 256(t1)\n nop\n fscsr t1\n" FLDS);
      SEQ("a nop after fscsr           ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fscsr t1\n nop\n" FLDS);
      SEQ("the value used before fscsr ", "lw t1, 0(%3)\n lw t1, 256(t1)\n mv t1, t1\n fscsr t1\n" FLDS);
      SEQ("fscsr after the flds        ", "lw t1, 0(%3)\n lw t1, 256(t1)\n" FLDS "fscsr t1\n");
      SEQ("through another register    ", "lw t1, 0(%3)\n lw t2, 256(t1)\n fscsr t2\n" FLDS);
      SEQ("the address made by an add  ", "mv t1, %2\n lw t1, 256(t1)\n fscsr t1\n" FLDS);
      SEQ("frm alone                   ", "lw t1, 0(%3)\n lw t1, 256(t1)\n srli t2, t1, 5\n fsrm t2\n" FLDS);
      SEQ("mv to another, then fscsr   ", "lw t1, 0(%3)\n lw t1, 256(t1)\n mv t2, t1\n fscsr t2\n" FLDS);
      SEQ("fsflags                     ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fsflags t1\n");
      SEQ("csrs fflags                 ", "lw t1, 0(%3)\n lw t1, 256(t1)\n csrs fflags, t1\n");
      // The same into an FP register: how compiled code turns an int from memory into a double.
#define SEQF(name, code) do { puts_(name); for (int cold_ = 0; cold_ < 2; cold_++) for (int k_ = 0; k_ < 3; k_++) { \
        volatile uint32_t slot = (uint32_t)area; \
        if (cold_) { for (int i_ = 0; i_ < 32768; i_ += 4) (void)sweep[i_]; } else (void)*(volatile uint32_t *)(area + 256); \
        __asm__ volatile("li t2, 0\n" code : "=&r"(o) : "r"(area), "r"(area), "r"(&slot) : "t1", "t2", FCLOB, "memory"); \
        puts_(k_ ? " " : cold_ ? "  | " : " "); hex(o); } puts_("\n"); } while (0)
      SEQF("fcvt.d.w                    ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fcvt.d.w f0, t1\n fcvt.w.d %0, f0, rtz\n");
      SEQF("fcvt.d.wu                   ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fcvt.d.wu f0, t1\n fcvt.w.d %0, f0, rtz\n");
      SEQF("fcvt.s.w                    ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fcvt.s.w f0, t1\n fcvt.w.s %0, f0, rtz\n");
      SEQF("fmv.w.x                     ", "lw t1, 0(%3)\n lw t1, 256(t1)\n fmv.w.x f0, t1\n nop\n nop\n fmv.x.w %0, f0\n");
      SEQF("flw through a loaded address", "lw t1, 0(%3)\n flw f0, 256(t1)\n nop\n nop\n fmv.x.w %0, f0\n");
      SEQF("lw, then mul                ", "lw t1, 0(%3)\n lw t1, 256(t1)\n li t2, 1\n mul %0, t1, t2\n");
      SEQF("lw, then csrw mscratch      ", "lw t1, 0(%3)\n lw t1, 256(t1)\n csrw mscratch, t1\n nop\n nop\n csrr %0, mscratch\n");
      SEQF("lw, then sw                 ", "lw t1, 0(%3)\n lw t1, 256(t1)\n sw t1, 260(%2)\n lw %0, 260(%2)\n");
    }
    CSR_W(fcsr, 0); trap_count = 0;
    // Atomics last: one that never finishes stops everything here (the serial line shows which).
    puts_("-- atomics\nDDR3, line in the cache: "); ddr[8] = 5;
    { uint32_t o; __asm__ volatile("amoadd.w %0, %1, (%2)" : "=r"(o) : "r"(2), "r"(&ddr[8]) : "memory"); result(""); show(" value ", ddr[8]);
      volatile uint32_t *far = (volatile uint32_t *)0x03000000u;       // (never touched: not in the cache)
      puts_("DDR3, line not in the cache, amoadd: ");
      __asm__ volatile("amoadd.w %0, %1, (%2)" : "=r"(o) : "r"(2), "r"(far) : "memory"); result(""); puts_("\n");
      puts_("DDR3, line not in the cache, amoswap.aq: ");
      __asm__ volatile("amoswap.w.aq %0, %1, (%2)" : "=r"(o) : "r"(2), "r"(far + 1024) : "memory"); result(""); puts_("\n");
      puts_("DDR3, line not in the cache, lr/sc: ");
      __asm__ volatile("lr.w %0, (%1)\n sc.w %0, %2, (%1)" : "=&r"(o) : "r"(far + 2048), "r"(1) : "memory"); result(""); show(" sc says ", o);
    }
    puts_("=== end ===\n");
    for (;;) __asm__ volatile("wfi");
}
