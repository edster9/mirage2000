// ============================================================================
// Mirage 2000 — lab bench panels (sim/common/ui.cpp)
// ============================================================================
// Brought over from the Mirage 64's lab bench (sim/common/ui.cpp there): the
// same look, docking, interface size, remembered layout, monitor panel and
// Computer view. The panels that need a CPU, memory, a serial port and so on
// come back as the Mirage 2000 grows them.
// ============================================================================
#include "ui.h"

#include "imgui_internal.h"   // docking internals: DockBuilder, dock nodes (to size docked panels)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

// Panel names. They are also the keys under which the layout file remembers
// each panel's place, so renaming one forgets where it was.
static const char* const kMonitorWin = "Monitor";
static const char* const kBoardWin = "Mirage 2000 board";
static const char* const kTerminalWin = "Serial terminal";
static const char* const kCpuWin = "RISC-V CPU";

static const char* kPatternNames[8] = {
    "Color bars", "Ramps (256 steps)", "Geometry (edges, grid, circle)", "Fine detail (1-pixel)",
    "Animated", "Solid red", "Solid green", "Solid blue",
};

static const ImVec4 kGreen(0.3f, 1.0f, 0.4f, 1), kGold(1.0f, 0.8f, 0.3f, 1), kCyan(0.4f, 0.85f, 1.0f, 1),
    kRed(1.0f, 0.4f, 0.35f, 1);

// Where the picture is, and whether the pointer is over it (the mouse goes to the
// Mirage 2000 there), and the keyboard: a click on the picture takes it, a click
// anywhere else gives it back. (Read by the main loop: sim/native/main.cpp.)
static void NotePicture(ImVec2 pos, ImVec2 end, bool window_hovered, UiControls& c) {
    c.pic_x = pos.x;
    c.pic_y = pos.y;
    c.pic_w = end.x - pos.x;
    c.pic_h = end.y - pos.y;
    c.pic_hovered = window_hovered && ImGui::IsMouseHoveringRect(pos, end, false);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (c.pic_hovered) c.keyboard_request = true;
        else c.keyboard_release = true;
    }
}

// Sizes in this file are written for 100% interface size; Px() scales them
// with the current font size (View > Interface size).
static float Px(float v) { return v * ImGui::GetFontSize() / 13.0f; }

// ===========================================================================
// Look and size: fonts, style, interface scale
// ===========================================================================
static ImFont* g_font_bitmap = nullptr;   // ProggyClean: pixel-perfect at exactly 13 px (100%)
static ImFont* g_font_vector = nullptr;   // ProggyForever: its scalable twin, crisp at any size
static ImGuiStyle g_base_style;           // the style at 100%, before scaling
static float g_applied_scale = 0;

void InitUiStyle() {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;   // panels can snap together and fill the window
    ImGui::StyleColorsDark();
    g_base_style = ImGui::GetStyle();
    g_font_bitmap = io.Fonts->AddFontDefaultBitmap();
    g_font_vector = io.Fonts->AddFontDefaultVector();
}

void ApplyUiScale(float scale) {
    if (scale == g_applied_scale) return;
    g_applied_scale = scale;
    ImGuiStyle& st = ImGui::GetStyle();
    st = g_base_style;
    st.ScaleAllSizes(scale);              // paddings, spacing, scrollbar width ...
    st.FontScaleMain = scale;             // ... and text, rasterized at the new size (no blur)
    ImGui::GetIO().FontDefault = (scale == 1.0f) ? g_font_bitmap : g_font_vector;
}

float SuggestedUiScale(int display_h) {
    // 1080-line screens: 100%. Taller (high-resolution laptop) screens: bigger, in 25% steps.
    const float s = std::round(float(display_h) / 1080.0f * 4.0f) / 4.0f;
    return std::clamp(s, 1.0f, 2.5f);
}

// ===========================================================================
// Remembering settings: an extra section in Dear ImGui's layout file
// ===========================================================================
// Dear ImGui already saves where every panel is (and how they're docked) in
// its .ini file. We add a [Mirage2000][Settings] section with our own choices.
static UiControls* g_set_controls = nullptr;
static WindowPlacement* g_set_window = nullptr;

static void* SettingsReadOpen(ImGuiContext*, ImGuiSettingsHandler*, const char* name) {
    return std::strcmp(name, "Settings") == 0 ? g_set_controls : nullptr;
}

