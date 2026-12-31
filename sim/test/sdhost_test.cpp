// ============================================================================
// Mirage 2000 — tests of the SD card's controller (rtl/io/sdhost.v)
// (sim/test/sdhost_test.cpp; make test-sdhost)
// ============================================================================
// The controller alone, with the lab bench's virtual card on its pins and a CPU
// that reads and writes its registers, starting the card as our software does.
// Then: many blocks with one command, with one wire and four, at 25 and 37 MHz,
// with a CPU that is fast, slow, or away for a while; blocks that go wrong on the
// way, both ways; the end of the card; and finding out when to look at the wires.
// ============================================================================
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Vsdhost.h"
#include "sd_card.h"
#include "verilated.h"

enum { CMD = 0, ARG = 1, ANSWER = 2, CTRL = 6, DATA = 7, QUEUE = 8 };
enum { REPLY = 1 << 6, LONG = 1 << 7 };
enum { WIDE = 1 << 11, CLOCK = 1 << 12 };

static Vsdhost* top;
static SdCard card;
static uint64_t clocks = 0;
static int failures = 0;
static uint32_t ctrl, rca;

static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}
static void Clock() {
    const uint8_t w = card.Clock(top->sck, top->cmd_o, top->cmd_oe, top->dat_o, top->dat_oe);
    top->clk = 0; top->eval();
    top->cmd_i = w >> 4; top->dat_i = w & 15;
    top->clk = 1; top->eval();
    ++clocks;
}
static uint32_t Bus(int reg, bool we, uint32_t v) {
    for (int i = 0; i < 6; ++i) Clock();                 // the CPU's bus: never sooner than this
    top->req = 1; top->reg_sel = reg; top->we = we; top->wdata = v; top->wstrb = 15;
    Clock();
    top->req = 0;
    while (!top->ready) Clock();
    return top->rdata;
}
static uint32_t Rd(int r) { return Bus(r, false, 0); }
static void Wr(int r, uint32_t v) { Bus(r, true, v); }
static void Speed(int div, int sample, uint32_t more) { Wr(CTRL, ctrl = uint32_t(div | sample << 8) | more); }

// A command; its flags (0 = answered, and rightly)
static int Cmd(int c, uint32_t arg, int flags = REPLY) {
    Wr(ARG, arg);
    Wr(CMD, uint32_t(c | flags));
    uint32_t s;
    while ((s = Rd(CMD)) >> 31) {}
    return int(s & 3);
}
static uint32_t Value() { return Rd(ANSWER + 1) << 24 | Rd(ANSWER) >> 8; }
static bool Free() {                                     // until the card isn't busy any more
    for (int i = 0; i < 100000; ++i)
        if (!(Rd(DATA) & 4)) return true;
    return false;
}
static uint8_t Want(uint64_t block, int i) { return uint8_t(block * 37 + i * 11 + (i >> 8) * 5 + (block >> 3)); }
static uint32_t WantWord(uint64_t block, int w) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= uint32_t(Want(block, w * 4 + i)) << (8 * i);
    return v;
}

static bool Start() {
    Speed(185, 1, CLOCK);
    for (int i = 0; i < 80 * 372; ++i) Clock();
    Cmd(0, 0, 0);
    if (Cmd(8, 0x1AA) || Value() != 0x1AA) return false;
    uint32_t ocr = 0;
    for (int i = 0; i < 10 && !(ocr >> 31); ++i) {
        if (Cmd(55, 0)) return false;
        Cmd(41, 0x40FF8000u);
        ocr = Value();
    }
    if (!(ocr >> 30 & 1)) return false;
    if (Cmd(2, 0, REPLY | LONG) || Cmd(3, 0)) return false;
    rca = Value() & 0xFFFF0000u;
    if (Cmd(9, rca, REPLY | LONG)) return false;
    const uint32_t c_size = (Rd(ANSWER + 2) & 0x3F) << 16 | Rd(ANSWER + 1) >> 16;
    if ((c_size + 1) * 1024 != card.Blocks()) return false;
    return Cmd(7, rca) == 0 && Free();
}
static bool Width(bool wide) { return Cmd(55, rca) == 0 && Cmd(6, wide ? 2 : 0) == 0; }
static int HighSpeed() {                                 // CMD6: 1 = switched, 0 = it can't, -1 = trouble
    Wr(DATA, 5);
    if (Cmd(6, 0x80FFFFF1u)) return -1;
    uint32_t s, w[16];
    const uint64_t end = clocks + 200000;
    while (!((s = Rd(DATA)) >> 4 & 7) && !(s & 2) && clocks < end) {}
    if (!(s >> 4 & 7)) return -1;
    for (uint32_t& v : w) v = Rd(QUEUE);
    Wr(DATA, 0);
    return (w[4] & 15) == 1;
}

