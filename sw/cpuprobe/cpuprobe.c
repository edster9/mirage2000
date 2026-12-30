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
static uint32_t ddr[16] __attribute__((aligned(64)));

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
    CSR_W(fcsr, 0);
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
