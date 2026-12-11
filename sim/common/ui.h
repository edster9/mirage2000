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

#include "imgui.h"
#include "machine.h"
#include "monitor.h"

// What the user wants (written by the panels).
struct UiControls {
    // Clock
    bool running = true;          // clock running?
    bool throttle = true;         // limit to real hardware speed?
    bool reset_pressed = false;   // reset button clicked (one-shot)
    int switches = 0;             // the 3 board switches (0..7): the test pattern
    uint64_t step_clocks = 0;     // one-shot, while paused: run this many master clocks

    // Video
    bool show_live_frame = true;  // when paused: show the half-drawn frame + the beam

    // Computer view: just the Mirage 2000's screen, filling the window (else: the lab bench)
    bool computer_view = false;

    // Lab bench layout (remembered in the layout file)
    int video_scale = 0;          // the monitor panel: 0 = fit the panel, 1 or 2 = whole-number scale
    float ui_scale = 1.0f;        // interface size (text and widgets): 1.0 = 100%
    bool show_monitor = true, show_board = true;
    bool fit_monitor_request = false;   // one-shot: size the monitor panel to the picture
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
void DrawUi(ImTextureID texture, int w, int h, const UiSnapshot& s, UiControls& c);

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
