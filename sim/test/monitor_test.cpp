// ============================================================================
// Mirage 2000 — make test-monitor (sim/test/monitor_test.cpp)
// ============================================================================
// The board monitor (sw/monitor/monitor.S), the boot ROM for a board that doesn't
// work yet, on the lab bench: every command, and a trap. (Built with that ROM.)
// ============================================================================
#include <cstdio>
#include <string>

#include "machine.h"

static int g_failures = 0;
static void Ask(Machine& m, const std::string& cmd, const std::string& want) {
    m.Serial().Send(cmd);
    const std::string got = m.RunUntilSerial(">", 200);
    const bool ok = got.find(want) != std::string::npos;
    std::printf("  %s  %s -> %s\n", ok ? "ok  " : "FAIL", cmd.c_str(), got.substr(0, got.find('\r')).c_str());
    if (!ok) { std::printf("        (expected %s)\n", want.c_str()); ++g_failures; }
}

int main(int argc, char** argv) {
    Machine m(argc, argv);
    m.Reset();
    std::printf("%s\n", m.RunUntilSerial(">", 200).c_str());
    Ask(m, "r80000000", "EF010437");
    Ask(m, "w 00001000 12345678", "ok");
    Ask(m, "r 00001000", "12345678");
    Ask(m, "b 00001001 000000ab", "ok");
    Ask(m, "d 00001000 00000002", "1234AB78");
    Ask(m, "m 00002000 00000100 00000001", "00000000 00000000");
    Ask(m, "w 00002010 00000000", "ok");
    Ask(m, "v 00002000 00000100 00000001", "00000001 00002010 00000000");
    Ask(m, "w 00003000 00008082", "ok");       // ret
    Ask(m, "g 00003000", "0000");
    Ask(m, "w 00003000 00000000", "ok");       // an illegal instruction
    Ask(m, "g 00003000", "!00000002 00003000");
    Ask(m, "w E8000100 CAFE1234", "ok");       // the chip RAM
    Ask(m, "r E8000100", "CAFE1234");
    std::printf(g_failures ? "\nmonitor test: FAIL (%d)\n" : "\nmonitor test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
