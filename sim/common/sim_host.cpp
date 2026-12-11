// ============================================================================
// Mirage 2000 — the simulation host (sim/common/sim_host.cpp)
// ============================================================================
#include "sim_host.h"

#include "machine.h"

using Seconds = std::chrono::duration<double>;

static constexpr uint64_t kBatch = 16'500;    // 10 lines: ~0.22 ms of hardware time per batch

SimHost::SimHost(int argc, char** argv, bool threaded) : argc_(argc), argv_(argv), threaded_(threaded) {
    if (threaded_) {
        // The Machine is built on the sim thread, which then owns it.
        thread_ = std::thread(&SimHost::ThreadMain, this);
    } else {
        m_ = std::make_unique<Machine>(argc_, argv_);
        m_->Reset();
        anchor_time_ = last_publish_ = Clock::now();
        anchor_cycles_ = m_->Cycles();
    }
}

SimHost::~SimHost() {
    quit_ = true;
    if (thread_.joinable()) thread_.join();
}

void SimHost::ThreadMain() {
    m_ = std::make_unique<Machine>(argc_, argv_);
    m_->Reset();
    anchor_time_ = last_publish_ = Clock::now();
    anchor_cycles_ = m_->Cycles();
    while (!quit_) Step(true, false);
    m_.reset();
}

void SimHost::Pump(double budget_seconds) {
    const auto deadline = Clock::now() + std::chrono::duration_cast<Clock::duration>(Seconds(budget_seconds));
    while (Clock::now() < deadline)
        if (!Step(false, false)) break;
    Step(false, true);                     // the GUI draws next: give it the latest state
}

bool SimHost::Step(bool may_sleep, bool force_publish) {
    Machine& m = *m_;

    // 1. Pick up the user's latest wishes (and consume the one-shot requests).
    UiControls c;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        c = controls_;
        controls_.reset_pressed = false;
        controls_.step_clocks = 0;
    }
    m.SetSwitches(uint8_t(c.switches));
    if (c.reset_pressed) m.Reset();

    // 2. Run the clock (or carry out a step request while paused).
    const bool acted = c.step_clocks > 0 || c.reset_pressed;
    bool more = true;
    if (c.running) {
        m.Run(kBatch);
    } else if (c.step_clocks > 0) {
        m.Run(c.step_clocks);
    } else if (!acted) {
        if (may_sleep) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        more = false;
    }

    // 3. Throttle: never let simulated time get ahead of real time. (Not a worry
    //    yet: the lab bench simulates 720p far slower than real time.)
    auto now = Clock::now();
    if (c.running && c.throttle) {
        const double sim_s = double(m.Cycles() - anchor_cycles_) / kClockHz;
        const double wall_s = Seconds(now - anchor_time_).count();
        if (sim_s > wall_s) {
            if (may_sleep) std::this_thread::sleep_for(Seconds(sim_s - wall_s));
            more = false;
        } else if (wall_s - sim_s > 0.1) {
            anchor_time_ = now;                  // fallen behind: don't sprint to "catch up"
            anchor_cycles_ = m.Cycles();
        }
    } else {
        anchor_time_ = now;
        anchor_cycles_ = m.Cycles();
    }

    // 4. Publish: at most ~60x/s, but at once after a step or a reset.
    if (!force_publish && !acted && Seconds(Clock::now() - last_publish_).count() < 0.015) return more;
    last_publish_ = Clock::now();
    work_snap_.cycles = m.Cycles();
    work_snap_.led = m.Led();
    work_snap_.monitor = m.Screen().Status();
    work_snap_.beam_x = m.Screen().BeamColumn();
    work_snap_.beam_y = m.Screen().BeamRow();

    std::lock_guard<std::mutex> lock(mtx_);
    std::swap(snapshot_, work_snap_);
    // The picture: completed frames while running; the frame in progress while paused.
    if (!c.running && c.show_live_frame) {
        if (published_live_at_ != m.Cycles()) {
            published_live_at_ = m.Cycles();
            picture_.pixels = m.Screen().LiveFrame();
            picture_.w = m.Screen().Width();
            picture_.h = m.Screen().Height();
            ++picture_serial_;
        }
    } else if (m.Screen().FrameSerial() != published_frame_) {
        published_frame_ = m.Screen().FrameSerial();
        published_live_at_ = ~0ull;
        picture_.pixels = m.Screen().Frame();
        picture_.w = m.Screen().Width();
        picture_.h = m.Screen().Height();
        ++picture_serial_;
    }
    return more;
}

bool SimHost::Exchange(UiControls& controls, UiSnapshot& snap, Picture& pic) {
    bool new_picture = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        snap = snapshot_;
        // Hand over our settings; ADD our one-shot requests to any not yet consumed.
        const uint64_t steps = controls_.step_clocks + controls.step_clocks;
        const bool rst = controls_.reset_pressed || controls.reset_pressed;
        controls_ = controls;
        controls_.step_clocks = steps;
        controls_.reset_pressed = rst;
        controls.step_clocks = 0;
        controls.reset_pressed = false;
        if (picture_serial_ != shown_picture_) {
            shown_picture_ = picture_serial_;
            pic = picture_;
            new_picture = true;
        }
    }

    // Speed meters (twice a second).
    const double since = Seconds(Clock::now() - speed_t0_).count();
    if (since >= 0.5) {
        speed_hz_ = double(snap.cycles - speed_cycles0_) / since;
        picture_hz_ = double(snap.monitor.frames - speed_frames0_) / since;
        speed_cycles0_ = snap.cycles;
        speed_frames0_ = snap.monitor.frames;
        speed_t0_ = Clock::now();
    }
    snap.speed_hz = speed_hz_;
    snap.picture_hz = picture_hz_;
    return new_picture;
}
