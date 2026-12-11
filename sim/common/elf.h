// ============================================================================
// Mirage 2000 — reading ELF files (sim/common/elf.h)
// ============================================================================
// ELF is the file format GCC produces: the program's bytes, where they belong
// in memory ("segments"), and a table of names ("symbols": main, _start ...).
// The lab bench reads it for two things: loading test programs into memory,
// and naming addresses in the debugger. 32-bit little-endian files only.
// ============================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct ElfFile {
    uint32_t entry = 0;
    struct Segment {
        uint32_t addr = 0;            // where it goes (the physical address)
        std::vector<uint8_t> bytes;   // its contents (zero-filled up to its memory size)
    };
    std::vector<Segment> segments;
    std::map<std::string, uint32_t> symbols;       // name -> address
    std::map<uint32_t, std::string> labels;        // address -> name (functions and labels)

    // Load a file. Returns false (and an error message) if it can't be read.
    bool Load(const std::string& path, std::string* error);
    // The label at or before `addr`, as "name" or "name+0x12" ("" if none near).
    std::string Describe(uint32_t addr) const;
};