static void SettingsReadLine(ImGuiContext*, ImGuiSettingsHandler*, void*, const char* line) {
    UiControls& c = *g_set_controls;
    WindowPlacement& w = *g_set_window;
    int i = 0;
    float f = 0;
    if (std::sscanf(line, "VideoScale=%d", &i) == 1) c.video_scale = std::clamp(i, 0, 2);
    else if (std::sscanf(line, "UiScale=%f", &f) == 1) c.ui_scale = std::clamp(f, 0.75f, 3.0f);
    else if (std::sscanf(line, "Throttle=%d", &i) == 1) c.throttle = i != 0;
    else if (std::sscanf(line, "ShowLiveFrame=%d", &i) == 1) c.show_live_frame = i != 0;
    else if (std::sscanf(line, "Pattern=%d", &i) == 1) c.switches = i & 7;
    else if (std::sscanf(line, "ShowMonitor=%d", &i) == 1) c.show_monitor = i != 0;
    else if (std::sscanf(line, "ShowBoard=%d", &i) == 1) c.show_board = i != 0;
    else if (std::sscanf(line, "ShowTerminal=%d", &i) == 1) c.show_terminal = i != 0;
    else if (std::sscanf(line, "ShowCpu=%d", &i) == 1) c.show_cpu = i != 0;
    else if (std::sscanf(line, "FlowControl=%d", &i) == 1) c.serial_flow_control = i != 0;
    else if (std::sscanf(line, "ComputerView=%d", &i) == 1) c.computer_view = i != 0;
    else if (std::sscanf(line, "WindowX=%d", &i) == 1) w.x = i;
    else if (std::sscanf(line, "WindowY=%d", &i) == 1) w.y = i;
    else if (std::sscanf(line, "WindowW=%d", &i) == 1) { w.w = i; w.valid = true; }
    else if (std::sscanf(line, "WindowH=%d", &i) == 1) w.h = i;
    else if (std::sscanf(line, "WindowMaximized=%d", &i) == 1) w.maximized = i != 0;
}

static void SettingsWriteAll(ImGuiContext*, ImGuiSettingsHandler* h, ImGuiTextBuffer* buf) {
    const UiControls& c = *g_set_controls;
    const WindowPlacement& w = *g_set_window;
    buf->appendf("[%s][Settings]\n", h->TypeName);
    buf->appendf("VideoScale=%d\nUiScale=%.2f\nThrottle=%d\nShowLiveFrame=%d\nPattern=%d\n", c.video_scale,
                 c.ui_scale, c.throttle, c.show_live_frame, c.switches);
    buf->appendf("ShowMonitor=%d\nShowBoard=%d\nShowTerminal=%d\nShowCpu=%d\nFlowControl=%d\nComputerView=%d\n",
                 c.show_monitor, c.show_board, c.show_terminal, c.show_cpu, c.serial_flow_control, c.computer_view);
    if (w.valid)
        buf->appendf("WindowX=%d\nWindowY=%d\nWindowW=%d\nWindowH=%d\nWindowMaximized=%d\n", w.x, w.y, w.w, w.h,
                     w.maximized);
    buf->append("\n");
}

void InstallSettingsHandler(UiControls* c, WindowPlacement* w) {
    g_set_controls = c;
    g_set_window = w;
    ImGuiSettingsHandler h;
    h.TypeName = "Mirage2000";
    h.TypeHash = ImHashStr("Mirage2000");
    h.ReadOpenFn = SettingsReadOpen;
    h.ReadLineFn = SettingsReadLine;
    h.WriteAllFn = SettingsWriteAll;
    ImGui::AddSettingsHandler(&h);
}

// Dear ImGui notices when a panel moves and saves a few seconds later. It can't
// see our own settings change, so compare them each frame and tell it.
static void NoteSettingsChanges(const UiControls& c) {
    static std::string last;
    const WindowPlacement& w = *g_set_window;
    char now[160];
    std::snprintf(now, sizeof now, "%d %.2f %d %d %d %d%d%d%d%d%d %d %d %d %d %d", c.video_scale, c.ui_scale,
                  c.throttle, c.show_live_frame, c.switches, c.show_monitor, c.show_board, c.show_terminal, c.show_cpu,
                  c.serial_flow_control, c.computer_view, w.x, w.y, w.w, w.h, w.maximized);
    if (last != now) {
        if (!last.empty()) ImGui::MarkIniSettingsDirty();
        last = now;
    }
}

