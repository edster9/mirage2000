// ============================================================================
// Mirage 2000 — make test-video (sim/test/video_test.cpp)
// ============================================================================
// The video output, checked through the pins like a monitor would see it:
//   1. the monitor locks onto 1920 x 1080 at 60 Hz (CEA-861 timing, sync +/+);
//   2. every pixel of every test pattern equals a reference worked out here in
//      C++ from the patterns' descriptions (test_pattern.v's header), not from
//      the Verilog: two independent descriptions of the same picture;
//   3. the heartbeat LED blinks once a second.
// ============================================================================
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "machine.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}

static uint32_t Rgb(int r, int g, int b) { return 0xFF000000u | uint32_t(r) << 16 | uint32_t(g) << 8 | uint32_t(b); }

// What pattern `sel` puts at (x, y) in frame number `frame`.
static uint32_t Reference(int sel, int x, int y, int frame) {
    switch (sel) {
        case 0: {                                         // 8 color bars of 240 pixels
            static const uint32_t kBars[8] = {Rgb(255, 255, 255), Rgb(255, 255, 0), Rgb(0, 255, 255), Rgb(0, 255, 0),
                                              Rgb(255, 0, 255), Rgb(255, 0, 0), Rgb(0, 0, 255), Rgb(0, 0, 0)};
            return kBars[x / 240];
        }
        case 1: {                                         // ramps: 256 steps of 4 px in the middle 1024
            const int level = x < 448 ? 0 : x >= 1472 ? 255 : (x - 448) / 4;
            const int band = y / 270;                     // red, green, blue, gray
            return Rgb(band == 0 || band == 3 ? level : 0, band == 1 || band == 3 ? level : 0,
                       band == 2 || band == 3 ? level : 0);
        }
        case 2: {                                         // geometry
            const bool edge = x == 0 || x == 1919 || y == 0 || y == 1079;
            const bool cross = x == 959 || x == 960 || y == 539 || y == 540;
            const int d2 = (x - 960) * (x - 960) + (y - 540) * (y - 540);
            const bool circle = std::abs(d2 - 480 * 480) <= 960;
            const bool grid = x % 120 == 0 || y % 120 == 0;
            if (edge || cross || circle) return Rgb(255, 255, 255);
            if (grid) return Rgb(96, 112, 160);
            return Rgb(0, 16, 64);
        }
        case 3: {                                         // fine detail
            const int v = x < 960 ? (x ^ y) & 1 : y < 540 ? x & 1 : y & 1;
            return v ? Rgb(255, 255, 255) : Rgb(0, 0, 0);
        }
        case 4: {                                         // animated
            const int r = ((x >> 1) + 2 * frame) & 255;
            const int g = ((y >> 1) - frame) & 255;
            return Rgb(r, g, r ^ g);
        }
        case 5: return Rgb(255, 0, 0);
        case 6: return Rgb(0, 255, 0);
        default: return Rgb(0, 0, 255);
    }
}

// Compare the monitor's last frame with the reference; returns the mismatches.
static int Compare(const Monitor& mon, int sel, int frame, int* first_x, int* first_y) {
    int bad = 0;
    for (int y = 0; y < 1080; ++y)
        for (int x = 0; x < 1920; ++x)
            if (mon.Frame()[size_t(y) * 1920 + x] != Reference(sel, x, y, frame)) {
                if (!bad) { *first_x = x; *first_y = y; }
                ++bad;
            }
    return bad;
}

int main(int argc, char** argv) {
    // No CPU: nothing switches Iris on, so the test pattern goes straight through it.
    std::vector<std::string> args(argv, argv + argc);
    args.push_back("--no-cpu");
    std::vector<char*> av;
    for (auto& a : args) av.push_back(a.data());
    Machine m(int(av.size()), av.data());
    m.Reset();

    std::printf("The picture's timing\n");
    m.Run(3 * kClocksPerFrame);
    const MonitorStatus& st = m.Screen().Status();
    Check(st.state == MonitorStatus::Locked, "the monitor locks: " + st.Describe());
    Check(st.mode && st.mode->h_active == 1920 && st.mode->v_active == 1080, "the mode is 1920 x 1080");
    Check(st.h_total == 2200 && st.v_total == 1125, "2200 clocks a line, 1125 lines a frame");
    Check(!st.hsync_neg && !st.vsync_neg, "both sync pulses positive (HD modes)");
    Check(std::fabs(st.v_freq_hz - 60.0) < 0.001 && std::fabs(st.h_freq_hz - 67500.0) < 0.5,
          "60.000 Hz frames, 67.500 kHz lines");

    std::printf("Every pixel of every test pattern\n");
    static const char* kNames[8] = {"color bars", "ramps", "geometry", "fine detail", "animated",
                                    "solid red", "solid green", "solid blue"};
    for (int sel = 0; sel < 8; ++sel) {
        m.SetSwitches(uint8_t(sel));
        m.Run(2 * kClocksPerFrame);                 // a whole frame drawn with the new switches
        int fx = 0, fy = 0, bad = 0;
        if (sel != 4) {
            bad = Compare(m.Screen(), sel, 0, &fx, &fy);
        } else {
            // The animation depends on the hardware's frame counter: read the frame
            // number off pixel (0, 0) (its green is 0 - frame), check that it
            // explains the whole picture, then that the next picture is exactly
            // the next frame.
            const int g00 = int((m.Screen().Frame()[0] >> 8) & 255);
            int frame = (256 - g00) & 255;
            if (Compare(m.Screen(), 4, frame, &fx, &fy) != 0) frame = -1;
            Check(frame >= 0, "animated: the picture is a frame of the animation");
            m.Run(kClocksPerFrame);
            bad = frame < 0 ? 1 : Compare(m.Screen(), 4, (frame + 1) & 255, &fx, &fy);
        }
        char what[120];
        if (bad) std::snprintf(what, sizeof what, "%s: %d pixels differ (first at x=%d y=%d)", kNames[sel], bad, fx, fy);
        else std::snprintf(what, sizeof what, "%s: all 2,073,600 pixels as expected", kNames[sel]);
        Check(bad == 0, what);
    }

    std::printf("The heartbeat\n");
    int flips = 0;
    bool last = m.Led();
    for (int ms = 0; ms < 2100; ++ms) {             // 2.1 seconds: 4 changes
        m.Run(uint64_t(kClockHz / 1000));
        if (m.Led() != last) { ++flips; last = m.Led(); }
    }
    Check(flips == 4, "the LED changes every half second (" + std::to_string(flips) + " changes in 2.1 s)");

    std::printf(g_failures ? "\nvideo test: FAIL (%d)\n" : "\nvideo test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
