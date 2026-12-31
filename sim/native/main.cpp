// ============================================================================
// Mirage 2000 — native lab bench (sim/native/main.cpp)
// ============================================================================
// Two threads (see sim_host.h): the simulation runs on its own thread, the
// window and panels on this one, so drawing never steals time from the hardware.
//
// Headless modes (no window):
//   mirage2000 --screenshot out.ppm [--frames N] [--pattern N]   the monitor's picture
//   mirage2000 --bench [--seconds S] [--pattern N]               simulation speed
//
// Developer options (run the real GUI, save the whole window as a picture):
//   SDL_VIDEODRIVER=offscreen mirage2000 --ui-shot out.ppm [--ui-frames N] [--ui-size WxH]
//        [--ui-scale 1.5] [--ui-computer 0|1] [--ui-pattern N] [--ui-focus PANEL] [--ui-break HEXADDR]
// ============================================================================

#define SDL_MAIN_HANDLED   // (our own main(); on Windows SDL would otherwise rename it)
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "machine.h"
#include "sim_host.h"
#include "ui.h"

using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

// --------------------------------------------------------------------------
// Command line: the headless modes
// --------------------------------------------------------------------------
static int HandleHeadless(int argc, char** argv, bool* handled) {
    *handled = true;
    std::string shot;
    double seconds = 5;
    int frames = 3, pattern = 0;
    bool bench = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--bench") bench = true;
        else if (a == "--screenshot" && i + 1 < argc) shot = argv[++i];
        else if (a == "--seconds" && i + 1 < argc) seconds = std::stod(argv[++i]);
        else if (a == "--frames" && i + 1 < argc) frames = std::stoi(argv[++i]);
        else if ((a == "--pattern" || a == "--switches") && i + 1 < argc) pattern = std::stoi(argv[++i]);
    }
    if (bench) return RunBenchmark(argc, argv, seconds, pattern);
    if (!shot.empty()) return RunScreenshot(argc, argv, shot, frames, pattern);
    *handled = false;
    return 0;
}

