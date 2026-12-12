// ============================================================================
// Mirage 2000 — make test-boot (sim/test/boot_test.cpp)
// ============================================================================
// Phase 2's goal, as a test: the boot ROM finds Kickstart, loads it into the
// DDR3 and starts it, from wherever it is, and says what's wrong when it can't.
// Each case is a fresh machine with its own flash and SD card, everything
// through the pins (the flash and the card are lab equipment on the SPI pins):
//
//   1. flash only                        -> Kickstart from the flash
//   2. a card with a KICK file           -> Kickstart from the card (it wins)
//   3. the same, 1 KB clusters           -> (a different FAT32 layout)
//   4. a card without a KICK file        -> the flash
//   5. a card with a damaged KICK file   -> checksum wrong: the flash
//   6. a card that isn't FAT32           -> the flash
//   7. a damaged flash, no card          -> "No Kickstart found", then a card is
//                                           inserted: Kickstart from the card
//   8. an erased flash, no card          -> "empty (erased)", waiting
// ============================================================================
#include <cstdio>
#include <string>
#include <vector>

#include <algorithm>

#include "elf.h"
#include "fat32.h"
#include "machine.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}
static bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

static const std::string kDir = "build/test/boot/";
static const char* kKick = "build/sw/kickstart.kick";
constexpr uint32_t kKickBase = 0x07800000u;      // the top 8 MB of the 128 MB of fast RAM

static std::vector<uint8_t> ReadFile(const std::string& path) {
    std::vector<uint8_t> d;
    if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
        int c;
        while ((c = std::fgetc(f)) != EOF) d.push_back(uint8_t(c));
        std::fclose(f);
    }
    return d;
}

// The Amiga's checksum (sw/tools/mkkick.py), for making variants of the image.
static void FixChecksum(std::vector<uint8_t>& k) {
    auto word = [&](size_t i) { return uint32_t(k[i]) | k[i + 1] << 8 | k[i + 2] << 16 | uint32_t(k[i + 3]) << 24; };
    auto put = [&](size_t i, uint32_t v) { for (int b = 0; b < 4; ++b) k[i + b] = uint8_t(v >> (8 * b)); };
    put(20, 0);
    uint64_t s = 0;
    for (size_t i = 0; i < k.size(); i += 4) {
        s += word(i);
        if (s > 0xFFFFFFFFu) s = (s & 0xFFFFFFFFu) + 1;
    }
    put(20, ~uint32_t(s));
}

// A FAT32 card image with `files` ({name, bytes}) in its root directory.
static std::string MakeCard(const std::string& name, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files,
                            int cluster_kb = 0, int megabytes = 40) {
    const std::string path = kDir + name;
    std::remove(path.c_str());
    std::string err;
    if (!CreateCardImage(path, megabytes, &err, cluster_kb)) {
        std::printf("  can't make %s: %s\n", path.c_str(), err.c_str());
        return path;
    }
    FileDevice dev;
    dev.Open(path);
    Fat32 fs(dev);
    fs.Mount();
    for (const auto& [n, data] : files) fs.WriteFile("/" + n, data);
    return path;
}

struct Boot {
    std::string text;      // what the serial port said
    uint64_t traps = 0;
    bool ddr_matches = false;   // the Kickstart in the DDR3 = the image it should have loaded
};

// How much of the image never changes once Kickstart runs: the header, the code and
// the constants, up to its variables (__kick_data in sw/kickstart/kick.ld).
static size_t g_fixed_bytes = 0;

