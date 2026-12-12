// ============================================================================
// Mirage 2000 — lab bench panels (sim/common/ui.h)
// ============================================================================
// The Dear ImGui panels (the Mirage 64's lab bench, brought over and trimmed to
// what Phase 0's machine has: a monitor, three switches, an LED).
// The panels never touch the Machine directly: they read a Snapshot (what the
// machine is doing) and edit Controls (what the user wants). That boundary is
// shaped like a debug protocol: one day the same panels could talk to the real
// board through a debug link, by filling the same Snapshot from the hardware.
// ============================================================================
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "imgui.h"
#include "machine.h"
#include "monitor.h"
#include "terminal.h"

// What the user wants (written by the panels).
struct UiControls {
    // Clock
    bool running = true;          // clock running?
    bool throttle = true;         // limit to real hardware speed?
    bool reset_pressed = false;   // reset button clicked (one-shot)
    int switches = 0;             // the 3 board switches (0..7): the test pattern
    uint64_t step_clocks = 0;     // one-shot, while paused: run this many master clocks
    int step_instr = 0;           // one-shot, while paused: run this many CPU instructions

    // The CPU debugger
    std::vector<uint32_t> breakpoints;   // stop BEFORE an instruction at one of these addresses

    // Serial terminal
    std::string serial_in;        // one-shot: typed/pasted bytes to send to the Mirage 2000
    bool serial_flow_control = true;   // the adapter obeys the Mirage 2000's RTS ("pause!") wire

    // The keyboard and the mouse (Ida). The mouse: over the picture, your pointer's place
    // goes to Ida as a tablet's. The keyboard: a click on the picture gives it to the
    // Mirage 2000; a click anywhere else (or F12) gives it back.
    std::vector<InputEvent> input;   // one-shot: key and mouse events for the Mirage 2000
    bool keyboard_request = false;   // one-shot (panels -> main loop): the picture was clicked
    bool keyboard_release = false;   // one-shot (panels -> main loop): something else was clicked
    bool keyboard_captured = false;  // (main loop -> panels) typing goes to the Mirage 2000 now
    bool pic_hovered = false;        // (panels -> main loop) the pointer is over the picture
    float pic_x = 0, pic_y = 0, pic_w = 0, pic_h = 0;   // where the picture is drawn

    // Video
    bool show_live_frame = true;  // when paused: show the half-drawn frame + the beam

    // Computer view: just the Mirage 2000's screen, filling the window (else: the lab bench)
    bool computer_view = false;

    // Lab bench layout (remembered in the layout file)
    int video_scale = 0;          // the monitor panel: 0 = fit the panel, 1 or 2 = whole-number scale
    float ui_scale = 1.0f;        // interface size (text and widgets): 1.0 = 100%
    bool show_monitor = true, show_board = true, show_terminal = true, show_cpu = true;
    bool fit_monitor_request = false;   // one-shot: size the monitor panel to the picture
    float picture_scale = 1.0f;         // (set by DrawUi) the scale the picture was drawn at
    bool reset_layout = false;          // one-shot: View > Reset layout
};

// What the machine is doing (read by the panels).
struct UiSnapshot {
    uint64_t cycles = 0;          // master clocks since power-on
    bool led = false;             // the heartbeat LED
    double speed_hz = 0;          // measured simulation speed (master clocks per real second)
    double picture_hz = 0;        // measured pictures per real second
    MonitorStatus monitor;
    int beam_x = -1, beam_y = -1; // beam position on the picture
    uint8_t leds = 0;             // the 8 LEDs the CPU controls

    // The CPU (the A25 stand-in)
    struct Cpu {
        uint32_t pc = 0, x[32] = {};
        int priv = 3;
        bool sleeping = false, at_breakpoint = false, waiting = false;   // waiting: for an AHB transfer
        uint64_t instret = 0, cycles = 0, traps = 0, ahb_transfers = 0;
        uint32_t last_trap_cause = 0, last_trap_pc = 0, last_trap_tval = 0;
        uint32_t mstatus = 0, mtvec = 0, mepc = 0, mcause = 0, mtval = 0, mie = 0, mip = 0;
        uint64_t f[32] = {};                       // the floating-point registers
        uint32_t fflags = 0, frm = 0;
    } cpu;
    std::string pc_label;         // "main+0x12"
    struct Line {
        uint32_t addr = 0;
        std::string label, text;  // label: a symbol that starts here ("" if none)
    };
    std::vector<Line> disasm;     // from around the PC onward
    double cpu_mips = 0;          // measured instructions per real second (millions)
    uint64_t stop_serial = 0;     // +1 each time the CPU stops at a breakpoint

    // The serial port (the virtual adapter's counters)
    uint64_t serial_sent = 0, serial_received = 0, serial_errors = 0;
    size_t serial_queued = 0;     // typed bytes the adapter hasn't sent yet
    bool serial_paused = false;   // ... because the Mirage 2000 asked it to pause (RTS)
};

// ---- Platform hooks (set by each front-end) ---------------------------------------------
struct UiPlatform {
    void (*toggle_fullscreen)() = nullptr;
};
void SetUiPlatform(const UiPlatform& p);

// A short message for the user (shown for a few seconds in the menu bar / Computer view).
void UiStatus(const std::string& message);

// ---- Everything at once ------------------------------------------------------------------
// The Computer view (just the screen) or the lab bench (menu + all panels).
// `texture` holds the monitor's picture (w x h).
void DrawUi(ImTextureID texture, int w, int h, const UiSnapshot& s, Terminal& term, UiControls& c);

// ---- Window, layout and settings --------------------------------------------------
// Where the main (SDL) window was, so the next start can put it back.
struct WindowPlacement {
    bool valid = false;            // false = nothing saved yet
    int x = 0, y = 0, w = 0, h = 0;
    bool maximized = false;
};
// Docking on, dark style, the two fonts. Call once after ImGui::CreateContext().
void InitUiStyle();
// Interface size (1.0 = 100%). Call every frame before NewFrame (cheap if unchanged).
void ApplyUiScale(float scale);
// A first guess for the interface size from the screen height (1080 lines = 100%).
float SuggestedUiScale(int display_h);
// Save/load our settings (video scale, interface size, window placement, ...)
// as a [Mirage2000][Settings] section of Dear ImGui's layout file.
void InstallSettingsHandler(UiControls* c, WindowPlacement* w);
