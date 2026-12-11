// ============================================================================
// Mirage 2000 — the simulation host (sim/common/sim_host.h)
// ============================================================================
// Runs the Machine for a GUI, in one of two ways (as on the Mirage 64):
//
//   THREADED (the native lab bench)
//
//     SIM THREAD                          GUI THREAD
//     owns the Machine                    owns the window + panels
//     ticks the clock in batches          60x/s: Exchange(), then draw
//          │                                     │
//          └──── mailbox (mutex-protected) ──────┘
//                controls  →  sim     (run/pause, switches, steps, reset)
//                snapshot  →  GUI     (LED, monitor status, speed ...)
//                picture   →  GUI     (last complete frame, or the frame in progress when paused)
//
//     Drawing never steals time from the hardware: the simulation has a CPU
//     core to itself.
//
//   SINGLE-THREADED (a browser without shared memory, one day)
//
//     The GUI calls Pump(budget) once per frame: the same simulation loop runs
//     for that long, then the panels are drawn.
// ============================================================================
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "ui.h"

// The monitor picture handed to the GUI.
struct Picture {
    std::vector<uint32_t> pixels;     // ARGB, w x h
    int w = 1920, h = 1080;
};

class SimHost {
public:
    SimHost(int argc, char** argv, bool threaded);
    ~SimHost();
    SimHost(const SimHost&) = delete;
    SimHost& operator=(const SimHost&) = delete;

    // GUI side, once per frame. Hands over `controls` (one-shot requests such as
    // steps, reset and typed bytes are consumed), takes the newest snapshot (with
    // the measured speeds filled in), the picture if a new one is ready (returns
    // true), and the bytes the Mirage 2000 sent over serial.
    bool Exchange(UiControls& controls, UiSnapshot& snap, Picture& pic, std::string& received);

    // Single-threaded mode: simulate for up to `budget` seconds of wall time.
    void Pump(double budget_seconds);

private:
    using Clock = std::chrono::steady_clock;

    void ThreadMain();
    // One round: pick up controls, run a batch (or carry out steps), throttle,
    // publish. Returns false when there is nothing more to do right now.
    bool Step(bool may_sleep, bool force_publish);

    int argc_;
    char** argv_;
    bool threaded_;

    // ---- The mailbox (only touched while holding mtx_) --------------------
    std::mutex mtx_;
    UiControls controls_;             // GUI writes, sim reads
    UiSnapshot snapshot_;             // sim writes, GUI reads
    Picture picture_;                 // sim writes, GUI reads
    uint64_t picture_serial_ = 0;
    std::string serial_out_;          // sim writes (received from the Mirage 2000), GUI takes
    std::atomic<bool> quit_{false};

    // ---- Simulation side (sim thread / Pump only) ---------------------------
    std::unique_ptr<Machine> m_;
    Clock::time_point anchor_time_;
    uint64_t anchor_cycles_ = 0;
    uint64_t published_frame_ = ~0ull, published_live_at_ = ~0ull;
    Clock::time_point last_publish_;
    UiSnapshot work_snap_;            // filled outside the lock, then swapped in
    uint64_t stop_serial_ = 0;
    void FillCpu(Machine& m);         // the CPU's part of the snapshot
    std::thread thread_;

    // ---- GUI side (Exchange only) ---------------------------------------------
    uint64_t shown_picture_ = 0, seen_stop_serial_ = 0;
    Clock::time_point speed_t0_ = Clock::now();
    uint64_t speed_cycles0_ = 0, speed_frames0_ = 0, speed_instr0_ = 0;
    double speed_hz_ = 0, picture_hz_ = 0, mips_ = 0;
};