// A fresh machine with this flash and card; run until Kickstart's prompt (or
// `until`), at most `ms` of machine time.
static Boot Run(const std::string& flash, const std::string& card, const std::vector<uint8_t>& expect,
                const std::string& until = "> ", int ms = 300, const std::string& insert_later = "") {
    std::vector<std::string> args = {"boot_test", "--flash", flash};
    if (!card.empty()) { args.push_back("--sd"); args.push_back(card); }
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    Machine m(int(argv.size()), argv.data());
    m.Reset();
    Boot b;
    b.text = m.RunUntilSerial(until, ms);
    if (!insert_later.empty()) {
        m.InsertCard(insert_later);
        b.text += m.RunUntilSerial("> ", ms);
    }
    b.traps = m.Cpu().cpu.traps - m.Cpu().cpu.interrupts;   // exceptions (Kickstart uses interrupts)
    b.ddr_matches = !expect.empty();
    for (size_t i = 0; i < std::min(expect.size(), g_fixed_bytes) && b.ddr_matches; ++i) {
        uint8_t v = 0;
        b.ddr_matches = m.Cpu().PeekDdr(kKickBase + uint32_t(i), v) && v == expect[i];
    }
    return b;
}

static void Show(const Boot& b) {
    // The boot ROM's report (up to Kickstart's own words), indented.
    std::string s = b.text.substr(0, b.text.find("Hello from"));
    std::string out = "      | ";
    for (char c : s) {
        if (c == '\r') continue;
        out += c;
        if (c == '\n') out += "      | ";
    }
    std::printf("%s\n", out.c_str());
}

