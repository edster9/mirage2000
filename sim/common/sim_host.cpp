// ============================================================================
// Mirage 2000 — the simulation host (sim/common/sim_host.cpp)
// ============================================================================
#include "sim_host.h"

#include "machine.h"
#include "rv32_disasm.h"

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
        controls_.step_instr = 0;
        controls_.serial_in.clear();
        controls_.input.clear();
    }
    for (const InputEvent& e : c.input) m.Input(e);
    m.SetSwitches(uint8_t(c.switches));
    m.Serial().flow_control = c.serial_flow_control;
    if (!c.serial_in.empty()) m.Serial().Send(c.serial_in);
    m.Cpu().breakpoints = c.breakpoints;
    if (c.reset_pressed) m.Reset();

    // 2. Run the clock (or carry out step requests while paused).
    const bool acted = c.step_clocks > 0 || c.step_instr > 0 || c.reset_pressed;
    bool more = true, stopped = false;
    if (c.running) {
        if (m.Cpu().at_breakpoint) m.Cpu().Resume();     // (running again: past the breakpoint)
        m.RunUntilBreak(kBatch);
        if (m.Cpu().at_breakpoint) {
            stopped = true;
            ++stop_serial_;
            more = false;
        }
    } else if (c.step_clocks > 0) {
        m.Run(c.step_clocks);
    } else if (c.step_instr > 0) {
        for (int i = 0; i < c.step_instr; ++i) m.StepInstruction();
    } else if (!acted) {
        if (may_sleep) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        more = false;
    }
    const std::string said = m.Serial().TakeReceived();

    // 3. Throttle: never let simulated time get ahead of real time. (Not a worry
    //    yet: the lab bench simulates 1080p far slower than real time.)
    auto now = Clock::now();
    if (c.running && c.throttle && !stopped) {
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

    // 4. Publish: at most ~60x/s, but at once after a step, a reset or a stop.
    if (!force_publish && !acted && !stopped && Seconds(Clock::now() - last_publish_).count() < 0.015) {
        if (!said.empty()) {
            std::lock_guard<std::mutex> lock(mtx_);
            serial_out_ += said;
        }
        return more;
    }
    last_publish_ = Clock::now();
    work_snap_.cycles = m.Cycles();
    work_snap_.led = m.Led();
    work_snap_.leds = m.Leds();
    work_snap_.monitor = m.Screen().Status();
    work_snap_.beam_x = m.Screen().BeamColumn();
    work_snap_.beam_y = m.Screen().BeamRow();
    work_snap_.serial_sent = m.Serial().bytes_sent;
    work_snap_.serial_received = m.Serial().bytes_received;
    work_snap_.serial_errors = m.Serial().framing_errors;
    work_snap_.serial_queued = m.Serial().Queued();
    work_snap_.serial_paused = m.Serial().Paused();
    FillCpu(m);
    work_snap_.stop_serial = stop_serial_;

    std::lock_guard<std::mutex> lock(mtx_);
    serial_out_ += said;
    if (stopped) controls_.running = false;      // a breakpoint pauses the machine
    std::swap(snapshot_, work_snap_);
    // The picture: completed frames while running; the frame in progress while paused.
    const bool paused = !c.running || stopped;
    if (paused && c.show_live_frame) {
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

// The CPU's registers, and a disassembly from around the PC.
void SimHost::FillCpu(Machine& m) {
    const Rv32& cpu = m.Cpu().cpu;
    UiSnapshot::Cpu& v = work_snap_.cpu;
    v.pc = cpu.pc;
    for (int i = 0; i < 32; ++i) v.x[i] = cpu.x[i];
    for (int i = 0; i < 32; ++i) v.f[i] = cpu.f[i];
    v.fflags = cpu.fflags;
    v.frm = cpu.frm;
    v.priv = cpu.priv;
    v.sleeping = cpu.sleeping;
    v.at_breakpoint = m.Cpu().at_breakpoint;
    v.waiting = m.Cpu().Waiting();
    v.instret = cpu.instret;
    v.cycles = cpu.cycles;
    v.traps = cpu.traps;
    v.ahb_transfers = m.Cpu().ahb_transfers;
    v.last_trap_cause = cpu.last_trap_cause;
    v.last_trap_pc = cpu.last_trap_pc;
    v.last_trap_tval = cpu.last_trap_tval;
    cpu.PeekCsr(0x300, v.mstatus);
    cpu.PeekCsr(0x305, v.mtvec);
    cpu.PeekCsr(0x341, v.mepc);
    cpu.PeekCsr(0x342, v.mcause);
    cpu.PeekCsr(0x343, v.mtval);
    cpu.PeekCsr(0x304, v.mie);
    cpu.PeekCsr(0x344, v.mip);

    const ElfFile& prog = m.Program();
    work_snap_.pc_label = prog.Describe(cpu.pc);
    // Instructions have two lengths, so "the one before the PC" is ambiguous. Start at
    // the function the PC is in (if it began recently) and decode forward; if that
    // doesn't land exactly on the PC, start at the PC itself.
    auto decode_from = [&](uint32_t start, bool& hit_pc) {
        std::vector<UiSnapshot::Line> lines;
        hit_pc = false;
        uint32_t a = start;
        for (int n = 0; n < 40 && lines.size() < 24; ++n) {
            uint32_t bits;
            if (!m.DebugRead(a, 4, bits) && !m.DebugRead(a, 2, bits)) break;
            if (a == cpu.pc) hit_pc = true;
            int len = 4;
            UiSnapshot::Line l;
            l.addr = a;
            l.text = DisassembleRv32(bits, a, &len);
            auto it = prog.labels.find(a);
            if (it != prog.labels.end()) l.label = it->second;
            lines.push_back(std::move(l));
            a += uint32_t(len);
        }
        return lines;
    };
    uint32_t start = cpu.pc;
    auto it = prog.labels.upper_bound(cpu.pc);
    if (it != prog.labels.begin()) {
        --it;
        if (cpu.pc - it->first <= 48) start = it->first;
    }
    bool hit = false;
    work_snap_.disasm = decode_from(start, hit);
    if (!hit && start != cpu.pc) work_snap_.disasm = decode_from(cpu.pc, hit);
}

bool SimHost::Exchange(UiControls& controls, UiSnapshot& snap, Picture& pic, std::string& received) {
    bool new_picture = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        snap = snapshot_;
        // The CPU stopped by itself (a breakpoint): follow it.
        if (snap.stop_serial != seen_stop_serial_) {
            seen_stop_serial_ = snap.stop_serial;
            controls.running = false;
        }
        // Hand over our settings; ADD our one-shot requests to any not yet consumed.
        const uint64_t steps = controls_.step_clocks + controls.step_clocks;
        const int instrs = controls_.step_instr + controls.step_instr;
        const bool rst = controls_.reset_pressed || controls.reset_pressed;
        const std::string typed = controls_.serial_in + controls.serial_in;
        std::vector<InputEvent> input = std::move(controls_.input);
        input.insert(input.end(), controls.input.begin(), controls.input.end());
        controls_ = controls;
        controls_.step_clocks = steps;
        controls_.step_instr = instrs;
        controls_.reset_pressed = rst;
        controls_.serial_in = typed;
        controls_.input = std::move(input);
        controls.step_clocks = 0;
        controls.step_instr = 0;
        controls.reset_pressed = false;
        controls.serial_in.clear();
        controls.input.clear();
        received.clear();
        received.swap(serial_out_);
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
        mips_ = double(snap.cpu.instret - speed_instr0_) / since / 1e6;
        speed_cycles0_ = snap.cycles;
        speed_frames0_ = snap.monitor.frames;
        speed_instr0_ = snap.cpu.instret;
        speed_t0_ = Clock::now();
    }
    snap.speed_hz = speed_hz_;
    snap.picture_hz = picture_hz_;
    snap.cpu_mips = mips_;
    return new_picture;
}
