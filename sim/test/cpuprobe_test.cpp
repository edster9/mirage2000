// ============================================================================
// Mirage 2000 — make test-cpuprobe (sim/test/cpuprobe_test.cpp)
// ============================================================================
// Is our CPU model as strict as the real A25? sw/cpuprobe asks a CPU what it does
// with the awkward things (unaligned addresses, invalid rounding modes); here the
// model's answers are compared, line by line, with the board's, kept in
// sim/test/cpuprobe_board.txt. Not compared, because the model doesn't copy them, the A25's two
// faults at the end: fcsr written from a value just loaded through a pointer gets the pointer's
// low bits, and an atomic instruction outside the data cache stops the CPU for good (the model
// warns instead: A25::Atomic).
// ============================================================================
#include <cstdio>
#include <fstream>
#include <string>

#include "machine.h"

int main(int, char** argv) {
    char opt[] = "--flash", file[] = "build/sw/cpuprobe-flash.bin";
    char* args[] = {argv[0], opt, file, nullptr};
    Machine m(3, args);
    m.Reset();
    const std::string got = m.RunUntilSerial("=== end ===", 3000);
    size_t at = got.find("=== cpuprobe ===");
    std::ifstream board("sim/test/cpuprobe_board.txt");
    std::string want, have;
    int lines = 0, bad = 0;
    while (std::getline(board, want)) {
        if (at == std::string::npos) { have = "(nothing)"; }
        else {
            const size_t end = got.find('\n', at);
            have = got.substr(at, end == std::string::npos ? std::string::npos : end - at);
            at = end == std::string::npos ? end : end + 1;
            if (!have.empty() && have.back() == '\r') have.pop_back();
        }
        ++lines;
        if (have != want) {
            ++bad;
            std::printf("  FAIL  the board: %s\n        our model: %s\n", want.c_str(), have.c_str());
        }
    }
    std::printf("  %d lines, %d differ\n", lines, bad);
    const bool ok = lines > 30 && !bad;
    std::printf("\ncpuprobe test: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