// Blocks from `first`; the CPU waits `pause` clocks before each. How many came out right.
static int Read(uint32_t first, int count, int pause, bool* error = nullptr) {
    Wr(DATA, 1);
    int good = 0;
    if (Cmd(18, first)) return -1;
    for (int b = 0; b < count; ++b) {
        for (int i = 0; i < pause; ++i) Clock();
        uint32_t s;
        const uint64_t end = clocks + 400000;
        while (!((s = Rd(DATA)) >> 4 & 7) && !(s & 2) && clocks < end) {}
        if (!(s >> 4 & 7)) break;
        bool ok = true;
        for (int w = 0; w < 128; ++w) ok &= Rd(QUEUE) == WantWord(first + b, w);
        good += ok;
    }
    if (error) *error = Rd(DATA) & 2;
    Wr(DATA, 0);
    return Cmd(12, 0) == 0 && Free() ? good : -2;
}
// Which moments to look at the wires work (8 characters, + or -)? The middle of the longest row of them.
static std::string works;
static int Calibrate(int div, uint32_t more) {
    works.clear();
    for (int s = 0; s < 8; ++s) {
        Speed(div, s, more);
        works += Read(40, 4, 0) == 4 ? '+' : '-';
        Speed(2, 5, more);                               // (whatever happened: quiet again)
        Wr(DATA, 0);
        Cmd(12, 0);
        Free();
    }
    int best = -1, longest = 0;
    for (int s = 0, run = 0; s < 8; ++s) {
        run = works[s] == '+' ? run + 1 : 0;
        if (run > longest) longest = run, best = s - run / 2;
    }
    return best;
}
// Blocks to `first` on, with the contents of block `like` on. How many it says it has written.
static bool Write(uint32_t first, int count, uint32_t like, int pause, bool* error = nullptr) {
    if (Cmd(25, first)) return false;
    Wr(DATA, 2);
    uint32_t s = 0;
    for (int b = 0; b < count && !(s & 2); ++b) {
        for (int i = 0; i < pause; ++i) Clock();
        while (((s = Rd(DATA)) >> 4 & 7) >= 4 && !(s & 2)) {}
        for (int w = 0; w < 128; ++w) Wr(QUEUE, WantWord(like + b, w));
    }
    while (!((s = Rd(DATA)) & 10)) {}
    if (error) *error = s & 2;
    Wr(DATA, 0);
    return Cmd(12, 0) == 0 && Free() && !(s & 2);
}
static bool Holds(uint32_t block, uint32_t like) {
    uint8_t d[512];
    bool ok = card.ReadBlock(block, d);
    for (int i = 0; i < 512; ++i) ok &= d[i] == Want(like, i);
    return ok;
}

