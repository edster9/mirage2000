// ============================================================================
// Mirage 2000 — mkcard: make an SD card image (sim/tools/mkcard.cpp)
// ============================================================================
//   mkcard IMAGE MEGABYTES [NAME=FILE ...]
//
// A new FAT32 card image (partitioned like a PC formats a card), with each FILE
// from the PC copied onto the card's root directory as NAME. For example, a
// card that boots its own Kickstart:
//
//   mkcard build/sd.img 64 KICK=build/sw/kickstart.kick
//
// (The FAT32 code is the Mirage 64's, sim/common/fat32.cpp.)
// ============================================================================
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "fat32.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: mkcard IMAGE MEGABYTES [NAME=FILE ...]\n");
        return 2;
    }
    const std::string path = argv[1];
    const int mb = std::atoi(argv[2]);
    std::remove(path.c_str());
    std::string err;
    if (!CreateCardImage(path, mb, &err)) {
        std::fprintf(stderr, "mkcard: %s\n", err.c_str());
        return 1;
    }
    FileDevice dev;
    if (!dev.Open(path)) return 1;
    Fat32 fs(dev);
    if (!fs.Mount()) {
        std::fprintf(stderr, "mkcard: %s\n", fs.Error().c_str());
        return 1;
    }
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        const size_t eq = a.find('=');
        if (eq == std::string::npos) {
            std::fprintf(stderr, "mkcard: %s: expected NAME=FILE\n", a.c_str());
            return 2;
        }
        std::vector<uint8_t> data;
        std::FILE* f = std::fopen(a.substr(eq + 1).c_str(), "rb");
        if (!f) {
            std::fprintf(stderr, "mkcard: can't read %s\n", a.substr(eq + 1).c_str());
            return 1;
        }
        int c;
        while ((c = std::fgetc(f)) != EOF) data.push_back(uint8_t(c));
        std::fclose(f);
        if (!fs.WriteFile("/" + a.substr(0, eq), data)) {
            std::fprintf(stderr, "mkcard: %s: %s\n", a.substr(0, eq).c_str(), fs.Error().c_str());
            return 1;
        }
        std::printf("  /%s  (%zu bytes)\n", a.substr(0, eq).c_str(), data.size());
    }
    std::printf("Card image: %s, %d MB, FAT32\n", path.c_str(), mb);
    return 0;
}
