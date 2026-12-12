// ============================================================================
// Mirage 2000 — make test-aros (sim/test/aros_test.cpp)
// ============================================================================
// AROS on the Mirage 2000 (the AROS study, steps C and D). Two images from our
// AROS fork (arch/riscv-mirage2000), each wrapped as a KICK image
// (sw/tools/elf2kick.py) and loaded by the boot ROM like any Kickstart:
//
//   1. core-tests: the kernel alone. Exec comes up on our CPU model, our timer
//      and our UART, and AROS's kernel self-tests run (the scheduler, the FPU
//      across task switches, Disable(), cache clearing, pre-emption).
//   2. core: the kernel + DOS. With no disk, DOS boots from ECON: (econsole: a
//      console on the kernel's raw debug channel, our UART) to AROS's shell;
//      the test types commands and reads the answers.
//
// Everything through the serial port, like everything else in this lab bench.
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

// A machine booting from this flash image.
static Machine* Boot(int argc, char** argv, const char* flash) {
    static std::vector<std::string> args;
    static std::vector<char*> av;
    args.assign(argv, argv + argc);
    args.insert(args.end(), {"--flash", flash});
    av.clear();
    for (auto& a : args) av.push_back(a.data());
    Machine* m = new Machine(int(av.size()), av.data());
    m->Reset();
    return m;
}

// Run until the serial output (since the last call) contains `want`; print it as it comes.
static std::string Until(Machine& m, const std::string& want, int max_ms) {
    std::string heard;
    for (int ms = 0; ms < max_ms; ++ms) {
        m.Run(uint64_t(kClockHz / 1000));
        const std::string got = m.Serial().TakeReceived();
        heard += got;
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
        if (Has(heard, want)) break;
    }
    return heard;
}

int main(int argc, char** argv) {
    std::printf("== 1. The kernel and its self-tests (build/aros/flash-tests.bin)\n");
    Machine& m = *Boot(argc, argv, "build/aros/flash-tests.bin");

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
    delete &m;

    std::printf("\n== 2. DOS and the shell (build/aros/flash.bin)\n");
    Machine& d = *Boot(argc, argv, "build/aros/flash.bin");
    std::string boot = Until(d, "1> ", 6000);
    Check(Has(boot, "Licensed under the AROS Public License."), "DOS boots: AROS's banner on the serial port");
    Check(Has(boot, "1> "), "the shell's prompt: 1>");
    std::printf("(the prompt after %.2f s of machine time)\n", double(d.Cycles()) / kClockHz);
    // Type commands, as a person at the serial terminal would.
    auto type = [&](const std::string& cmd, const std::string& expect, const std::string& what) {
        d.Serial().Send(cmd + "\r");
        const std::string out = Until(d, "1> ", 3000);
        Check(Has(out, expect), what);
        return out;
    };
    type("echo Hello from AROS on the Mirage 2000", "Hello from AROS on the Mirage 2000", "echo: the shell runs a command and prints");
    // (Version, Avail, Dir ... are disk commands, C:: no disk yet. These are the shell's own.)
    type("set machine Mirage 2000", "1> ", "set: a shell variable");
    type("echo $machine is running AROS", "Mirage 2000 is running AROS", "echo $machine: the shell expands it");
    type("resident", "Echo", "resident: the commands built into the ROM");
    type("fault 205", "object not found", "fault 205: DOS explains an error number (\"object not found\")");
    delete &d;
    std::printf(g_failures ? "\naros test: FAIL (%d)\n" : "\naros test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
