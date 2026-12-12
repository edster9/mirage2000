// ============================================================================
// Mirage 2000 — make test-aros (sim/test/aros_test.cpp)
// ============================================================================
// AROS on the Mirage 2000 (the AROS study, step C). The flash holds AROS's own
// kernel for our board (arch/riscv-mirage2000 in our AROS fork), wrapped as a
// KICK image (sw/tools/elf2kick.py). The boot ROM loads it like any Kickstart;
// AROS then brings up Exec on our CPU model, our timer and our UART, and runs
// its kernel self-tests (the scheduler, the FPU across task switches, Disable(),
// cache clearing, pre-emption by the timer tick). The test listens on the
// serial port, like everything else in this lab bench.
//
// Needs the AROS build (make aros: ../aros-build/mirage2000-riscv).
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

int main(int argc, char** argv) {
    std::vector<std::string> args(argv, argv + argc);
    args.insert(args.end(), {"--flash", "build/aros/flash.bin"});
    std::vector<char*> av;
    for (auto& a : args) av.push_back(a.data());
    Machine m(int(av.size()), av.data());
    m.Reset();

    // Up to 4 s of machine time: the pre-emption test alone runs for 1 s of mtime.
    std::string heard;
    for (int ms = 0; ms < 4000; ++ms) {
        m.Run(uint64_t(kClockHz / 1000));
        const std::string got = m.Serial().TakeReceived();
        heard += got;
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
        if (Has(heard, "[mirage2000] PASS") || Has(heard, "[mirage2000] FAIL") || Has(heard, "fatal") ||
            Has(heard, "halting")) break;
    }
    std::printf("\n-------------------------------\n");
    Check(Has(heard, "Kickstart 51.0 from the flash") && Has(heard, "checksum OK"),
          "the boot ROM loads AROS's kernel as a KICK image (checksum OK)");
    Check(Has(heard, "AROS/riscv mirage2000-riscv"), "AROS's first words on the Mirage 2000");
    Check(Has(heard, "exec:      ThisTask = Exec Bootstrap Task"), "Exec runs its bootstrap task");
    Check(Has(heard, "OpenLibrary(utility)") && !Has(heard, "OpenLibrary(utility) = 0x00000000"),
          "Exec opens a library");
    for (const char* t : {"testsched", "testfpu", "testdisable", "testcache", "testpreempt"})
        Check(Has(heard, std::string("[") + t + "] PASS"), std::string("AROS kernel self-test: ") + t);
    Check(Has(heard, "[mirage2000] PASS"), "[mirage2000] PASS");
    std::printf("(%.2f s of machine time)\n", double(m.Cycles()) / kClockHz);
    std::printf(g_failures ? "\naros test: FAIL (%d)\n" : "\naros test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
