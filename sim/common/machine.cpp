// ============================================================================
// Mirage 2000 — sim/common/machine.cpp
// ============================================================================
#include "machine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

Machine::Machine(int argc, char** argv) {
    ctx_ = new VerilatedContext;
    ctx_->commandArgs(argc, argv);
    top_ = new Vsystem_top{ctx_};
    root_ = top_->rootp;
    top_->clk = 0;
    top_->reset = 0;
    top_->sw = 0;
    top_->uart_rx = 1;                // an idle serial line is high
    top_->ahb_hready = 1;
    top_->sd_cd_n = 1;                // no card in the socket
    top_->sd_cmd_i = 1;               // (its wires: pulled up)
    top_->sd_dat_i = 15;
    top_->key_valid = 0;              // no keyboard or mouse events yet
    top_->mouse_valid = 0;
    top_->mouse_wheel = 0;
    top_->tablet_valid = 0;
    // The files around the machine (or the default build's):
    //   --program FILE    the boot ROM program, for the debugger
    //   --kickstart FILE  Kickstart's ELF, for the debugger's labels
    //   --flash FILE      the flash chip's contents (build/flash.bin: Kickstart at 8 MB)
    //   --sd FILE         a card in the SD socket (a disk image; default: none)
    std::string program = "build/sw/boot.elf", kick = "build/sw/kickstart.elf", flash = "build/flash.bin", sd;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--program") program = argv[i + 1];
        if (a == "--kickstart") kick = argv[i + 1];
        if (a == "--flash") flash = argv[i + 1];
        if (a == "--sd") sd = argv[i + 1];
    }
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--no-cpu") cpu_enabled_ = false;   // a test drives the AHB pins
    program_.Load(program, nullptr);  // (missing: no symbols, no ROM disassembly; the machine runs anyway)
    ElfFile k;
    if (k.Load(kick, nullptr))
        for (const auto& [addr, name] : k.labels) program_.labels.emplace(addr, name);
    if (!flash_.Load(flash))
        std::fprintf(stderr, "Lab bench: no flash image %s (the flash reads erased)\n", flash.c_str());
    if (!sd.empty() && !InsertCard(sd))
        std::fprintf(stderr, "Lab bench: can't open the SD card image %s\n", sd.c_str());
}

// One event onto Ida's pins (valid for the next rising edge). A big mouse move goes
// in steps of up to 127, like a USB mouse's reports.
void Machine::PutInput() {
    InputEvent& e = input_.front();
    next_input_ = cycles_ + kInputClocks;
    if (!e.mouse) {
        top_->key_valid = 1;
        top_->key_code = e.code;
        top_->key_down = e.down ? 1 : 0;
        input_.pop_front();
        return;
    }
    if (e.tablet) {
        top_->tablet_valid = 1;
        top_->tablet_x = uint16_t(std::clamp(e.dx, 0, 1919));
        top_->tablet_y = uint16_t(std::clamp(e.dy, 0, 1079));
        input_.pop_front();
        return;
    }
    if ((e.buttons & 7) != buttons_) {
        if (cycles_ < buttons_changed_ + kButtonClocks) {          // too soon after the last change: wait
            next_input_ = buttons_changed_ + kButtonClocks;
            return;
        }
        buttons_ = e.buttons & 7;
        buttons_changed_ = cycles_;
    }
    const int sx = std::clamp(e.dx, -127, 127), sy = std::clamp(e.dy, -127, 127), sw = std::clamp(e.wheel, -127, 127);
    top_->mouse_valid = 1;
    top_->mouse_dx = uint8_t(int8_t(sx));
    top_->mouse_dy = uint8_t(int8_t(sy));
    top_->mouse_buttons = e.buttons & 7;
    top_->mouse_wheel = uint8_t(int8_t(sw));
    e.dx -= sx;
    e.dy -= sy;
    e.wheel -= sw;
    if (e.dx == 0 && e.dy == 0 && e.wheel == 0) input_.pop_front();
}

bool Machine::InsertCard(const std::string& path) {
    if (path.empty()) sd_.Eject();
    const bool ok = path.empty() || sd_.Insert(path);
    top_->sd_cd_n = sd_.Present() ? 0 : 1;      // the socket's card-detect switch
    return ok;
}

Machine::~Machine() {
    top_->final();
    delete top_;
    delete ctx_;
}

void Machine::Reset() {
    top_->reset = 1;
    top_->ahb_hsel = 0;
    top_->ahb_htrans = 0;
    buttons_ = 0;
    buttons_changed_ = 0;
    mm_iris_.clear(); mm_bella_.clear(); mm_out_.clear(); mm_beats_.clear();
    mm_quiet_ = false;
    cpu_.Reset();
    for (int i = 0; i < 4; ++i) Tick();
    top_->reset = 0;
}

