// ============================================================================
// Mirage 2000 — the virtual machine on the lab bench (sim/common/machine.h)
// ============================================================================
// Machine = the Verilated hardware (Vsystem_top, "the motherboard") + everything
// plugged into its pins: for now a monitor and three switches, more with every
// phase (the CPU's stand-in, memories, a serial adapter, an SD card ...).
// Shared by every front-end (the lab bench window, the headless tools, the
// tests); they only differ in how they draw and loop.
//
// The rule (ROADMAP.md, "the pin boundary"): the lab bench talks to the
// computer ONLY through system_top's pins, like lab equipment.
// ============================================================================
#pragma once

#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>

#include "Vsystem_top.h"
#include "Vsystem_top___024root.h"   // (for the falling-edge shortcut below)
#include "monitor.h"
#include "verilated.h"

// The master clock: the pixel clock of 1280 x 720 at 60 Hz (CEA-861).
constexpr double kClockHz = 74'250'000.0;
// The picture's timing, in master clocks (video_timing.v).
constexpr uint64_t kClocksPerLine = 1650;
constexpr uint64_t kClocksPerFrame = 1650 * 750;

// ---------------------------------------------------------------------------
// Skipping the falling-edge eval() (the Mirage 64's performance pass: ~15%)
// ---------------------------------------------------------------------------
// Nothing in the machine happens on the clock's FALLING edge, but Verilator
// needs an eval() there anyway: it finds a rising edge by comparing clk with
// the value it remembered at the previous eval(). We can instead set that
// remembered value to 0 ourselves and call eval() once per clock.
// The remembered values are Verilator internals, so this only switches on if
// they exist under these names (a newer Verilator may rename them: then the
// normal two eval() calls are used, automatically). There are TWO copies of
// the remembered clock: setting only one stops the clock altogether (found
// the hard way on Day 2: a black screen and an LED that never blinked).
template <typename R, typename = void>
struct CanSkipFallingEdge : std::false_type {};
template <typename R>
struct CanSkipFallingEdge<R, std::void_t<decltype(std::declval<R&>().__Vtrigprevexpr___TOP__clk__0),
                                         decltype(std::declval<R&>().__Vtrigprevexpr___TOP__clk__1)>>
    : std::true_type {};

class Machine {
public:
    Machine(int argc, char** argv);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    // Hold reset for a few clocks, then release (the reset button).
    void Reset();

    // ------------------------------------------------------------------------
    // One clock cycle, then let everything on the pins react.
    // ------------------------------------------------------------------------
    inline void Tick() {
        top_->clk = 0;
        if constexpr (CanSkipFallingEdge<Vsystem_top___024root>::value) {
            root_->__Vtrigprevexpr___TOP__clk__0 = 0;    // "clk was 0 at the last eval()"
            root_->__Vtrigprevexpr___TOP__clk__1 = 0;    // (Verilator keeps two copies: both)
        } else {
            top_->eval();
        }
        top_->clk = 1;
        top_->eval();         // rising edge: every `always @(posedge clk)` block runs
        ++cycles_;
        // The monitor watches the video pins.
        monitor_.Sample(top_->vid_hsync, top_->vid_vsync, top_->vid_r, top_->vid_g, top_->vid_b);
    }

    void Run(uint64_t n) {
        for (uint64_t i = 0; i < n; ++i) Tick();
    }

    // ---- The pins and what's plugged into them ----
    void SetSwitches(uint8_t sw) { top_->sw = sw & 7; }
    uint8_t Switches() const { return top_->sw; }
    bool Led() const { return top_->led; }
    const Monitor& Screen() const { return monitor_; }
    uint64_t Cycles() const { return cycles_; }

private:
    VerilatedContext* ctx_ = nullptr;
    Vsystem_top* top_ = nullptr;
    Vsystem_top___024root* root_ = nullptr;
    uint64_t cycles_ = 0;
    Monitor monitor_{kClockHz};
};

// ---------------------------------------------------------------------------
// Headless tools (no window): `--screenshot`, `--bench`.
// ---------------------------------------------------------------------------
// Show `frames` complete pictures (after the monitor locks on) with the switches at
// `switches`, then save the monitor's
// picture as a PPM file. Returns the process exit code.
int RunScreenshot(int argc, char** argv, const std::string& path, int frames, int switches);
// Measure the simulation's speed (master clocks per second) for `seconds`.
int RunBenchmark(int argc, char** argv, double seconds, int switches);
// Save 0xAARRGGBB pixels as a PPM file (the simplest picture format there is).
bool SavePpm(const std::string& path, const uint32_t* px, int w, int h);
