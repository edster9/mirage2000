// ============================================================================
// Mirage 2000 — make test-bus (sim/test/bus_test.cpp)
// ============================================================================
// Our side of the CPU's AHB port, tested through the pins with no CPU at all:
// this test is the AHB master, written separately from the A25 model's (a25.cpp),
// so the two can't share a misunderstanding of the protocol. It checks:
//   - the address decoder: system controller, serial port, nothing; the boot ROM on its own port
//   - the system controller's registers (ID, BUILD, CLOCK, SWITCHES, LEDS)
//   - byte, halfword and word writes landing in the right byte lanes (SCRATCH)
//   - an address with no chip: answered, reads 0 (the CPU never hangs)
//   - the SPI controller (the SD card's), with this test as the SPI device on
//     its pins: mode 0, a byte each way, the clock divider, card detect
//   - how many clocks a transfer takes
//   - 2,000 random transfers against a model of the registers
// ============================================================================
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string>

#include "Vsystem_top.h"
#include "verilated.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}

static VerilatedContext* g_ctx;
static Vsystem_top* g_top;

static void Tick() {
    g_top->clk = 0;
    g_top->eval();
    g_top->clk = 1;
    g_top->eval();
}

// One AHB transfer, as the A25 would make it. Returns the read data (the whole
// word, all lanes); *clocks = edges from the address phase to the end.
static uint32_t Transfer(bool write, uint32_t addr, int size, uint32_t wdata, int* clocks = nullptr) {
    // The address phase: taken at the next edge.
    g_top->ahb_hsel = 1;
    g_top->ahb_htrans = 2;                         // NONSEQ
    g_top->ahb_haddr = addr;
    g_top->ahb_hwrite = write;
    g_top->ahb_hsize = size == 1 ? 0 : size == 2 ? 1 : 2;
    g_top->ahb_hready = 1;
    Tick();
    // The data phase: HWDATA now; the transfer ends at the first edge with HREADYOUT high.
    g_top->ahb_hsel = 0;
    g_top->ahb_htrans = 0;
    g_top->ahb_hwdata = wdata << (8 * (addr & 3));
    int n = 1;
    for (;;) {
        g_top->ahb_hready = g_top->ahb_hreadyout;
        if (g_top->ahb_hreadyout) {
            const uint32_t r = g_top->ahb_hrdata;
            Tick();
            if (clocks) *clocks = n + 1;
            return r;
        }
        Tick();
        if (++n > 1000) {
            std::printf("  FAIL  transfer at 0x%08x never ended\n", addr);
            std::exit(1);
        }
    }
}
// A read on the ROM port (the AE350's ROM_H* bus, for 0x8000_0000 .. 0x8FFF_FFFF: no select,
// no writes): the boot ROM's own door since Day 5.
static uint32_t RomRead(uint32_t addr) {
    g_top->rom_haddr = addr;
    g_top->rom_htrans = 2;
    Tick();
    g_top->rom_htrans = 0;
    for (int n = 0; n < 1000; ++n) {
        if (g_top->rom_hready) {
            const uint32_t r = g_top->rom_hrdata;
            Tick();
            return r;
        }
        Tick();
    }
    std::printf("  FAIL  ROM read at 0x%08x never ended\n", addr);
    std::exit(1);
}
static uint32_t Read32(uint32_t a) { return Transfer(false, a, 4, 0); }
static void Write(uint32_t a, int size, uint32_t v) { Transfer(true, a, size, v); }
// Ida's pins: a key event or a mouse report, valid for one edge (as the USB host core
// in the board wrapper will give them).
static void KeyPin(uint8_t code, bool down) {
    g_top->key_valid = 1; g_top->key_code = code; g_top->key_down = down;
    Tick();
    g_top->key_valid = 0;
    Tick();
    Tick();          // (since board prep an event takes a few clocks: Ida's pins, its queue, "not
    Tick();          //  empty", the interrupt line's flip-flop)
}
static void MousePin(int dx, int dy, uint8_t buttons, int wheel = 0) {
    g_top->mouse_valid = 1; g_top->mouse_dx = uint8_t(int8_t(dx)); g_top->mouse_dy = uint8_t(int8_t(dy));
    g_top->mouse_buttons = buttons; g_top->mouse_wheel = uint8_t(int8_t(wheel));
    Tick();
    g_top->mouse_valid = 0;
    Tick();
}
static uint32_t Lane(uint32_t word, uint32_t a, int size) {
    return (word >> (8 * (a & 3))) & (size == 4 ? ~0u : (1u << (8 * size)) - 1);
}