int main() {
    const std::string image = "build/test/sdhost/card.img";
    std::FILE* f = std::fopen(image.c_str(), "wb");
    for (int b = 0; b < 4096; ++b)
        for (int i = 0; i < 512; ++i) std::fputc(Want(b, i), f);
    std::fclose(f);
    char buf[200];
    top = new Vsdhost;
    top->reset = 1; top->present_n = 0; top->cmd_i = 1; top->dat_i = 15;
    for (int i = 0; i < 4; ++i) Clock();
    top->reset = 0;
    std::printf("The SD card's controller\n");
    Check(Rd(DATA) >> 16 == 0x5344 && (Rd(CTRL) & 0xFF) == 185, "it says it's there (\"SD\"), its clock at 400 kHz");
    Speed(185, 1, CLOCK);
    Check(Cmd(8, 0x1AA) == 1, "an empty socket: no answer to CMD8");
    card.Insert(image);
    Check(Start(), "a card starts: CMD0, 8, ACMD41, 2, 3, 9 (its size), 7");
    Wr(ARG, 0);

    uint64_t t;
    double us;
    Speed(2, 2, CLOCK);
    t = clocks;
    Check(Read(100, 32, 0) == 32, "32 blocks with one command, one wire, 24.75 MHz");
    us = double(clocks - t) / 148.5 / 32;
    std::printf("        (%.0f us a block: %.1f MB/s)\n", us, 512 / us);
    Check(Write(3000, 5, 700, 0) && Holds(3000, 700) && Holds(3004, 704), "5 blocks written over one wire");
    Check(Width(true), "ACMD6: four wires");
    Speed(2, 2, CLOCK | WIDE);
    t = clocks;
    Check(Read(100, 64, 0) == 64, "64 blocks over four wires, 24.75 MHz");
    us = double(clocks - t) / 148.5 / 64;
    std::printf("        (%.1f us a block: %.1f MB/s)\n", us, 512 / us);
    Check(HighSpeed() == 1, "CMD6: high speed");
    const int sample = Calibrate(1, CLOCK | WIDE);
    std::snprintf(buf, sizeof buf, "37 MHz: SAMPLE 0..7 works or not: %s; we take %d", works.c_str(), sample);
    Check(sample > 0 && works.find('-') != std::string::npos, buf);
    Speed(1, sample, CLOCK | WIDE);
    t = clocks;
    Check(Read(100, 128, 0) == 128, "128 blocks over four wires, 37 MHz");
    us = double(clocks - t) / 148.5 / 128;
    std::printf("        (%.1f us a block: %.1f MB/s)\n", us, 512 / us);
    Check(Read(7, 40, 40000) == 40, "40 blocks, a CPU slower than the card (its clock stops: no room)");
    Check(Read(300, 9, 150000) == 9, "9 blocks, a CPU that is away for a millisecond each time");
    Check(Write(3100, 40, 900, 0) && Holds(3100, 900) && Holds(3139, 939) && Holds(3140, 3140), "40 blocks written, a fast CPU");
    Check(Write(3200, 9, 1000, 30000) && Holds(3200, 1000) && Holds(3208, 1008), "9 blocks written, a slow one");
    bool err = false;
    card.break_crc_after = 3;
    Check(Read(500, 8, 0, &err) == 2 && err, "the third block arrives with a wrong checksum: two blocks, then ERROR");
    card.break_crc_after = 4;
    Check(Read(500, 8, 9000, &err) == 3 && err, "a wrong one while right ones wait in the queue: those still come out");
    Check(Read(500, 8, 0, &err) == 8 && !err, "asked again, all 8 come (the error is forgotten)");
    card.refuse_write_after = 2;
    Check(!Write(3300, 5, 1100, 0, &err) && err && Holds(3300, 1100) && Holds(3301, 3301),
          "the card refuses the second block written: ERROR");
    Check(Write(3300, 5, 1100, 0, &err) && !err && Holds(3304, 1104), "written again: all 5 there");
    Check(Read(4094, 5, 0, &err) == 2 && !err, "past the card's end: its last two blocks, then nothing");
    int good = 0, tries = 200;
    std::srand(1);
    for (int i = 0; i < tries; ++i) {
        const int n = 1 + std::rand() % 12;
        const bool wide = std::rand() % 4, fast = std::rand() % 2;
        card.delay = 1 + std::rand() % 4;
        Speed(2, 5, CLOCK);                              // (commands at a speed that always works)
        good -= !Width(wide);
        const int div = fast ? 1 : 2 + std::rand() % 3;
        Speed(div, Calibrate(div, CLOCK | (wide ? WIDE : 0)), CLOCK | (wide ? WIDE : 0));
        const uint32_t at = uint32_t(std::rand() % 2900);
        const int pause = std::rand() % 20000;
        const bool read = std::rand() % 3;
        const bool ok = read ? Read(at, n, pause) == n
                             : Write(3400 + at % 600, n, at, pause) && Holds(3400 + at % 600 + n - 1, at + n - 1);
        good += ok;
        if (!ok) std::printf("        (%s %d at %u: pause %d, %s, DIVIDER %d, SAMPLE %d of %s, delay %d)\n", read ? "read" : "write",
                             n, at, pause, wide ? "four wires" : "one wire", div, int(ctrl >> 8 & 7), works.c_str(), card.delay);
    }
    std::snprintf(buf, sizeof buf, "%d of %d transfers of random length, place, wires, delay and speeds", good, tries);
    Check(good == tries, buf);
    card.delay = 3;
    Speed(185, 1, CLOCK);
    Check(Start(), "started again from the beginning (CMD0), as AROS does after the boot ROM");
    card.can_fast = false;
    Speed(2, 2, CLOCK);
    Check(HighSpeed() == 0, "a card without high speed says so");
    card.Eject();
    Check(Cmd(13, rca) == 1, "taken out: no answer");
    std::snprintf(buf, sizeof buf, "the card never saw anything it mustn't (%s)", card.fault.c_str());
    Check(card.faults == 0, buf);
    std::printf(failures ? "sdhost test: FAIL (%d)\n" : "sdhost test: PASS\n", failures);
    return failures != 0;
}
