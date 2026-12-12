// ============================================================================
// Mirage 2000 — make test-serial (sim/test/serial_test.cpp)
// ============================================================================
// Phase 1's goal, as a test: the whole machine boots (the A25 stand-in starts at
// the boot ROM through the AHB pins), the C program says hello over the UART,
// and what we type comes back. Everything through the pins: the test is the
// terminal at the other end of the serial cable. (Since Phase 2 the C program
// is Kickstart, loaded by the boot ROM from the flash: make test-boot.)
// ============================================================================
#include <cstdio>
#include <string>

#include "machine.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}
static bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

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
    Check(Has(boot, "CPU      : RV32ACDFIMSU"), "the CPU reports RV32ACDFIMSU (misa: with F and D)");
    Check(Has(boot, "FPU      : sqrt(2) = 1.41421356"), "the FPU: sqrt(2) = 1.41421356 (fsqrt.d)");
    Check(Has(boot, "0x4D324B30 (M2K0: a Mirage 2000)"), "the system controller's ID, read over the bus");
    Check(Has(boot, "Built by : the lab bench"), "BUILD: the lab bench");
    Check(Has(boot, "Clock    : 148500000 Hz"), "CLOCK: 148,500,000 Hz");
    Check(Has(boot, "4 KB of DDR3 tested: OK"), "the DDR3 test passes");
    Check(m.Serial().framing_errors == 0, "no framing errors on the line");

    std::printf("Typing\n");
    m.Serial().Send("Hi!");
    const std::string echo = m.RunUntilSerial("Hi!", 50);
    Check(Has(echo, "Hi!"), "\"Hi!\" typed, \"Hi!\" echoed");
    Check(m.Leds() == '!', "the LEDs show the last byte ('!' = 0x21)");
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
    std::snprintf(buf, sizeof buf, "%llu instructions, %llu AHB transfers, %llu traps",
                  (unsigned long long)cpu.cpu.instret, (unsigned long long)cpu.ahb_transfers,
                  (unsigned long long)cpu.cpu.traps);
    Check(cpu.cpu.traps == 0, buf);

    std::printf(g_failures ? "\nserial test: FAIL (%d)\n" : "\nserial test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