static SDL_Window* g_window = nullptr;
static void ToggleFullscreen() {
    const bool full = SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN_DESKTOP;
    SDL_SetWindowFullscreen(g_window, full ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

int main(int argc, char** argv) {
    SDL_SetMainReady();
    bool handled = false;
    int rc = HandleHeadless(argc, argv, &handled);
    if (handled) return rc;

    std::string ui_shot;
    int ui_frames = 60, ui_w = 1600, ui_h = 1000, ui_computer = -1, ui_pattern = -1;
    float ui_scale = 1.0f;
    std::string ui_focus;                  // bring this panel to the front (screenshots)
    long ui_break = -1;                    // a breakpoint from the start (screenshots)
    for (int i = 1; i + 1 < argc; ++i) {
        std::string a = argv[i];
        if (a == "--ui-shot") ui_shot = argv[++i];
        else if (a == "--ui-frames") ui_frames = std::stoi(argv[++i]);
        else if (a == "--ui-size") std::sscanf(argv[++i], "%dx%d", &ui_w, &ui_h);
        else if (a == "--ui-scale") ui_scale = std::stof(argv[++i]);
        else if (a == "--ui-computer") ui_computer = std::stoi(argv[++i]);
        else if (a == "--ui-pattern") ui_pattern = std::stoi(argv[++i]);
        else if (a == "--ui-focus") ui_focus = argv[++i];
        else if (a == "--ui-break") ui_break = std::stol(argv[++i], nullptr, 16);
    }
    const bool dev_shot = !ui_shot.empty();

    // ---- Draw with the graphics card under WSL --------------------------------
    // WSLg can hand OpenGL to Windows' DirectX (Mesa's "d3d12" driver), but Mesa
    // may pick software drawing (llvmpipe) instead, which takes CPU time from the
    // simulation (measured on the Mirage 64: 6.2 -> 10.1 MHz with the GPU drawing).
    // So, under WSL, ask for d3d12 unless you chose a driver yourself.
#ifndef _WIN32
    if (std::getenv("WSL_DISTRO_NAME") && !std::getenv("GALLIUM_DRIVER") &&
        std::filesystem::exists("/usr/lib/wsl/lib/libd3d12.so"))
        setenv("GALLIUM_DRIVER", "d3d12", 0);
#endif

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    // ---- Settings: Dear ImGui's layout file + our own section in it -------------
    // ~/.config/mirage2000/layout.ini (per user, outside the project). Screenshots
    // made with --ui-shot use the defaults instead, so they come out the same every time.
    UiControls controls;
    WindowPlacement placement;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    InitUiStyle();
    InstallSettingsHandler(&controls, &placement);
    static std::string ini_path;
    if (!dev_shot) {
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        const char* home = std::getenv("HOME");
        const std::string dir = (xdg && *xdg) ? std::string(xdg) + "/mirage2000"
                                              : std::string(home ? home : ".") + "/.config/mirage2000";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        ini_path = dir + "/layout.ini";
        ImGui::LoadIniSettingsFromDisk(ini_path.c_str());   // fills `controls` and `placement` too
        ImGui::GetIO().IniFilename = ini_path.c_str();      // saved a few seconds after changes, and at exit
    } else {
        ImGui::GetIO().IniFilename = nullptr;
    }

    // ---- Window + renderer (WSLg shows it as a normal Windows window) ------
    // First run: 90% of the screen, interface size guessed from the screen height.
    // After that: wherever (and however big) you left it.
    SDL_Rect usable{0, 0, 1600, 1000};
    SDL_GetDisplayUsableBounds(0, &usable);
    int win_x = SDL_WINDOWPOS_CENTERED, win_y = SDL_WINDOWPOS_CENTERED, win_w, win_h;
    Uint32 win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (dev_shot) {
        win_w = ui_w;
        win_h = ui_h;
        controls.ui_scale = ui_scale;
    } else if (placement.valid) {
        win_x = placement.x;
        win_y = placement.y;
        win_w = std::min(placement.w, usable.w);
        win_h = std::min(placement.h, usable.h);
        if (placement.maximized) win_flags |= SDL_WINDOW_MAXIMIZED;
        // Only where you can see it: if the saved spot isn't on any screen (a monitor
        // unplugged, the screen layout changed), center it on the main screen.
        bool on_screen = false;
        for (int d = 0; d < SDL_GetNumVideoDisplays(); ++d) {
            SDL_Rect b{};
            if (SDL_GetDisplayUsableBounds(d, &b) != 0) continue;
            const SDL_Point title{win_x + std::min(win_w, 200) / 2, win_y + 10};   // a bit of its title bar
            if (SDL_PointInRect(&title, &b)) on_screen = true;
        }
        if (!on_screen) win_x = win_y = SDL_WINDOWPOS_CENTERED;
    } else {
        win_w = usable.w * 9 / 10;
        win_h = usable.h * 9 / 10;
        controls.ui_scale = SuggestedUiScale(usable.h);
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");   // crisp, blocky pixels when scaled
    SDL_Window* window = SDL_CreateWindow("Mirage 2000 — lab bench", win_x, win_y, win_w, win_h, win_flags);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!window || !renderer) {
        std::fprintf(stderr, "Window/renderer failed: %s\n", SDL_GetError());
        return 1;
    }
    {
        SDL_RendererInfo info{};
        SDL_GetRendererInfo(renderer, &info);
        const char* gallium = std::getenv("GALLIUM_DRIVER");
        std::fprintf(stderr, "Lab bench: drawing with SDL %s%s%s\n", info.name, gallium ? ", Mesa driver " : "",
                     gallium ? gallium : "");
    }

    // The monitor's picture lives in a texture, refreshed whenever a new frame arrives.
    int tex_w = 1920, tex_h = 1080;
    SDL_Texture* screen = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, tex_w, tex_h);

    g_window = window;
    UiPlatform platform;
    platform.toggle_fullscreen = ToggleFullscreen;
    SetUiPlatform(platform);
    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);

    if (ui_computer >= 0) controls.computer_view = ui_computer != 0;
    if (ui_pattern >= 0) controls.switches = ui_pattern & 7;
    if (ui_break >= 0) controls.breakpoints.push_back(uint32_t(ui_break));

    // ---- Start the hardware on its own thread -----------------------------
    SimHost host(argc, argv, /*threaded=*/true);

    // Showing the picture at a scale that isn't a whole number (a 1920 x 1080
    // picture in a smaller panel) the way a monitor's scaler does: first average
    // blocks of k x k pixels into a smaller copy, then let the GPU smooth the rest
    // (sampling the full picture directly would skip whole 1-pixel lines). At
    // whole-number scales (1x, 2x) the crisp texture `screen` is shown as it is.
    // (The smoothing is chosen when the texture is CREATED, by a hint: SDL2's
    // SDL_SetTextureScaleMode() upsets the OpenGL renderer's idea of which texture
    // is bound, and the next text drew from the wrong one: garbled labels.)
    SDL_Texture* smooth = nullptr;
    int smooth_w = 0, smooth_h = 0;
    std::vector<uint32_t> smooth_px;
    auto make_smooth = [&](const Picture& p, int k) {
        const int sw = p.w / k, sh = p.h / k;
        smooth_px.assign(size_t(sw) * sh, 0);
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                uint32_t r = 0, g = 0, b = 0;
                for (int dy = 0; dy < k; ++dy)
                    for (int dx = 0; dx < k; ++dx) {
                        const uint32_t v = p.pixels[size_t(y * k + dy) * p.w + size_t(x * k + dx)];
                        r += v >> 16 & 255; g += v >> 8 & 255; b += v & 255;
                    }
                const uint32_t n = uint32_t(k * k);
                smooth_px[size_t(y) * sw + x] = 0xFF000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
            }
        if (!smooth || sw != smooth_w || sh != smooth_h) {
            if (smooth) SDL_DestroyTexture(smooth);
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");      // linear, for this texture
            smooth = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, sw, sh);
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");      // back to crisp for any other
            smooth_w = sw;
            smooth_h = sh;
        }
        SDL_UpdateTexture(smooth, nullptr, smooth_px.data(), sw * 4);
    };
    int smooth_k = 0;

    int frame_count = 0;
    UiSnapshot snap;
    Picture pic;
    Terminal term;                             // the serial terminal's screen
    std::string received;
    const auto session_t0 = Clock::now();
    bool quit = false;
    // The keyboard and the mouse (Ida). The mouse: while the pointer is over the
    // picture, its place goes to Ida as a tablet's (an absolute position on the 1080p
    // picture) and its buttons as a mouse's; the lab bench runs at a few percent of the
    // real speed, so a mouse's moves couldn't follow your hand. The pointer is never
    // grabbed. The keyboard: a click on the picture gives it to the Mirage 2000; a click
    // anywhere else, F12, or leaving the window gives it back. SDL's scancodes ARE the
    // USB key codes Ida takes.
    bool kbd_captured = false;
    std::vector<bool> held(SDL_NUM_SCANCODES, false);
    int sent_x = -1, sent_y = -1;
    uint8_t sent_buttons = 0;
    float wheel_turned = 0;                    // the wheel, not yet passed on
    auto release_keys = [&]() {
        for (int sc = 0; sc < SDL_NUM_SCANCODES; ++sc)
            if (held[sc]) {
                held[sc] = false;
                if (sc < 256) controls.input.push_back(InputEvent{false, false, uint8_t(sc), false, 0, 0, 0});
            }
        kbd_captured = false;
    };
    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = true;
            if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) release_keys();
            if (kbd_captured && (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP)) {
                const SDL_Scancode sc = ev.key.keysym.scancode;
                if (sc == SDL_SCANCODE_F12) {
                    if (ev.type == SDL_KEYDOWN) release_keys();
                } else if (sc == SDL_SCANCODE_F11) {
                    if (ev.type == SDL_KEYDOWN && !ev.key.repeat) ToggleFullscreen();
                } else if (!ev.key.repeat && sc < 256) {      // (AROS's input.device repeats keys)
                    held[sc] = ev.type == SDL_KEYDOWN;
                    controls.input.push_back(InputEvent{false, false, uint8_t(sc), ev.type == SDL_KEYDOWN, 0, 0, 0});
                }
                continue;                                    // (not for the lab bench's panels)
            }
            if (kbd_captured && ev.type == SDL_TEXTINPUT) continue;
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_F11 && !ev.key.repeat)
                ToggleFullscreen();                // F11: full screen (any view)
        }
        // The keyboard: the panels saw a click (last frame), on the picture or elsewhere.
        if (controls.keyboard_request) kbd_captured = true;
        else if (controls.keyboard_release && kbd_captured) release_keys();
        controls.keyboard_request = controls.keyboard_release = false;
        controls.keyboard_captured = kbd_captured;
        // The mouse, over the picture: its place (once a frame, when it changed) and its buttons.
        {
            const ImGuiIO& io = ImGui::GetIO();
            uint8_t buttons = 0;
            if (controls.pic_hovered && controls.pic_w > 0 && controls.pic_h > 0) {
                const int x = std::clamp(int((io.MousePos.x - controls.pic_x) / controls.pic_w * 1920.0f), 0, 1919);
                const int y = std::clamp(int((io.MousePos.y - controls.pic_y) / controls.pic_h * 1080.0f), 0, 1079);
                if (x != sent_x || y != sent_y) {
                    controls.input.push_back(InputEvent{true, true, 0, false, x, y, 0});
                    sent_x = x;
                    sent_y = y;
                }
                wheel_turned += io.MouseWheel;               // (a touchpad turns it by parts of a step)
                const int steps = int(wheel_turned);
                if (steps) {
                    controls.input.push_back(InputEvent{true, false, 0, false, 0, 0, sent_buttons, steps});
                    wheel_turned -= float(steps);
                }
                buttons = uint8_t((io.MouseDown[0] ? 1 : 0) | (io.MouseDown[1] ? 2 : 0) | (io.MouseDown[2] ? 4 : 0));
            }
            if (buttons != sent_buttons) {                   // (leaving the picture lets go of them)
                controls.input.push_back(InputEvent{true, false, 0, false, 0, 0, buttons});
                sent_buttons = buttons;
            }
        }

        // Exchange controls/snapshot/picture with the sim thread.
        const bool new_frame = host.Exchange(controls, snap, pic, received);
        term.Feed(received);
        if (new_frame && !pic.pixels.empty()) {
            if (pic.w != tex_w || pic.h != tex_h) {
                SDL_DestroyTexture(screen);
                tex_w = pic.w;
                tex_h = pic.h;
                screen = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, tex_w, tex_h);
            }
            SDL_UpdateTexture(screen, nullptr, pic.pixels.data(), tex_w * 4);
        }
        // How the picture was drawn last frame decides how to prepare it for this one.
        const float ps = controls.picture_scale;
        const bool fractional = ps != std::floor(ps);
        const int k = ps < 1.0f ? std::max(1, int(1.0f / ps)) : 1;
        if (fractional && !pic.pixels.empty() && (new_frame || k != smooth_k || !smooth)) {
            make_smooth(pic, k);
            smooth_k = k;
        }
        SDL_Texture* shown = (fractional && smooth) ? smooth : screen;

        // Remember where the window is (saved with the layout).
        const Uint32 wflags = SDL_GetWindowFlags(window);
        placement.maximized = (wflags & SDL_WINDOW_MAXIMIZED) != 0;
        if (!placement.maximized && !(wflags & SDL_WINDOW_MINIMIZED)) {
            SDL_GetWindowPosition(window, &placement.x, &placement.y);
            SDL_GetWindowSize(window, &placement.w, &placement.h);
            placement.valid = true;
        }

        ApplyUiScale(controls.ui_scale);
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        DrawUi(ImTextureID(intptr_t(shown)), tex_w, tex_h, snap, term, controls);
        if (!ui_focus.empty() && frame_count == 2) ImGui::SetWindowFocus(ui_focus.c_str());
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 18, 18, 24, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        ++frame_count;
        if (dev_shot && frame_count >= ui_frames) {
            int out_w = 0, out_h = 0;
            SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
            std::vector<uint32_t> px(size_t(out_w) * out_h);
            SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, px.data(), out_w * 4);
            SavePpm(ui_shot, px.data(), out_w, out_h);
            quit = true;
        }
        SDL_RenderPresent(renderer);   // waits for the display refresh (vsync)
        if (dev_shot) std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    {
        const double secs = Seconds(Clock::now() - session_t0).count();
        std::fprintf(stderr, "Lab bench: %d GUI frames in %.1f s, master clock averaged %.2f MHz\n", frame_count,
                     secs, snap.cycles / secs / 1e6);
    }
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyTexture(screen);
    if (smooth) SDL_DestroyTexture(smooth);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