void Machine::StepInstruction(uint64_t limit) {
    const uint64_t done = cpu_.cpu.instret + cpu_.cpu.traps;
    cpu_.Resume();                    // (a breakpoint here doesn't stop the step)
    for (uint64_t i = 0; i < limit; ++i) {
        Tick();
        if (cpu_.cpu.instret + cpu_.cpu.traps != done || cpu_.cpu.sleeping || cpu_.at_breakpoint) break;
    }
}

uint32_t Machine::BusTransfer(bool write, uint32_t addr, int size, uint32_t wdata) {
    if (addr >= A25::kRomBase && addr < A25::kRomEnd) {    // the boot ROM: on the ROM port (reads only)
        top_->rom_haddr = addr;
        top_->rom_htrans = 2;
        Tick();
        top_->rom_htrans = 0;
        for (int n = 0; n < 100000; ++n) {
            const bool done = top_->rom_hready;
            const uint32_t r = top_->rom_hrdata;
            Tick();
            if (done) return r;
        }
        std::fprintf(stderr, "Machine: the ROM transfer at 0x%08x never ended\n", addr);
        return 0;
    }
    // The address phase: taken at the next edge.
    top_->ahb_hsel = 1;
    top_->ahb_htrans = 2;                         // NONSEQ
    top_->ahb_haddr = addr;
    top_->ahb_hwrite = write;
    top_->ahb_hsize = size == 1 ? 0 : size == 2 ? 1 : 2;
    top_->ahb_hready = 1;
    Tick();
    // The data phase: HWDATA now; the transfer ends at the first edge with HREADYOUT high.
    top_->ahb_hsel = 0;
    top_->ahb_htrans = 0;
    top_->ahb_hwdata = wdata << (8 * (addr & 3));
    for (int n = 0; n < 100000; ++n) {
        top_->ahb_hready = top_->ahb_hreadyout;
        const bool done = top_->ahb_hreadyout;
        const uint32_t r = top_->ahb_hrdata;
        Tick();
        if (done) return r;
    }
    std::fprintf(stderr, "Machine: the AHB transfer at 0x%08x never ended\n", addr);
    return 0;
}

bool Machine::DebugRead(uint32_t addr, int size, uint32_t& v) const {
    v = 0;
    for (int i = 0; i < size; ++i) {
        uint8_t b = 0;
        const uint32_t a = addr + uint32_t(i);
        bool ok = cpu_.PeekDdr(a, b);
        if (!ok && a >= 0xE8000000u && a < 0xE8000000u + Sdram::kWords * 4) {     // chip RAM
            b = uint8_t(chipram_.Peek((a - 0xE8000000u) >> 2) >> (8 * (a & 3)));
            ok = true;
        }
        if (!ok) {
            for (const auto& s : program_.segments)
                if (a >= s.addr && a - s.addr < s.bytes.size() && A25::OnOurPins(s.addr)) {
                    b = s.bytes[a - s.addr];
                    ok = true;
                }
        }
        if (!ok) return false;
        v |= uint32_t(b) << (8 * i);
    }
    return true;
}

std::string Machine::RunUntilSerial(const std::string& text, int max_ms) {
    std::string heard;
    for (int ms = 0; ms < max_ms; ++ms) {
        Run(uint64_t(kClockHz / 1000));
        heard += serial_.TakeReceived();
        if (heard.find(text) != std::string::npos) break;
    }
    return heard;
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
    m.Run(kClocksPerFrame);                     // warm up: the monitor locks, the boot program starts
    const auto t0 = Clock::now();
    const uint64_t c0 = m.Cycles(), i0 = m.Cpu().cpu.instret;
    double elapsed = 0;
    while (elapsed < seconds) {
        m.Run(kClocksPerLine * 100);
        elapsed = std::chrono::duration<double>(Clock::now() - t0).count();
    }
    const double hz = double(m.Cycles() - c0) / elapsed;
    std::printf("Simulated %.2f MHz master clock = %.1f%% of real time (%.1f pictures a second; the real "
                "machine: 60)\n", hz / 1e6, 100.0 * hz / kClockHz, hz / double(kClocksPerFrame));
    std::printf("CPU: %.2f million instructions a second (%s)\n",
                double(m.Cpu().cpu.instret - i0) / elapsed / 1e6,
                m.Cpu().cpu.sleeping ? "asleep in WFI" : "running");
    return 0;
}