int main() {
    const std::vector<uint8_t> kick = ReadFile(kKick);
    Check(!kick.empty(), std::string("the Kickstart image is there (") + kKick + ")");
    ElfFile elf;
    elf.Load("build/sw/kickstart.elf", nullptr);
    g_fixed_bytes = elf.symbols.count("__kick_data") ? elf.symbols["__kick_data"] - kKickBase : 0;
    Check(g_fixed_bytes > 32 && g_fixed_bytes <= kick.size(),
          "its code and constants: the first " + std::to_string(g_fixed_bytes) + " bytes (then its variables)");
    const std::string flash = "build/flash.bin";

    // A different Kickstart for the card: version 0.99 in its header, so the
    // boot ROM's report says which one it loaded.
    std::vector<uint8_t> card_kick = kick;
    card_kick[4] = 99; card_kick[5] = 0; card_kick[6] = 0; card_kick[7] = 0;
    FixChecksum(card_kick);
    std::vector<uint8_t> bad_kick = card_kick;
    bad_kick[bad_kick.size() / 2] ^= 0x10;                  // one bit flipped in the middle

    std::printf("1. Flash only\n");
    Boot b = Run(flash, "", kick);
    Show(b);
    Check(Has(b.text, "SD card : none"), "no card: the boot ROM says so");
    Check(Has(b.text, "Flash   : JEDEC ID EF4018 (16 MB)"), "the flash's JEDEC ID read over SPI: EF4018, 16 MB");
    // The flash's Kickstart version, from the image's own header (major << 16 | minor).
    const std::string ver = std::to_string(kick[6] | kick[7] << 8) + "." + std::to_string(kick[4] | kick[5] << 8);
    Check(Has(b.text, "Kickstart " + ver + " from the flash: ") && Has(b.text, "checksum OK"),
          "Kickstart " + ver + " from the flash, checksum OK");
    Check(Has(b.text, "Kickstart " + ver + ", booted from the flash"), "Kickstart runs and knows where it came from");
    Check(b.ddr_matches, "fast RAM at 0x0780_0000 (its top 8 MB) holds the image's code and constants, byte for byte");
    Check(b.traps == 0, "no exceptions");

    std::printf("2. A card with a KICK file\n");
    std::string card = MakeCard("kick.img", {{"KICK", card_kick}});
    b = Run(flash, card, card_kick);
    Show(b);
    Check(Has(b.text, "SDHC, FAT32, a KICK file of"), "the card started (SDHC), FAT32 mounted, KICK found");
    Check(Has(b.text, "Kickstart 0.99 from the SD card") && Has(b.text, "checksum OK"), "the card's Kickstart (0.99) loaded, checksum OK");
    Check(!Has(b.text, "Flash   :"), "the flash wasn't needed");
    Check(Has(b.text, "booted from the SD card"), "Kickstart knows it came from the card");
    Check(b.ddr_matches, "the DDR3 holds the card's image (code and constants), byte for byte");
    Check(b.traps == 0, "no exceptions");

    std::printf("3. The same with 1 KB clusters (FAT32 needs 65,525 clusters or more: an 80 MB card)\n");
    card = MakeCard("kick1k.img", {{"README.TXT", std::vector<uint8_t>(5000, 'x')}, {"KICK", card_kick}}, 1, 80);
    b = Run(flash, card, card_kick);
    Check(Has(b.text, "Kickstart 0.99 from the SD card") && b.ddr_matches && Has(b.text, "booted from the SD card"),
          "another file first, 2 blocks a cluster: loaded and started");

    std::printf("4. A card without a KICK file\n");
    card = MakeCard("nokick.img", {{"README.TXT", std::vector<uint8_t>(100, 'x')}});
    b = Run(flash, card, kick);
    Show(b);
    Check(Has(b.text, "no KICK file on it"), "the card is searched: no KICK");
    Check(Has(b.text, "booted from the flash") && b.ddr_matches, "Kickstart from the flash instead");

    std::printf("5. A card with a damaged KICK file\n");
    card = MakeCard("badkick.img", {{"KICK", bad_kick}});
    b = Run(flash, card, kick);
    Show(b);
    Check(Has(b.text, "from the SD card") && Has(b.text, "checksum WRONG"), "one bit flipped: the checksum catches it");
    Check(Has(b.text, "booted from the flash") && b.ddr_matches, "Kickstart from the flash instead");

    std::printf("6. A card that isn't FAT32\n");
    {
        const std::string blank = kDir + "blank.img";
        std::FILE* f = std::fopen(blank.c_str(), "wb");
        const std::vector<uint8_t> zeros(1 << 20, 0);
        if (f) { std::fwrite(zeros.data(), 1, zeros.size(), f); std::fclose(f); }
        b = Run(flash, blank, kick);
        Show(b);
        Check(Has(b.text, "no partition table"), "a blank card: \"no partition table\"");
        Check(Has(b.text, "booted from the flash"), "Kickstart from the flash instead");
    }

    std::printf("7. A damaged flash, no card; then a card goes in\n");
    {
        std::vector<uint8_t> f = ReadFile(flash);
        f[0x800000 + 100] ^= 0x01;
        const std::string bad_flash = kDir + "bad_flash.bin";
        std::FILE* out = std::fopen(bad_flash.c_str(), "wb");
        if (out) { std::fwrite(f.data(), 1, f.size(), out); std::fclose(out); }
        card = MakeCard("kick.img", {{"KICK", card_kick}});
        b = Run(bad_flash, "", card_kick, "Insert an SD card", 300, card);
        Show(b);
        Check(Has(b.text, "from the flash") && Has(b.text, "checksum WRONG"), "the damaged flash: checksum wrong");
        Check(Has(b.text, "No Kickstart found. Insert an SD card with a KICK file."), "\"No Kickstart found\": waiting for a card");
        Check(Has(b.text, "booted from the SD card") && b.ddr_matches, "a card inserted: Kickstart from the card");
        Check(b.traps == 0, "no exceptions");
    }

    std::printf("8. An erased flash, no card\n");
    {
        const std::string erased = kDir + "erased.bin";
        std::FILE* out = std::fopen(erased.c_str(), "wb");
        if (out) std::fclose(out);                         // (an empty file: every byte reads 0xFF)
        b = Run(erased, "", {}, "Insert an SD card");
        Show(b);
        Check(Has(b.text, "Kickstart: empty (erased)") && Has(b.text, "No Kickstart found"), "\"empty (erased)\", waiting");
    }

    std::printf(g_failures ? "\nboot test: FAIL (%d)\n" : "\nboot test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
