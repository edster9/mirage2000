// ============================================================================
// Mirage 2000 — make test-serial (sim/test/serial_test.cpp)
// ============================================================================
// Phase 1's goal, as a test: the whole machine boots (the A25 stand-in starts at
// the boot ROM through the AHB pins), the C program says hello over the UART,
// and what we type comes back. Everything through the pins: the test is the
// terminal at the other end of the serial cable. (Since Phase 2 the C program
// is Kickstart, loaded by the boot ROM from the flash: make test-boot. Since
// Phase 3 Kickstart also prints on Iris's screen: the test reads the monitor
// too, comparing its pixels with the text drawn here from the same font.)
// ============================================================================
#include <cstdio>
#include <string>
#include <vector>

#include "machine.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}
static bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// ---- Reading the screen ----------------------------------------------------
// Kickstart's console (sw/kickstart/screen.c): 8 x 16 characters on a 960 x 540
// screen shown x2, so a character is 16 x 32 pixels of the monitor's picture.
static std::vector<uint8_t> g_font;                 // build/sw/font8x16.bin
constexpr uint32_t kBlue = 0xFF0055AAu, kWhite = 0xFFFFFFFFu, kBlack = 0xFF000022u;

// Is `text` at (col, row) on the screen, in these colors?
static bool TextAt(const Monitor& mon, const std::string& text, int col, int row, uint32_t fg, uint32_t bg) {
    for (size_t i = 0; i < text.size(); ++i)
        for (int gy = 0; gy < 16; ++gy) {
            const uint8_t bits = g_font[uint8_t(text[i]) * 16 + gy];
            for (int gx = 0; gx < 8; ++gx) {
                const uint32_t want = (bits & (0x80 >> gx)) ? fg : bg;
                for (int d = 0; d < 4; ++d) {           // the 2 x 2 monitor pixels of this font pixel
                    const int x = ((col + int(i)) * 8 + gx) * 2 + (d & 1), y = (row * 16 + gy) * 2 + (d >> 1);
                    if (mon.Frame()[size_t(y) * 1920 + x] != want) return false;
                }
            }
        }
    return true;
}
// The console row (1 .. 32) where `text` starts a line, or -1.
static int FindLine(const Monitor& mon, const std::string& text) {
    for (int row = 1; row < 33; ++row)
        if (TextAt(mon, text, 0, row, kWhite, kBlue)) return row;
    return -1;
}

