// ============================================================================
// Mirage 2000 — make test-isa (sim/test/isa_test.cpp)
// ============================================================================
// The official RISC-V test suite (riscv-tests, third_party/riscv-tests) run on
// our CPU model: the RISC-V counterpart of the Mirage 64's Klaus Dormann test.
// Each test is a small program that checks one instruction (or one corner of
// the privileged spec) case by case, and reports by writing to `tohost`:
// 1 = passed; any other odd number = (failing case number << 1) | 1.
//
// The CPU runs here on a plain memory (the tests are linked at 0x8000_0000),
// with no hardware around it: this tests the model alone.
//
//   isa_test test1.elf test2.elf ...
// ============================================================================
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "elf.h"
#include "rv32.h"

// 1 MB of memory at 0x8000_0000; everything else faults.
class FlatBus : public Rv32Bus {
public:
    static constexpr uint32_t kBase = 0x80000000u, kSize = 1u << 20;
    std::vector<uint8_t> mem = std::vector<uint8_t>(kSize, 0);
    uint32_t tohost_addr = 0, tohost_value = 0;
    bool tohost_written = false;

    MemResult Read(uint32_t addr, int size, uint32_t& v, bool) override {
        if (addr - kBase > kSize - uint32_t(size)) return MemResult::Fault;
        v = 0;
        std::memcpy(&v, &mem[addr - kBase], size_t(size));
        return MemResult::Ok;
    }
    MemResult Write(uint32_t addr, int size, uint32_t v) override {
        if (addr - kBase > kSize - uint32_t(size)) return MemResult::Fault;
        std::memcpy(&mem[addr - kBase], &v, size_t(size));
        if (addr == tohost_addr && v) {
            tohost_written = true;
            tohost_value = v;
        }
        return MemResult::Ok;
    }
};

int main(int argc, char** argv) {
    int passed = 0, failed = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string path = argv[i];
        std::string name = path.substr(path.find_last_of('/') + 1);
        name = name.substr(0, name.find(".elf"));
        ElfFile elf;
        std::string err;
        FlatBus bus;
        if (!elf.Load(path, &err)) {
            std::printf("  FAIL  %-28s %s\n", name.c_str(), err.c_str());
            ++failed;
            continue;
        }
        for (const auto& s : elf.segments)
            if (s.addr >= FlatBus::kBase && s.addr - FlatBus::kBase + s.bytes.size() <= FlatBus::kSize)
                std::memcpy(&bus.mem[s.addr - FlatBus::kBase], s.bytes.data(), s.bytes.size());
        bus.tohost_addr = elf.symbols.count("tohost") ? elf.symbols["tohost"] : 0;

        Rv32 cpu(bus);
        cpu.Reset(elf.entry);
        uint64_t steps = 0;
        while (!bus.tohost_written && steps < 5'000'000) {
            cpu.Step();
            ++steps;
        }
        const bool ok = bus.tohost_written && bus.tohost_value == 1;
        if (ok) {
            ++passed;
            std::printf("  ok    %-28s %llu instructions\n", name.c_str(), (unsigned long long)cpu.instret);
        } else {
            ++failed;
            if (!bus.tohost_written)
                std::printf("  FAIL  %-28s no result after %llu steps (pc 0x%08x, last trap: %s at 0x%08x)\n",
                            name.c_str(), (unsigned long long)steps, cpu.pc, Rv32::CauseName(cpu.last_trap_cause),
                            cpu.last_trap_pc);
            else
                std::printf("  FAIL  %-28s case %u failed (last trap: %s at 0x%08x, tval 0x%08x)\n", name.c_str(),
                            bus.tohost_value >> 1, Rv32::CauseName(cpu.last_trap_cause), cpu.last_trap_pc,
                            cpu.last_trap_tval);
        }
    }
    std::printf("\nISA tests: %d passed, %d failed: %s\n", passed, failed, failed ? "FAIL" : "PASS");
    return failed ? 1 : 0;
}
