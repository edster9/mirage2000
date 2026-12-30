// ============================================================================
// Mirage 2000 — run one flash image on the lab bench's machine and print what it says
// (sim/test/kick_test.cpp): make sim-kick KICK=build/sw/drawbench.kick UNTIL="drawbench: done"
// ============================================================================
#include <cstdio>
#include <cstdlib>
#include <string>

#include "machine.h"

int main(int argc, char** argv) {
    if (argc < 4) return std::fprintf(stderr, "usage: test FLASH.bin UNTIL MILLISECONDS\n"), 2;
    char opt[] = "--flash";
    char* args[] = {argv[0], opt, argv[1], nullptr};
    Machine m(3, args);
    m.Reset();
    const std::string got = m.RunUntilSerial(argv[2], std::atoi(argv[3]));
    std::fputs(got.c_str(), stdout);
    return got.find(argv[2]) == std::string::npos;
}