int main(int argc, char** argv) {
    Machine m(argc, argv);
    m.Reset();

    std::printf("Booting\n");
    const std::string boot = m.RunUntilSerial("> ", 500);
    std::printf("---- the serial port said: ----\n%s\n-------------------------------\n", boot.c_str());
    char buf[160];
    std::snprintf(buf, sizeof buf, "\"Hello from the Mirage 2000!\" (after %.1f ms of machine time)",
                  double(m.Cycles()) / kClockHz * 1000);
    Check(Has(boot, "Hello from the Mirage 2000!"), buf);
    Check(Has(boot, "CPU      : RV32ACDFIMNSUX"), "the CPU reports RV32ACDFIMNSUX (misa, as the board says it: with F and D)");
    Check(Has(boot, "FPU      : sqrt(2) = 1.41421356"), "the FPU: sqrt(2) = 1.41421356 (fsqrt.d)");
    Check(Has(boot, "0x4D324B30 (M2K0: a Mirage 2000)"), "the system controller's ID, read over the bus");
    Check(Has(boot, "Built by : the lab bench"), "BUILD: the lab bench");
    Check(Has(boot, "Clock    : 148500000 Hz"), "CLOCK: 148,500,000 Hz");
    Check(Has(boot, "4 KB of DDR3 tested: OK"), "the DDR3 test passes");
    Check(m.Serial().framing_errors == 0, "no framing errors on the line");
    // Day 3: interrupts. Kickstart counts a tenth of a second of timer ticks (100 Hz: 10)
    // and the VBLANKs in it (60 Hz: 6, or 5 or 7 by where the beam was).
    {
        const size_t at = boot.find("(in 0.1 s: ");
        int ticks = -1, vbl = -1;
        if (at != std::string::npos) std::sscanf(boot.c_str() + at, "(in 0.1 s: %d timer ticks, %d VBLANKs", &ticks, &vbl);
        std::snprintf(buf, sizeof buf, "interrupts: %d timer ticks (PLMT) and %d VBLANKs (Iris, through the PLIC) in 0.1 s",
                      ticks, vbl);
        Check(ticks == 10 && vbl >= 5 && vbl <= 7, buf);
    }

    std::printf("The screen (Iris, Kickstart's console)\n");
    if (std::FILE* f = std::fopen("build/sw/font8x16.bin", "rb")) {
        g_font.resize(4096);
        g_font.resize(std::fread(g_font.data(), 1, 4096, f));
        std::fclose(f);
    }
    Check(g_font.size() == 4096, "the font is there (build/sw/font8x16.bin)");
    m.Run(2 * kClocksPerFrame);                     // a whole picture since the last word was printed
    const Monitor& mon = m.Screen();
    if (g_font.size() == 4096) {
        Check(TextAt(mon, "Mirage 2000   Kickstart", 1, 0, kBlack, kWhite), "the title bar: \"Mirage 2000   Kickstart\", black on white");
        const int hello = FindLine(mon, "Hello from the Mirage 2000!");
        Check(hello == 2, "\"Hello from the Mirage 2000!\" on the screen, on row 2 (row 1 is the blank line before it)");
        Check(FindLine(mon, "CPU      : RV32ACDFIMNSUX") > hello, "the machine check is on the screen too (\"CPU      : RV32ACDFIMNSUX\")");
        Check(mon.Frame()[1079 * 1920 + 1919] == kBlue, "the bottom right corner: blue (the screen fills the picture)");
        Check(TextAt(mon, "Up 0:00:00", 119 - 10, 0, kBlack, kWhite), "the uptime clock in the title bar: \"Up 0:00:00\" (from the timer interrupt)");
    }

    std::printf("Typing\n");
    m.Serial().Send("Hi!");
    const std::string echo = m.RunUntilSerial("Hi!", 50);
    Check(Has(echo, "Hi!"), "\"Hi!\" typed, \"Hi!\" echoed");
    Check(m.Leds() == '!', "the LEDs show the last byte ('!' = 0x21)");
    // Backspace, then '?': the line becomes "> Hi?" on the screen.
    m.Serial().Send("\x08?");
    m.RunUntilSerial("?", 50);
    m.Run(2 * kClocksPerFrame);
    Check(g_font.size() == 4096 && FindLine(m.Screen(), "> Hi?") > 0, "on the screen: \"> Hi!\", backspace, \"?\" = \"> Hi?\"");
    m.Serial().Send("\r");
    Check(Has(m.RunUntilSerial("\r\n> ", 50), "\r\n> "), "Enter: a new line and a new prompt");

    // A fast typist: 200 characters back to back, as a paste would send them. Each
    // must come back exactly (Day 2's race: a byte read the clock it arrived came
    // back as the one before it).
    std::string burst;
    for (int i = 0; i < 200; ++i) burst += char('A' + (i * 7) % 26);
    m.Serial().Send(burst);
    const std::string back = m.RunUntilSerial(burst, 100);
    Check(Has(back, burst), "200 characters back to back: all 200 echoed exactly");

    const A25& cpu = m.Cpu();
    std::snprintf(buf, sizeof buf, "%llu instructions, %llu AHB transfers, %llu interrupts, %llu exceptions",
                  (unsigned long long)cpu.cpu.instret, (unsigned long long)cpu.ahb_transfers,
                  (unsigned long long)cpu.cpu.interrupts, (unsigned long long)(cpu.cpu.traps - cpu.cpu.interrupts));
    Check(cpu.cpu.traps == cpu.cpu.interrupts && cpu.cpu.interrupts > 0, buf);

    std::printf(g_failures ? "\nserial test: FAIL (%d)\n" : "\nserial test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
