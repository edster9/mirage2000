// ============================================================================
// Mirage 2000 — reading ELF files (sim/common/elf.cpp)
// ============================================================================
#include "elf.h"

#include <cstdio>
#include <cstring>

namespace {
uint16_t U16(const std::vector<uint8_t>& d, size_t o) { return uint16_t(d[o] | d[o + 1] << 8); }
uint32_t U32(const std::vector<uint8_t>& d, size_t o) {
    return uint32_t(d[o]) | uint32_t(d[o + 1]) << 8 | uint32_t(d[o + 2]) << 16 | uint32_t(d[o + 3]) << 24;
}
}  // namespace

bool ElfFile::Load(const std::string& path, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = path + ": " + why;
        return false;
    };
    std::vector<uint8_t> d;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return fail("can't open");
    std::fseek(f, 0, SEEK_END);
    d.resize(size_t(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    const size_t got = std::fread(d.data(), 1, d.size(), f);
    std::fclose(f);
    if (got != d.size() || d.size() < 52) return fail("too short");
    if (std::memcmp(d.data(), "\x7F" "ELF", 4) != 0) return fail("not an ELF file");
    if (d[4] != 1 || d[5] != 1) return fail("not a 32-bit little-endian ELF file");

    entry = U32(d, 24);
    const uint32_t phoff = U32(d, 28), shoff = U32(d, 32);
    const uint16_t phentsize = U16(d, 42), phnum = U16(d, 44), shentsize = U16(d, 46), shnum = U16(d, 48);

    // ---- Program headers: the segments to load ----
    for (uint32_t i = 0; i < phnum; ++i) {
        const size_t p = phoff + size_t(i) * phentsize;
        if (p + 32 > d.size()) return fail("bad program header");
        if (U32(d, p) != 1) continue;                          // PT_LOAD only
        const uint32_t off = U32(d, p + 4), paddr = U32(d, p + 12), filesz = U32(d, p + 16), memsz = U32(d, p + 20);
        if (size_t(off) + filesz > d.size()) return fail("segment beyond the file");
        Segment s;
        s.addr = paddr;
        s.bytes.assign(memsz, 0);
        std::memcpy(s.bytes.data(), d.data() + off, filesz);
        segments.push_back(std::move(s));
    }

    // ---- Section headers: find the symbol table and its names ----
    for (uint32_t i = 0; i < shnum; ++i) {
        const size_t sh = shoff + size_t(i) * shentsize;
        if (sh + 40 > d.size()) break;
        if (U32(d, sh + 4) != 2) continue;                     // SHT_SYMTAB
        const uint32_t sym_off = U32(d, sh + 16), sym_size = U32(d, sh + 20), link = U32(d, sh + 24);
        const size_t strsh = shoff + size_t(link) * shentsize;
        if (strsh + 40 > d.size()) break;
        const uint32_t str_off = U32(d, strsh + 16);
        for (uint32_t s = sym_off; s + 16 <= sym_off + sym_size && s + 16 <= d.size(); s += 16) {
            const uint32_t name = U32(d, s), value = U32(d, s + 4);
            const uint8_t type = d[s + 12] & 15;
            if (!name || str_off + name >= d.size()) continue;
            const std::string n(reinterpret_cast<const char*>(d.data() + str_off + name));
            if (n.empty() || n[0] == '$' || n.rfind(".L", 0) == 0) continue;   // (assembler-internal names)
            symbols[n] = value;
            if (type == 2 || type == 0) {                      // functions and plain labels
                auto it = labels.find(value);
                if (it == labels.end() || type == 2) labels[value] = n;
            }
        }
    }
    return true;
}

std::string ElfFile::Describe(uint32_t addr) const {
    auto it = labels.upper_bound(addr);
    if (it == labels.begin()) return "";
    --it;
    const uint32_t off = addr - it->first;
    if (off > 0x10000) return "";
    if (!off) return it->second;
    char buf[24];
    std::snprintf(buf, sizeof buf, "+0x%x", off);
    return it->second + buf;
}
