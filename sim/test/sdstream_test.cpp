// ============================================================================
// Mirage 2000 — tests of the SD card's block collector (rtl/io/spi.v, BLOCKS = 1)
// (sim/test/sdstream_test.cpp; make test-sdstream)
// ============================================================================
// The controller alone, with the lab bench's virtual card on its pins and a CPU
// that reads and writes its registers: many blocks with one CMD18, a CPU that is
// fast, slow, or away for a while, a block that arrives wrong, the end of the
// card, stopping in the middle, and the old way (a byte at a time) afterwards.
// ============================================================================
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Vspi.h"
#include "sd_card.h"
#include "verilated.h"

static Vspi* top;
static SdCard card;
static uint64_t clocks = 0;
static int failures = 0;

static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}
static void Clock() {
    top->miso = card.Clock(top->cs_n, top->sck, top->mosi);
    top->clk = 0; top->eval();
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
static uint8_t Xfer(uint8_t b) {
    Wr(0, b);
    uint32_t d;
    while ((d = Rd(0)) >> 31) {}
    return uint8_t(d);
}
static uint8_t Cmd(uint8_t c, uint32_t arg) {
    Xfer(0xFF); Xfer(uint8_t(0x40 | c));
    Xfer(uint8_t(arg >> 24)); Xfer(uint8_t(arg >> 16)); Xfer(uint8_t(arg >> 8)); Xfer(uint8_t(arg)); Xfer(1);
    if (c == 12) Xfer(0xFF);                             // the stuff byte
    uint8_t r = 0xFF;
    for (int i = 0; i < 16 && (r & 0x80); ++i) r = Xfer(0xFF);
    return r;
}
static bool Stop() {
    Wr(3, 0);
    while (Rd(0) >> 31) {}
    const uint8_t r = Cmd(12, 0);
    int i = 0;
    while (Xfer(0xFF) != 0xFF && ++i < 100) {}
    return r == 0 && i < 100;
}
static uint8_t Want(uint64_t block, int i) { return uint8_t(block * 37 + i * 11 + (i >> 8) * 5 + (block >> 3)); }

// Blocks from `first`; the CPU waits `pause` clocks before each. How many came out right.
static int Stream(uint32_t first, int count, int pause, bool* error = nullptr) {
    if (Cmd(18, first) != 0) return -1;
    Wr(3, 1);
    int good = 0;
    bool failed = false;
    for (int b = 0; b < count && !failed; ++b) {
        for (int i = 0; i < pause; ++i) Clock();
        uint32_t s;
        uint64_t end = clocks + 200000;
        while (!((s = Rd(3)) >> 4 & 7) && !(s & 2) && clocks < end) {}
        if (!(s >> 4 & 7)) { failed = true; break; }
        bool ok = true;
        for (int w = 0; w < 128; ++w) {
            const uint32_t v = Rd(4);
            for (int i = 0; i < 4; ++i) ok &= uint8_t(v >> (8 * i)) == Want(first + b, w * 4 + i);
        }
        good += ok;
    }
    if (error) *error = Rd(3) & 2;
    return Stop() ? good : -2;
}

int main() {
    const std::string image = "build/test/sdstream/card.img";
    std::FILE* f = std::fopen(image.c_str(), "wb");
    for (int b = 0; b < 2048; ++b)
        for (int i = 0; i < 512; ++i) std::fputc(Want(b, i), f);
    std::fclose(f);
    top = new Vspi;
    card.Insert(image);
    top->reset = 1; top->present_n = 0;
    for (int i = 0; i < 4; ++i) Clock();
    top->reset = 0;
    std::printf("The SD card's block collector\n");
    Wr(1, 1);
    Wr(2, 2);
    Check(Cmd(0, 0) == 1, "the card answers CMD0");
    for (int i = 0; i < 5; ++i) { Cmd(55, 0); Cmd(41, 0x40000000); }

    uint64_t t = clocks;
    Check(Stream(100, 64, 0) == 64, "64 blocks with one command, a fast CPU");
    const double us = double(clocks - t) / 148.5 / 64;
    std::printf("        (%.0f us a block: %.2f MB/s)\n", us, 512 / us);
    Check(us < 185, "nearly as fast as the wire (165 us a block at 24.75 MHz)");
    Check(Stream(7, 40, 40000) == 40, "40 blocks, a CPU slower than the card (it has to wait: no room)");
    Check(Stream(300, 9, 150000) == 9, "9 blocks, a CPU that is away for a millisecond each time");
    int good = 0, tries = 60;
    std::srand(1);
    for (int i = 0; i < tries; ++i) {
        const int n = 1 + std::rand() % 12;
        Wr(2, std::rand() % 4);
        good += Stream(uint32_t(std::rand() % 2000), n, std::rand() % 50000) == n;
    }
    Check(good == tries, "60 reads of random length, place, card speed and CPU speed");
    Wr(2, 2);
    bool err = false;
    card.break_crc_after = 3;
    Check(Stream(500, 8, 0, &err) == 2 && err, "the third block arrives with a wrong checksum: two blocks, then ERROR");
    Check(Stream(500, 8, 0, &err) == 8 && !err, "asked again, all 8 come (the error is forgotten)");
    Check(Stream(2046, 5, 0, &err) == 2 && err, "past the card's end: its last two blocks, then ERROR");
    bool ok = Cmd(17, 1234) == 0;
    uint8_t b = 0xFF;
    for (int i = 0; i < 20 && b == 0xFF; ++i) b = Xfer(0xFF);
    ok &= b == 0xFE;
    for (int i = 0; i < 512; ++i) ok &= Xfer(0xFF) == Want(1234, i);
    Xfer(0xFF); Xfer(0xFF);
    Check(ok, "and a byte at a time still works (CMD17)");
    std::printf(failures ? "sdstream test: FAIL (%d)\n" : "sdstream test: PASS\n", failures);
    return failures != 0;
}