int main(int argc, char** argv) {
    g_ctx = new VerilatedContext;
    g_ctx->commandArgs(argc, argv);
    g_top = new Vsystem_top{g_ctx};
    g_top->uart_rx = 1;
    g_top->sd_cmd_i = 1;
    g_top->sd_dat_i = 15;
    g_top->reset = 1;
    for (int i = 0; i < 4; ++i) Tick();
    g_top->reset = 0;
    Tick();

    constexpr uint32_t SYS = 0xEF000000u, UART = 0xEF010000u, ROM = 0x80000000u;
    char buf[160];

    std::printf("The system controller\n");
    Check(Read32(SYS + 0x00) == 0x4D324B30u, "ID reads 0x4D324B30 (\"M2K0\")");
    Check(Read32(SYS + 0x04) == 0, "BUILD reads 0 (the lab bench)");
    Check(Read32(SYS + 0x08) == 148500000u, "CLOCK reads 148,500,000 Hz");
    g_top->sw = 5;
    Check(Read32(SYS + 0x0C) == 5, "SWITCHES reads the switch pins (5)");
    Write(SYS + 0x10, 4, 0xA5);
    Check(g_top->leds == 0xA5 && Read32(SYS + 0x10) == 0xA5, "LEDS: written 0xA5, on the pins and read back");

    std::printf("Byte lanes (SCRATCH)\n");
    Write(SYS + 0x14, 4, 0x11223344u);
    Write(SYS + 0x15, 1, 0xAA);
    Check(Read32(SYS + 0x14) == 0x1122AA44u, "a byte written at +1 changes only byte 1");
    Write(SYS + 0x16, 2, 0xBEEF);
    Check(Read32(SYS + 0x14) == 0xBEEFAA44u, "a halfword written at +2 changes only bytes 2-3");
    Check(Lane(Transfer(false, SYS + 0x17, 1, 0), SYS + 0x17, 1) == 0xBE, "a byte read at +3 is in lane 3");

    std::printf("The boot ROM and the serial port\n");
    std::ifstream hex("build/sw/boot.hex");
    std::string first;
    std::getline(hex, first);
    const uint32_t word0 = uint32_t(std::stoul(first, nullptr, 16));
    std::snprintf(buf, sizeof buf, "boot ROM word 0 = 0x%08x, as in build/sw/boot.hex (on the ROM port)", RomRead(ROM));
    Check(RomRead(ROM) == word0, buf);
    Check(Read32(ROM) == 0, "... and not on our chips' port (EXTS never carries 0x8000_0000 on the AE350)");
    Check(Read32(UART + 0x08) == 1289, "UART DIVISOR reads 1289 (148.5 MHz / 115200)");
    const uint32_t st = Read32(UART + 0x04);
    Check((st & 7) == 6, "UART STATUS: room to send, line idle, nothing received");
    Check(Read32(UART + 0x00) == 0x80000000u, "UART DATA with nothing received: bit 31 (empty)");
    // Its interrupt line (cpu_irq[1]): 1 while a STATUS bit enabled in IRQEN is 1.
    Check((g_top->cpu_irq & 2) == 0, "UART interrupt line low after reset (IRQEN = 0)");
    Write(UART + 0x0C, 4, 0x04);                  // TX_IDLE: true right now
    Check(Read32(UART + 0x0C) == 0x04 && (g_top->cpu_irq & 2) == 2, "IRQEN = TX_IDLE: the line goes high (the line is idle)");
    Write(UART + 0x0C, 4, 0x01);                  // RX_READY: nothing received
    Check((g_top->cpu_irq & 2) == 0, "IRQEN = RX_READY with nothing received: low again");
    Write(UART + 0x0C, 4, 0);

    std::printf("The SPI controller (the flash's), this test on its pins\n");
    {
        constexpr uint32_t SPI = 0xEF020000u;
        Check(Read32(SPI + 0x08) == 185, "DIVIDER after reset: 185 (399 kHz, safe for any chip)");
        Write(SPI + 0x08, 4, 20);                  // half an SCK period = 21 clocks
        Check(Read32(SPI + 0x08) == 20, "DIVIDER written 20 and read back");
        Check(g_top->flash_cs_n == 1, "CS not selected: flash_cs_n high");
        Write(SPI + 0x04, 4, 1);
        Check(g_top->flash_cs_n == 0 && g_top->flash_sck == 0, "CS selected: flash_cs_n low, SCK resting low (mode 0)");

        // We are the device: we answer 0x3C while the controller sends 0xA5.
        const uint8_t answer = 0x3C;
        g_top->flash_miso = answer >> 7;             // the first bit, ready before the first rising edge
        Write(SPI + 0x00, 4, 0xA5);
        Check((Read32(SPI + 0x00) & 0x80000000u) != 0, "DATA during the transfer: bit 31 (BUSY)");
        uint8_t got = 0;
        int falls = 0, rises = 0, clock = 0, first_rise = -1, second_rise = -1;
        bool last = g_top->flash_sck;
        while (falls < 8 && clock < 2000) {
            Tick();
            ++clock;
            const bool sck = g_top->flash_sck;
            if (sck && !last) {                       // rising: we take MOSI
                got = uint8_t(got << 1 | g_top->flash_mosi);
                if (rises == 0) first_rise = clock;
                if (rises == 1) second_rise = clock;
                ++rises;
            }
            if (!sck && last) {                       // falling: our next bit out
                ++falls;
                g_top->flash_miso = falls < 8 ? (answer >> (7 - falls)) & 1 : 1;
            }
            last = sck;
        }
        std::snprintf(buf, sizeof buf, "8 SCK pulses; MOSI carried 0x%02X (sent 0xA5)", got);
        Check(rises == 8 && falls == 8 && got == 0xA5, buf);
        std::snprintf(buf, sizeof buf, "an SCK period of %d clocks = 2 x (DIVIDER + 1)", second_rise - first_rise);
        Check(second_rise - first_rise == 42, buf);
        const uint32_t d = Read32(SPI + 0x00);
        std::snprintf(buf, sizeof buf, "DATA afterwards: 0x%08X (not busy, 0x3C received)", d);
        Check(d == answer, buf);
        Write(SPI + 0x04, 4, 0);
        Check(g_top->flash_cs_n == 1, "CS released");
    }

    std::printf("The SD card's controller, this test on its pins (its own test: make test-sdhost)\n");
    {
        constexpr uint32_t SD = 0xEF030000u;
        Check(Read32(SD + 0x1C) >> 16 == 0x5344, "DATA says who it is: \"SD\"");
        Check((Read32(SD + 0x18) & 0xFF) == 185, "DIVIDER after reset: 185 (400 kHz, as cards start)");
        g_top->sd_cd_n = 1;
        Check((Read32(SD + 0x18) >> 31) == 0, "no card: PRESENT = 0");
        g_top->sd_cd_n = 0;
        Check((Read32(SD + 0x18) >> 31) == 1, "a card: PRESENT = 1");
        Write(SD + 0x18, 4, 2);
        Check(!g_top->sd_cmd_oe && !g_top->sd_dat_oe && !g_top->sd_sck, "nothing to do: it drives no wire, the clock rests");
        Write(SD + 0x04, 4, 0x1AA);
        Write(SD + 0x00, 4, 8 | 1 << 6);
        uint64_t sent = 0;
        int bits = 0;
        bool last = g_top->sd_sck;
        for (int i = 0; i < 2000 && bits < 48; ++i) {          // we take CMD at every rise
            Tick();
            if (g_top->sd_sck && !last && g_top->sd_cmd_oe) sent = sent << 1 | g_top->sd_cmd_o, ++bits;
            last = g_top->sd_sck;
        }
        std::snprintf(buf, sizeof buf, "CMD8 0x1AA on the CMD wire: %012llX, checksum 0x43", (unsigned long long)sent);
        Check(sent == 0x48000001AA87ull, buf);
        Check(Read32(SD + 0x00) >> 31 == 1, "BUSY: waiting for the answer");
        for (int i = 0; i < 2000; ++i) Tick();
        Check(Read32(SD + 0x00) == 1, "nobody answers: it says so");
    }

    {
        std::printf("Ida: the keyboard and the mouse\n");
        constexpr uint32_t IDA = 0xEF050000u;
        Check(Read32(IDA + 0x00) == 0, "KEY after reset: no event waiting (bit 31 = 0)");
        KeyPin(0xE1, true);                                     // left Shift down
        KeyPin(0x04, true);                                     // A down
        KeyPin(0x04, false);                                    // A up
        KeyPin(0xE1, false);                                    // left Shift up
        Check(Read32(IDA + 0x08) == 0, "MODS: none held now (Shift was let go)");
        uint32_t k = Read32(IDA + 0x00);
        std::snprintf(buf, sizeof buf, "the 1st event: Shift down, with Shift in its modifiers (KEY = 0x%08x)", k);
        Check(k == (0x80000000u | 0x02u << 16 | 0x100u | 0xE1u), buf);
        Check(Read32(IDA + 0x00) == k, "reading KEY again changes nothing (only a write takes an event)");
        Write(IDA + 0x00, 4, 0);
        k = Read32(IDA + 0x00);
        std::snprintf(buf, sizeof buf, "the 2nd: A down, Shift held when it happened (KEY = 0x%08x)", k);
        Check(k == (0x80000000u | 0x02u << 16 | 0x100u | 0x04u), buf);
        Write(IDA + 0x00, 4, 0);
        Check(Read32(IDA + 0x00) == (0x80000000u | 0x02u << 16 | 0x04u), "the 3rd: A up (bit 8 = 0)");
        Write(IDA + 0x00, 4, 0);
        Check(Read32(IDA + 0x00) == (0x80000000u | 0xE1u), "the 4th: Shift up, no modifiers left");
        Write(IDA + 0x00, 4, 0);
        Check((Read32(IDA + 0x00) & 0x80000000u) == 0, "all taken: no event waiting");
        for (int i = 0; i < 17; ++i) KeyPin(uint8_t(0x04 + i), true);  // one more than the queue holds
        Check(Read32(IDA + 0x04) == 1, "17 events into a queue of 16: OVERRUN");
        int n = 0;
        while ((Read32(IDA + 0x00) & 0x80000000u) && n < 20) {
            if ((Read32(IDA + 0x00) & 0xFF) != uint32_t(0x04 + n)) break;
            Write(IDA + 0x00, 4, 0);
            ++n;
        }
        Check(n == 16, "the first 16 come out, in order");
        Write(IDA + 0x04, 4, 1);
        Check(Read32(IDA + 0x04) == 0, "OVERRUN cleared by writing 1");

        MousePin(10, -3, 1);                                      // right 10, up 3, left button
        MousePin(-120, 5, 1);
        Check(Read32(IDA + 0x10) == uint32_t(uint16_t(10 - 120)), "MOUSEX: the sum of the moves (-110, as 16 bits)");
        Check(Read32(IDA + 0x14) == 2, "MOUSEY: the sum (-3 + 5 = 2)");
        Check(Read32(IDA + 0x18) == 1, "BUTTONS: the left one held");
        Check((Read32(IDA + 0x24) & 2) == 2, "STATUS: the mouse changed");
        Check((g_top->cpu_irq & 4) == 0, "Ida's interrupt line low (IRQEN = 0)");
        Write(IDA + 0x20, 4, 2);
        Check((g_top->cpu_irq & 4) == 4, "IRQEN = mouse: the line goes high (line 2)");
        Write(IDA + 0x24, 4, 2);
        Check((Read32(IDA + 0x24) & 2) == 0 && (g_top->cpu_irq & 4) == 0, "STATUS cleared: the line goes low");
        MousePin(0, 0, 1, 1);                                     // the wheel: one step away from you
        Check((Read32(IDA + 0x24) & 2) == 2, "STATUS: the wheel turned");
        MousePin(0, 0, 1, -3);
        Check(Read32(IDA + 0x28) == uint32_t(uint16_t(-2)), "WHEEL: the sum of its steps (1 - 3 = -2, as 16 bits)");
        Check(Read32(IDA + 0x14) == 2 && Read32(IDA + 0x18) == 1, "the pointer and the buttons as they were");
        Write(IDA + 0x24, 4, 2);
        Write(IDA + 0x20, 4, 1);
        KeyPin(0x28, true);                                       // Enter
        Check((g_top->cpu_irq & 4) == 4, "IRQEN = keys: a key event raises the line");
        Write(IDA + 0x00, 4, 0);
        Check((g_top->cpu_irq & 4) == 0, "the event taken: low again");
        Check(Read32(IDA + 0x1C) == 0, "TABLET: no tablet has reported (VALID = 0)");
        g_top->tablet_valid = 1; g_top->tablet_x = 1234; g_top->tablet_y = 567;
        Tick();
        g_top->tablet_valid = 0;
        Tick();
        Check(Read32(IDA + 0x1C) == (0x80000000u | 567u << 16 | 1234u), "TABLET: VALID, the place (1234, 567)");
        Check((Read32(IDA + 0x24) & 2) == 2, "STATUS: the tablet moved");
        Write(IDA + 0x24, 4, 2);
        Write(IDA + 0x20, 4, 0);
    }

    std::printf("No chip there\n");
    Write(0xEF0F0000u, 4, 0x12345678u);
    Check(Read32(0xEF0F0000u) == 0, "0xEF0F_0000: answered, reads 0 (the CPU never hangs)");

    int clocks = 0;
    Transfer(false, SYS, 4, 0, &clocks);
    std::snprintf(buf, sizeof buf, "a transfer takes %d clocks of 148.5 MHz (%.0f ns)", clocks, clocks * 1e9 / 148.5e6);
    // (7 since board prep, Day 5: the bridge takes the address a clock after the address phase,
    //  and the answer passes a flip-flop on its way back: both for 148.5 MHz on the board)
    Check(clocks <= 8, buf);                   // (7 until 2027-01-01: the register bus has a stop halfway now)

    std::printf("2,000 random transfers vs. a model of SCRATCH and LEDS\n");
    std::mt19937 rng(2000);
    uint32_t scratch = Read32(SYS + 0x14), leds = Read32(SYS + 0x10);
    int bad = 0;
    for (int i = 0; i < 2000; ++i) {
        const int size = 1 << (rng() % 3);
        const uint32_t reg = (rng() & 1) ? 0x14 : 0x10;
        const uint32_t a = SYS + reg + (rng() % 4 & ~uint32_t(size - 1));
        if (rng() & 1) {
            const uint32_t v = rng() & (size == 4 ? ~0u : (1u << (8 * size)) - 1);
            Write(a, size, v);
            const uint32_t sh = 8 * (a & 3), mask = (size == 4 ? ~0u : (1u << (8 * size)) - 1) << sh;
            if (reg == 0x14) scratch = (scratch & ~mask) | ((v << sh) & mask);
            else if (a & 3 ? false : true) leds = (leds & ~0xFFu) | ((v << sh) & 0xFF & mask);
        } else {
            const uint32_t got = Lane(Transfer(false, a, size, 0), a, size);
            const uint32_t want = Lane(reg == 0x14 ? scratch : leds, a, size);
            if (got != want) ++bad;
        }
    }
    std::snprintf(buf, sizeof buf, "every read matched the model (%d mismatches)", bad);
    Check(bad == 0, buf);

    std::printf(g_failures ? "\nbus test: FAIL (%d)\n" : "\nbus test: PASS\n", g_failures);
    g_top->final();
    delete g_top;
    delete g_ctx;
    return g_failures ? 1 : 0;
}