// ===========================================================================
// Status messages
// ===========================================================================
static UiPlatform g_platform;
void SetUiPlatform(const UiPlatform& p) { g_platform = p; }

static std::string g_status;
static double g_status_until = 0;
void UiStatus(const std::string& message) {
    g_status = message;
    g_status_until = ImGui::GetCurrentContext() ? ImGui::GetTime() + 8.0 : 8.0;
}
static const char* CurrentStatus() {
    return (!g_status.empty() && ImGui::GetTime() < g_status_until) ? g_status.c_str() : nullptr;
}

// ===========================================================================
// Main menu + the dock space (the panels' arrangement inside the window)
// ===========================================================================
static void BuildDefaultLayout(ImGuiID dock_id) {
    // ┌─────────────────────────────┬────────────────────────┐
    // │ Monitor                     │ Serial terminal        │
    // │ (the picture, as big as fits│                        │
    // │                             ├────────────────────────┤
    // │                             │ RISC-V CPU | Board     │  (tabs)
    // └─────────────────────────────┴────────────────────────┘
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dock_id);
    ImGui::DockBuilderAddNode(dock_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock_id, vp->WorkSize);
    ImGuiID left, right, terminal, lower_right;
    ImGui::DockBuilderSplitNode(dock_id, ImGuiDir_Left, 0.58f, &left, &right);
    ImGui::DockBuilderSplitNode(right, ImGuiDir_Up, 0.42f, &terminal, &lower_right);
    ImGui::DockBuilderDockWindow(kMonitorWin, left);
    ImGui::DockBuilderDockWindow(kTerminalWin, terminal);
    ImGui::DockBuilderDockWindow(kBoardWin, lower_right);
    ImGui::DockBuilderDockWindow(kCpuWin, lower_right);
    ImGui::DockBuilderFinish(dock_id);
}

static const char* const kScaleNames[3] = {"Fit", "1x", "2x"};

static void DrawMainMenuAndDockspace(UiControls& c) {
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("Computer view", nullptr, false)) c.computer_view = true;
            ImGui::Separator();
            ImGui::MenuItem(kMonitorWin, nullptr, &c.show_monitor);
            ImGui::MenuItem(kTerminalWin, nullptr, &c.show_terminal);
            ImGui::MenuItem(kCpuWin, nullptr, &c.show_cpu);
            ImGui::MenuItem(kBoardWin, nullptr, &c.show_board);
            ImGui::Separator();
            if (ImGui::BeginMenu("Interface size")) {
                for (float sz : {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f}) {
                    char label[16];
                    std::snprintf(label, sizeof label, "%.0f%%", sz * 100);
                    if (ImGui::MenuItem(label, nullptr, c.ui_scale == sz)) c.ui_scale = sz;
                }
                ImGui::EndMenu();
            }
            if (g_platform.toggle_fullscreen && ImGui::MenuItem("Full screen", "F11")) g_platform.toggle_fullscreen();
            ImGui::Separator();
            if (ImGui::MenuItem("Reset layout")) c.reset_layout = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Video")) {
            for (int k : {1, 2, 0}) {
                if (ImGui::MenuItem(kScaleNames[k], nullptr, c.video_scale == k)) {
                    c.video_scale = k;
                    c.fit_monitor_request = (k != 0);
                }
            }
            ImGui::EndMenu();
        }
        if (const char* msg = CurrentStatus()) {
            ImGui::SameLine(0, Px(30));
            ImGui::TextColored(kGold, "%s", msg);
        }
        ImGui::EndMainMenuBar();
    }

    // The dock space covers the whole window below the menu. First run (nothing
    // saved yet) or View > Reset layout: build the default arrangement.
    const ImGuiID dock_id = ImGui::GetID("Mirage2000Dock");
    if (c.reset_layout || ImGui::DockBuilderGetNode(dock_id) == nullptr) {
        BuildDefaultLayout(dock_id);
        c.show_monitor = c.show_board = c.show_terminal = c.show_cpu = true;
        c.reset_layout = false;
        c.fit_monitor_request = c.video_scale != 0;
    }
    ImGui::DockSpaceOverViewport(dock_id, ImGui::GetMainViewport());
    NoteSettingsChanges(c);
}

