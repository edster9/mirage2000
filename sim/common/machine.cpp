// ============================================================================
// Mirage 2000 — sim/common/machine.cpp
// ============================================================================
#include "machine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

Machine::Machine(int argc, char** argv) {
    ctx_ = new VerilatedContext;
    ctx_->commandArgs(argc, argv);
    top_ = new Vsystem_top{ctx_};
    root_ = top_->rootp;
    top_->clk = 0;
    top_->reset = 0;
    top_->sw = 0;
}

Machine::~Machine() {
    top_->final();
    delete top_;
    delete ctx_;
}

void Machine::Reset() {
    top_->reset = 1;
    for (int i = 0; i < 4; ++i) Tick();
    top_->reset = 0;
}

// ----------------------------------------------------------------------------
// Headless tools
// ----------------------------------------------------------------------------
bool SavePpm(const std::string& path, const uint32_t* px, int w, int h) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        const unsigned char rgb[3] = {uint8_t(px[i] >> 16), uint8_t(px[i] >> 8), uint8_t(px[i])};
        std::fwrite(rgb, 1, 3, f);
    }
    std::fclose(f);
    return true;
}

int RunScreenshot(int argc, char** argv, const std::string& path, int frames, int switches) {
    Machine m(argc, argv);
    m.SetSwitches(uint8_t(switches));
    m.Reset();
    // A monitor needs a few frames to lock onto the signal, and the first frame it
    // shows after locking is still black (it only paints once locked). So: run
    // until it has shown `frames` complete pictures after that (at most 10 seconds).
    const Monitor& mon = m.Screen();
    for (int f = 0; f < 600 && mon.FrameSerial() < uint64_t(std::max(frames, 1)) + 1; ++f) m.Run(kClocksPerFrame);
    std::printf("Monitor: %s\n", mon.Status().Describe().c_str());
    if (mon.Status().state != MonitorStatus::Locked) return 1;
    if (!SavePpm(path, mon.Frame().data(), mon.Width(), mon.Height())) {
        std::fprintf(stderr, "can't write %s\n", path.c_str());
        return 1;
    }
    std::printf("Saved %s (%dx%d)\n", path.c_str(), mon.Width(), mon.Height());
    return 0;
}

int RunBenchmark(int argc, char** argv, double seconds, int switches) {
    using Clock = std::chrono::steady_clock;
    Machine m(argc, argv);
    m.SetSwitches(uint8_t(switches));
    m.Reset();
    m.Run(kClocksPerFrame);                     // warm up: the monitor locks
    const auto t0 = Clock::now();
    const uint64_t c0 = m.Cycles();
    double elapsed = 0;
    while (elapsed < seconds) {
        m.Run(kClocksPerLine * 100);
        elapsed = std::chrono::duration<double>(Clock::now() - t0).count();
    }
    const double hz = double(m.Cycles() - c0) / elapsed;
    std::printf("Simulated %.2f MHz master clock = %.1f%% of real time (%.1f pictures a second; the real "
                "machine: 60)\n", hz / 1e6, 100.0 * hz / kClockHz, hz / double(kClocksPerFrame));
    return 0;
}