// Make a panel a given size. Floating: just resize it. Docked: its size is set
// by the splitters of the dock tree, so ask each level up the tree to give
// this branch the wanted size along that level's split direction (once; the
// user can drag the splitters afterwards as usual).
static void ResizePanel(ImGuiWindow* win, ImVec2 want) {
    ImGuiDockNode* node = win->DockNode;
    if (!node) {
        ImGui::SetWindowSize(win, want);
        return;
    }
    want.x += node->Size.x - win->Size.x;          // + the node's tab bar
    want.y += node->Size.y - win->Size.y;
    for (ImGuiDockNode* n = node; n->ParentNode; n = n->ParentNode) {
        ImGuiDockNode* parent = n->ParentNode;
        const int axis = parent->SplitAxis;        // 0 = side by side, 1 = stacked
        n->Size[axis] = n->SizeRef[axis] = want[axis];
        n->WantLockSizeOnce = true;
        ImVec2 next = parent->Size;                // the parent must match us across the split
        next[1 - axis] = want[1 - axis];
        want = next;
    }
}

static void DrawLedDot(bool on, ImU32 lit = IM_COL32(255, 60, 40, 255), float r = 9.0f) {
    r = Px(r);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 c(p.x + r + 2, p.y + r + 2);
    const ImU32 dark = IM_COL32(((lit >> IM_COL32_R_SHIFT) & 0xFF) / 4, ((lit >> IM_COL32_G_SHIFT) & 0xFF) / 4,
                                ((lit >> IM_COL32_B_SHIFT) & 0xFF) / 4, 255);
    if (on) dl->AddCircleFilled(c, r + 4, (lit & 0x00FFFFFF) | 0x3C000000);   // glow
    dl->AddCircleFilled(c, r, on ? lit : dark);
    dl->AddCircle(c, r, IM_COL32(20, 20, 20, 255), 0, 2.0f);
    ImGui::Dummy(ImVec2(2 * r + 4, 2 * r + 4));
}

// ===========================================================================
// The board panel: LED, switches, clock, simulation speed
// ===========================================================================
static void DrawBoardPanel(UiControls& c, const UiSnapshot& s) {
    if (!c.show_board) return;
    ImGui::SetNextWindowSize(ImVec2(Px(340), Px(440)), ImGuiCond_FirstUseEver);   // (when floating)
    if (!ImGui::Begin(kBoardWin, &c.show_board)) {
        ImGui::End();
        return;
    }

    ImGui::SeparatorText("LED");
    DrawLedDot(s.led);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("heartbeat (once a second: the hardware is alive)");
    for (int bit = 7; bit >= 0; --bit) {          // the 8 LEDs the CPU sets (sysctl LEDS), bit 7 on the left
        DrawLedDot((s.leds >> bit) & 1, IM_COL32(60, 220, 90, 255), 8.0f);
        ImGui::SameLine(0, 2);
    }
    ImGui::NewLine();
    ImGui::TextDisabled("LEDS = 0x%02X  (the CPU sets them: Kickstart shows each typed byte)", s.leds);

    ImGui::SeparatorText("Switches: the test pattern (shown while Iris is off)");
    for (int bit = 2; bit >= 0; --bit) {
        bool on = (c.switches >> bit) & 1;
        char label[8];
        std::snprintf(label, sizeof label, "SW%d", bit);
        if (ImGui::Checkbox(label, &on)) c.switches ^= (1 << bit);
        if (bit) ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##pattern", kPatternNames[c.switches & 7])) {
        for (int p = 0; p < 8; ++p)
            if (ImGui::Selectable(kPatternNames[p], (c.switches & 7) == p)) c.switches = p;
        ImGui::EndCombo();
    }

    ImGui::SeparatorText("Clock");
    ImGui::Checkbox("Running", &c.running);
    ImGui::SameLine();
    if (ImGui::Button("Reset")) c.reset_pressed = true;
    ImGui::SameLine();
    ImGui::Checkbox("Throttle", &c.throttle);
    ImGui::BeginDisabled(c.running);
    if (ImGui::Button("Step clock")) c.step_clocks += 1;
    ImGui::SameLine();
    if (ImGui::Button("Step line")) c.step_clocks += kClocksPerLine;
    ImGui::SameLine();
    if (ImGui::Button("Step frame")) c.step_clocks += kClocksPerFrame;
    ImGui::EndDisabled();
    ImGui::Checkbox("Show frame in progress when paused", &c.show_live_frame);

    ImGui::SeparatorText("Simulation");
    ImGui::Text("Master clock: %.2f MHz  (real: %.2f)", s.speed_hz / 1e6, kClockHz / 1e6);
    char pct[48];
    std::snprintf(pct, sizeof pct, "%.1f%% of real hardware", 100.0 * s.speed_hz / kClockHz);
    ImGui::ProgressBar(float(std::min(1.0, s.speed_hz / kClockHz)), ImVec2(-1, 0), pct);
    ImGui::Text("Pictures    : %.1f a second  (real: 60)", s.picture_hz);
    ImGui::Text("Clock       : %llu", (unsigned long long)s.cycles);
    ImGui::Text("Sim time    : %.3f s", s.cycles / kClockHz);
    ImGui::Text("Video frames: %llu", (unsigned long long)s.monitor.frames);
    ImGui::End();
}

// ===========================================================================
// The monitor panel
// ===========================================================================
// The picture is drawn at a WHOLE-number scale (1x, 2x): every pixel becomes
// exactly a 1x1 or 2x2 block, so it stays crisp. "Fit" picks the biggest whole
// number that fits the panel (or shrinks smoothly if even 1x doesn't fit).
static void DrawMonitorPanel(ImTextureID texture, int w, int h, const UiSnapshot& s, bool paused_live, UiControls& c) {
    if (!c.show_monitor) return;
    ImGui::SetNextWindowSize(ImVec2(Px(900), Px(560)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(kMonitorWin, &c.show_monitor, ImGuiWindowFlags_NoScrollbar)) {
        ImGui::End();
        return;
    }
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    const ImVec2 start_avail = ImGui::GetContentRegionAvail();
    const ImVec2 decoration(win->Size.x - start_avail.x, win->Size.y - start_avail.y);   // borders, padding
    const MonitorStatus& st = s.monitor;

    // ---- Toolbar: scale buttons + what the monitor says ----------------------
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Scale");
    for (int k : {1, 2, 0}) {
        ImGui::SameLine();
        if (ImGui::RadioButton(kScaleNames[k], c.video_scale == k)) {
            c.video_scale = k;
            c.fit_monitor_request = (k != 0);
        }
    }
    ImGui::SameLine(0, Px(14));
    if (ImGui::SmallButton("Computer view")) c.computer_view = true;
    ImGui::SameLine(0, Px(20));
    if (paused_live && st.state == MonitorStatus::Locked) {
        const bool visible = s.beam_x >= 0 && s.beam_x < w && s.beam_y >= 0 && s.beam_y < h;
        ImGui::TextDisabled("PAUSED: frame in progress, beam at x=%d y=%d%s", s.beam_x, s.beam_y,
                            visible ? "" : " (in blanking)");
    } else {
        ImGui::TextDisabled("%s", st.Describe().c_str());
    }
    ImGui::SameLine(0, Px(20));
    if (c.keyboard_captured) ImGui::TextColored(kGold, "Typing goes to the Mirage 2000 (click elsewhere or F12 to stop)");
    else ImGui::TextDisabled("Over the picture, your mouse is the Mirage 2000's; click it to type there");
    const float toolbar_h = ImGui::GetCursorPosY() - ImGui::GetCursorStartPos().y;

    // ---- The picture, in a scrolling area (in case it's bigger than the panel) ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    float scale = float(c.video_scale);
    if (c.video_scale == 0) {
        const float f = std::min(avail.x / float(w), avail.y / float(h));
        scale = f >= 1.0f ? std::floor(f) : std::max(f, 0.1f);
    }
    c.picture_scale = scale;
    const ImVec2 size(float(w) * scale, float(h) * scale);
    ImGui::BeginChild("##screen", avail, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    pos.x += std::max(0.0f, (avail.x - size.x) * 0.5f);              // centered when smaller
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 end(pos.x + size.x, pos.y + size.y);
    if (st.state == MonitorStatus::Locked) {
        dl->AddImage(texture, pos, end);
        NotePicture(pos, end, ImGui::IsWindowHovered(), c);
        if (paused_live && s.beam_x != -1) {
            // Crosshair at the beam. Clamp to the picture edge while in the porches.
            const float bx = pos.x + std::clamp(float(s.beam_x), 0.0f, float(w - 1)) * scale;
            const float by = pos.y + std::clamp(float(s.beam_y), 0.0f, float(h - 1)) * scale;
            dl->AddLine(ImVec2(bx, pos.y), ImVec2(bx, end.y), IM_COL32(255, 230, 0, 80));
            dl->AddLine(ImVec2(pos.x, by), ImVec2(end.x, by), IM_COL32(255, 230, 0, 80));
            dl->AddCircle(ImVec2(bx, by), Px(6), IM_COL32(255, 230, 0, 230), 0, Px(2));
        }
    } else {
        // Like a real monitor: black screen with a message box.
        dl->AddRectFilled(pos, end, IM_COL32(0, 0, 0, 255));
        const char* msg = st.state == MonitorStatus::NoSignal   ? "NO SIGNAL"
                          : st.state == MonitorStatus::Syncing  ? "Syncing..."
                                                                 : "OUT OF RANGE";
        const ImVec2 ts = ImGui::CalcTextSize(msg);
        const ImVec2 m((pos.x + end.x) * 0.5f, (pos.y + end.y) * 0.5f);
        dl->AddRect(ImVec2(m.x - ts.x, m.y - ts.y * 1.5f), ImVec2(m.x + ts.x, m.y + ts.y * 1.5f),
                    IM_COL32(80, 160, 255, 255));
        dl->AddText(ImVec2(m.x - ts.x * 0.5f, m.y - ts.y * 0.5f), IM_COL32(80, 160, 255, 255), msg);
    }
    ImGui::Dummy(ImVec2(std::max(size.x, avail.x - 1), size.y));     // tells the scroll area how big we are
    ImGui::EndChild();

    // ---- A scale was picked: make the panel exactly the picture's size ----------
    // (Waits until the panel has really been laid out: not on the very first frames.)
    if (c.fit_monitor_request && ImGui::GetFrameCount() > 2) {
        if (c.video_scale != 0)
            ResizePanel(win, ImVec2(decoration.x + float(w) * scale, decoration.y + toolbar_h + float(h) * scale));
        c.fit_monitor_request = false;
    }
    ImGui::End();
}

// ===========================================================================
// The serial terminal (the Mirage 64's)
// ===========================================================================
static void DrawTerminalPanel(const UiSnapshot& s, Terminal& term, UiControls& c) {
    if (!c.show_terminal) return;
    ImGui::SetNextWindowSize(ImVec2(Px(620), Px(420)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(kTerminalWin, &c.show_terminal)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("%.0f baud 8N1   sent %llu   received %llu", kSerialBaud,
                        (unsigned long long)s.serial_sent, (unsigned long long)s.serial_received);
    if (s.serial_errors) {
        ImGui::SameLine();
        ImGui::TextColored(kRed, "framing errors %llu", (unsigned long long)s.serial_errors);
    }
    if (s.serial_queued) {
        ImGui::SameLine();
        ImGui::TextColored(kGold, s.serial_paused ? "sending %zu... (paused: the Mirage 2000 is busy)" : "sending %zu...",
                           s.serial_queued);
    }
    const float bar_h = ImGui::GetFrameHeightWithSpacing();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    c.serial_in += term.Draw(ImVec2(avail.x, avail.y - bar_h));
    if (ImGui::Button("Paste")) c.serial_in += PasteToSerial(ImGui::GetClipboardText());
    ImGui::SameLine();
    if (ImGui::Button("Clear")) term.Clear();
    ImGui::SameLine();
    ImGui::Checkbox("RTS/CTS flow control", &c.serial_flow_control);
    ImGui::SameLine();
    ImGui::TextDisabled("Ctrl+V pastes");
    ImGui::End();
}

// ===========================================================================
// The RISC-V CPU: registers, the trap registers, a disassembly, breakpoints
// ===========================================================================
static void ToggleBreakpoint(UiControls& c, uint32_t a) {
    auto it = std::find(c.breakpoints.begin(), c.breakpoints.end(), a);
    if (it != c.breakpoints.end()) c.breakpoints.erase(it);
    else c.breakpoints.push_back(a);
}

static void DrawCpuPanel(const UiSnapshot& s, UiControls& c) {
    if (!c.show_cpu) return;
    ImGui::SetNextWindowSize(ImVec2(Px(520), Px(640)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(kCpuWin, &c.show_cpu)) {
        ImGui::End();
        return;
    }
    const UiSnapshot::Cpu& v = s.cpu;

    // ---- Controls ----
    ImGui::Checkbox("Running", &c.running);
    ImGui::SameLine();
    ImGui::BeginDisabled(c.running);
    if (ImGui::Button("Step instruction")) c.step_instr += 1;
    ImGui::SameLine();
    if (ImGui::Button("Step 100")) c.step_instr += 100;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Reset")) c.reset_pressed = true;

    // ---- Where it is, what it's doing ----
    static const char* kMode[4] = {"user", "supervisor", "?", "machine"};
    ImGui::Text("PC  0x%08x", v.pc);
    if (!s.pc_label.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(kCyan, "<%s>", s.pc_label.c_str());
    }
    ImGui::SameLine(0, Px(16));
    ImGui::TextDisabled("%s mode", kMode[v.priv & 3]);
    if (v.at_breakpoint) ImGui::TextColored(kRed, "Stopped at a breakpoint");
    else if (!c.running) ImGui::TextColored(kGold, "Paused");
    else if (v.sleeping) ImGui::TextDisabled("Asleep (WFI): waiting for an interrupt");
    else ImGui::TextColored(kGreen, "Running: %.2f million instructions a second (real A25: ~800)", s.cpu_mips);
    ImGui::TextDisabled("instructions %llu   AHB transfers %llu   traps %llu", (unsigned long long)v.instret,
                        (unsigned long long)v.ahb_transfers, (unsigned long long)v.traps);

    // ---- The registers: 32 of them, with the names the calling convention gives them ----
    ImGui::SeparatorText("Registers");
    if (ImGui::BeginTable("##regs", 4, ImGuiTableFlags_SizingFixedFit)) {
        for (int row = 0; row < 8; ++row) {
            ImGui::TableNextRow();
            for (int col = 0; col < 4; ++col) {
                const int r = col * 8 + row;
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%-4s", Rv32::RegName(r));
                ImGui::SameLine();
                ImGui::Text("%08x", v.x[r]);
            }
        }
        ImGui::EndTable();
    }

    // ---- Floating point (folded away by default) ----
    static const char* kFs[4] = {"off", "initial", "clean", "dirty"};
    char fp_title[96];
    std::snprintf(fp_title, sizeof fp_title, "Floating point: FPU %s, fflags %02x, frm %u###fp",
                  kFs[(v.mstatus >> 13) & 3], v.fflags, v.frm);
    if (ImGui::CollapsingHeader(fp_title) && ImGui::BeginTable("##fregs", 2, ImGuiTableFlags_SizingFixedFit)) {
        for (int row = 0; row < 16; ++row) {
            ImGui::TableNextRow();
            for (int col = 0; col < 2; ++col) {
                const int r = col * 16 + row;
                ImGui::TableNextColumn();
                double d;
                std::memcpy(&d, &v.f[r], 8);
                ImGui::TextDisabled("%-4s", Rv32::FpRegName(r));
                ImGui::SameLine();
                if ((v.f[r] >> 32) == 0xFFFFFFFFu) {       // a NaN-boxed single
                    float fl;
                    const uint32_t lo = uint32_t(v.f[r]);
                    std::memcpy(&fl, &lo, 4);
                    ImGui::Text("%016llx  %.9g (single)", (unsigned long long)v.f[r], double(fl));
                } else {
                    ImGui::Text("%016llx  %.17g", (unsigned long long)v.f[r], d);
                }
            }
        }
        ImGui::EndTable();
    }

    // ---- Traps ----
    ImGui::SeparatorText("Traps (machine mode)");
    ImGui::Text("mstatus %08x  mtvec %08x  mie %08x  mip %08x", v.mstatus, v.mtvec, v.mie, v.mip);
    ImGui::Text("mepc    %08x  mcause %08x  mtval %08x", v.mepc, v.mcause, v.mtval);
    if (v.traps)
        ImGui::TextDisabled("last trap: %s at 0x%08x (tval 0x%08x)", Rv32::CauseName(v.last_trap_cause),
                            v.last_trap_pc, v.last_trap_tval);

    // ---- The code around the PC ----
    ImGui::SeparatorText("Code (click a line: breakpoint)");
    ImGui::BeginChild("##code", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (const UiSnapshot::Line& l : s.disasm) {
        if (!l.label.empty()) ImGui::TextColored(kCyan, "%s:", l.label.c_str());
        const bool bp = std::find(c.breakpoints.begin(), c.breakpoints.end(), l.addr) != c.breakpoints.end();
        const bool here = l.addr == v.pc;
        char line[160];
        std::snprintf(line, sizeof line, "%s %s %08x  %s", bp ? "*" : " ", here ? "->" : "  ", l.addr, l.text.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, bp ? kRed : here ? kGreen : ImVec4(0.85f, 0.85f, 0.85f, 1));
        ImGui::PushID(int(l.addr));
        if (ImGui::Selectable(line, here)) ToggleBreakpoint(c, l.addr);
        ImGui::PopID();
        ImGui::PopStyleColor();
    }
    if (s.disasm.empty()) ImGui::TextDisabled("(no code readable at the PC)");
    ImGui::EndChild();
    ImGui::End();
}

// ===========================================================================
// Computer view: just the Mirage 2000, filling the window
// ===========================================================================
static void DrawComputerView(ImTextureID texture, int w, int h, const UiSnapshot& s, UiControls& c) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(8, 8, 12, 255));
    ImGui::Begin("##computer", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(2);

    // ---- The slim top bar -----------------------------------------------------------
    ImGui::SetCursorPos(ImVec2(Px(8), Px(5)));
    ImGui::BeginGroup();
    ImGui::TextColored(kCyan, "MIRAGE 2000");
    ImGui::SameLine(0, Px(16));
    if (ImGui::SmallButton("Lab bench")) c.computer_view = false;
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset")) c.reset_pressed = true;
    if (g_platform.toggle_fullscreen) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Full screen")) g_platform.toggle_fullscreen();
    }
    ImGui::SameLine(0, Px(20));
    if (const char* msg = CurrentStatus()) ImGui::TextColored(kGold, "%s", msg);
    else ImGui::TextDisabled("%s  |  simulated at %.1f%% of real speed (%.1f pictures a second)",
                             kPatternNames[c.switches & 7], 100.0 * s.speed_hz / kClockHz, s.picture_hz);
    ImGui::EndGroup();
    const float bar_h = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + Px(5);

    // ---- The picture: as big as fits. A whole-number scale keeps every pixel the
    //      same size (crisp), so use one if it's nearly as big (85%+) as the best fit.
    const ImVec2 area(vp->Size.x, vp->Size.y - bar_h);
    float scale = std::min(area.x / float(w), area.y / float(h));
    if (scale >= 1.0f && std::floor(scale) / scale >= 0.85f) scale = std::floor(scale);
    c.picture_scale = scale;
    const ImVec2 size(float(w) * scale, float(h) * scale);
    const ImVec2 pos(vp->Pos.x + (vp->Size.x - size.x) * 0.5f, vp->Pos.y + bar_h + (area.y - size.y) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (s.monitor.state == MonitorStatus::Locked) {
        dl->AddImage(texture, pos, ImVec2(pos.x + size.x, pos.y + size.y));
        NotePicture(pos, ImVec2(pos.x + size.x, pos.y + size.y), true, c);
    } else {
        dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(0, 0, 0, 255));
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void DrawUi(ImTextureID texture, int w, int h, const UiSnapshot& s, Terminal& term, UiControls& c) {
    c.pic_hovered = false;                  // (until the picture is drawn this frame)
    if (c.computer_view) {
        DrawComputerView(texture, w, h, s, c);
        NoteSettingsChanges(c);
        return;
    }
    DrawMainMenuAndDockspace(c);
    DrawMonitorPanel(texture, w, h, s, !c.running && c.show_live_frame, c);
    DrawTerminalPanel(s, term, c);
    DrawCpuPanel(s, c);
    DrawBoardPanel(c, s);
}
