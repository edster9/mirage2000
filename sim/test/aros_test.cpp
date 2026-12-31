// ============================================================================
// Mirage 2000 — make test-aros (sim/test/aros_test.cpp)
// ============================================================================
// AROS on the Mirage 2000 (the AROS study, steps C and D). Two images from our
// AROS fork (arch/riscv-mirage2000), each wrapped as a KICK image
// (sw/tools/elf2kick.py) and loaded by the boot ROM like any Kickstart:
//
//   1. core-tests: the kernel alone. Exec comes up on our CPU model, our timer
//      and our UART, and AROS's kernel self-tests run (the scheduler, the FPU
//      across task switches, Disable(), cache clearing, pre-emption).
//   2. core-shell: the Kickstart with the shell on the serial port. With no
//      disk, DOS boots from ECON: (econsole: a console on the kernel's raw
//      debug channel, our UART) to AROS's shell; the test types commands and
//      reads the answers.
//   3. core: the Kickstart as it boots for real, display and all: with no
//      disk, AROS opens its "no boot media" screen through irisgfx.hidd, the
//      driver for Iris. The test watches the monitor, checks the picture and
//      saves it (build/aros/screen.ppm).
//
// Needs the AROS build (make aros: ../aros-build/mirage2000-riscv).
// ============================================================================
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "fat32.h"
#include "machine.h"

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}
static bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// A machine booting from this flash image (and with this SD card in its slot).
static Machine* Boot(int argc, char** argv, const char* flash, const char* card = nullptr) {
    static std::vector<std::string> args;
    static std::vector<char*> av;
    args.assign(argv, argv + argc);
    args.insert(args.end(), {"--flash", flash});
    if (card) args.insert(args.end(), {"--sd", card});
    av.clear();
    for (auto& a : args) av.push_back(a.data());
    Machine* m = new Machine(int(av.size()), av.data());
    m->Reset();
    return m;
}

// Run until the serial output (since the last call) contains `want`; print it as it comes.
static std::string Until(Machine& m, const std::string& want, int max_ms) {
    std::string heard;
    for (int ms = 0; ms < max_ms; ++ms) {
        m.Run(uint64_t(kClockHz / 1000));
        const std::string got = m.Serial().TakeReceived();
        heard += got;
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
        if (Has(heard, want)) break;
    }
    return heard;
}

// A character as the keys a person would press: its USB code, and Shift or not.
static bool UsbKey(char ch, uint8_t& code, bool& shift) {
    shift = false;
    if (ch >= 'a' && ch <= 'z') { code = uint8_t(4 + ch - 'a'); return true; }
    if (ch >= 'A' && ch <= 'Z') { code = uint8_t(4 + ch - 'A'); shift = true; return true; }
    if (ch >= '1' && ch <= '9') { code = uint8_t(30 + ch - '1'); return true; }
    switch (ch) {
        case '0': code = 39; return true;
        case '\n': code = 40; return true;                 // Enter
        case ' ': code = 44; return true;
        case '-': code = 45; return true;
        case '.': code = 55; return true;
        case '/': code = 56; return true;
        case ':': code = 51; shift = true; return true;    // Shift + ;
        case '>': code = 55; shift = true; return true;    // Shift + .
        default: return false;
    }
}

// Type on the keyboard plugged into Ida: every key down, then up, as a person would.
static void TypeKeys(Machine& m, const std::string& text) {
    for (char ch : text) {
        uint8_t code;
        bool shift;
        if (!UsbKey(ch, code, shift)) continue;
        if (shift) m.KeyEvent(0xE1, true);                 // left Shift
        m.KeyEvent(code, true);
        m.KeyEvent(code, false);
        if (shift) m.KeyEvent(0xE1, false);
    }
}

// A copy of a card image (a part that writes to its card works on a copy).
static void CopyCard(const char* from, const char* to) {
    std::FILE* in = std::fopen(from, "rb");
    std::FILE* out = std::fopen(to, "wb");
    if (in && out) {
        static char b[1 << 20];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, in)) > 0) std::fwrite(b, 1, n, out);
    }
    if (in) std::fclose(in);
    if (out) std::fclose(out);
}

// Where AROS's mouse pointer is on the picture (its red, top-left corner); -1 if not seen.
static void FindPointer(const Monitor& mon, int& px, int& py) {
    const auto& f = mon.Frame();
    px = py = -1;
    for (int y = 0; y < mon.Height() && px < 0; ++y)
        for (int x = 0; x < mon.Width(); ++x) {
            const uint32_t c = f[size_t(y) * mon.Width() + x] & 0xFFFFFF;
            if (c == 0xEE0000 || c == 0xDD0000) { px = x; py = y; break; }
        }
}

int main(int argc, char** argv) {
    // AROS_PART=3 make test-aros: just one part (while working on it)
    const char* only = std::getenv("AROS_PART");
    auto part = [&](int n) { return !only || std::atoi(only) == n; };
    if (part(1)) {
    std::printf("== 1. The kernel and its self-tests (build/aros/flash-tests.bin)\n");
    Machine& m = *Boot(argc, argv, "build/aros/flash-tests.bin");

    // Up to 4 s of machine time: the pre-emption test alone runs for 1 s of mtime.
    std::string heard;
    for (int ms = 0; ms < 4000; ++ms) {
        m.Run(uint64_t(kClockHz / 1000));
        const std::string got = m.Serial().TakeReceived();
        heard += got;
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
        if (Has(heard, "[mirage2000] PASS") || Has(heard, "[mirage2000] FAIL") || Has(heard, "fatal") ||
            Has(heard, "halting")) break;
    }
    std::printf("\n-------------------------------\n");
    Check(Has(heard, "Kickstart 51.0 from the flash") && Has(heard, "checksum OK"),
          "the boot ROM loads AROS's kernel as a KICK image (checksum OK)");
    Check(Has(heard, "AROS/riscv mirage2000-riscv"), "AROS's first words on the Mirage 2000");
    Check(Has(heard, "exec:      ThisTask = Exec Bootstrap Task"), "Exec runs its bootstrap task");
    Check(Has(heard, "OpenLibrary(utility)") && !Has(heard, "OpenLibrary(utility) = 0x00000000"),
          "Exec opens a library");
    for (const char* t : {"testsched", "testfpu", "testdisable", "testcache", "testpreempt"})
        Check(Has(heard, std::string("[") + t + "] PASS"), std::string("AROS kernel self-test: ") + t);
    Check(Has(heard, "[mirage2000] PASS"), "[mirage2000] PASS");
    std::printf("(%.2f s of machine time)\n", double(m.Cycles()) / kClockHz);
    delete &m;
    }

    if (part(2)) {
    std::printf("\n== 2. DOS and the shell (build/aros/flash-shell.bin)\n");
    Machine& d = *Boot(argc, argv, "build/aros/flash-shell.bin");
    std::string boot = Until(d, "1> ", 6000);
    Check(Has(boot, "Licensed under the AROS Public License."), "DOS boots: AROS's banner on the serial port");
    Check(Has(boot, "1> "), "the shell's prompt: 1>");
    std::printf("(the prompt after %.2f s of machine time)\n", double(d.Cycles()) / kClockHz);
    // Type commands, as a person at the serial terminal would.
    auto type = [&](const std::string& cmd, const std::string& expect, const std::string& what) {
        d.Serial().Send(cmd + "\r");
        const std::string out = Until(d, "1> ", 3000);
        Check(Has(out, expect), what);
        return out;
    };
    type("echo Hello from AROS on the Mirage 2000", "Hello from AROS on the Mirage 2000", "echo: the shell runs a command and prints");
    // (Version, Avail, Dir ... are disk commands, C:: no disk yet. These are the shell's own.)
    type("set machine Mirage 2000", "1> ", "set: a shell variable");
    type("echo $machine is running AROS", "Mirage 2000 is running AROS", "echo $machine: the shell expands it");
    type("resident", "Echo", "resident: the commands built into the ROM");
    type("fault 205", "object not found", "fault 205: DOS explains an error number (\"object not found\")");
    delete &d;
    }

    if (part(4)) {
    std::printf("\n== 4. AROS's first disk: the SD card (build/aros/flash-shell.bin + build/aros/card.img)\n");
    Machine& d = *Boot(argc, argv, "build/aros/flash-shell.bin",
                       std::getenv("AROS_CARD") ? std::getenv("AROS_CARD") : "build/aros/card.img");
    std::string boot = Until(d, "1> ", 20000);
    Check(Has(boot, "[sdspi] SD card: 64 MB"), "sdspi.device finds the card (64 MB)");
    Check(Has(boot, "1> "), "the shell's prompt: 1>");
    std::printf("(the prompt after %.2f s of machine time)\n", double(d.Cycles()) / kClockHz);
    auto type = [&](const std::string& cmd, const std::string& expect, const std::string& what, int ms = 20000) {
        d.Serial().Send(cmd + "\r");
        const std::string out = Until(d, "1> ", ms);
        Check(Has(out, expect), what);
        return out;
    };
    type("dir SYS:", "AROS.boot", "dir SYS: lists the card (C, L, Libs, Devs, S, AROS.boot)");
    type("dir SYS:S", "Startup-Sequence", "dir SYS:S: our Startup-Sequence is there");
    type("version", "Kickstart 51", "version: a command loaded from the card (C:Version)");
    const std::string mem = type("avail", "chip", "avail: the memory (C:Avail)");
    Check(Has(mem, "fast"), "avail: chip and fast memory");
    type("info", "Mirage2000", "info: the card's FAT32 partition and its volume, Mirage2000 (C:Info)");
    // Every byte right, with interrupts running: AROS's checksums of three files on the
    // card against the PC's (build/aros/card.sha256, written when the card is made).
    // (Day 3: the CPU model took interrupts inside an instruction, and a read lost a byte.)
    if (std::FILE* f = std::fopen("build/aros/card.sha256", "r")) {
        std::string cmd = "Sha256Sum", sums;
        std::vector<std::string> want;
        char line[512];
        while (std::fgets(line, sizeof line, f)) {
            const std::string l(line);
            const size_t sp = l.find(' ');
            if (sp == std::string::npos) continue;
            want.push_back(l.substr(0, sp));
            std::string path = l.substr(sp);
            path.erase(0, path.find_first_not_of(" *"));
            path.erase(path.find_last_not_of("\r\n") + 1);
            cmd += " SYS:" + path;
        }
        std::fclose(f);
        const std::string out = type(cmd, "1> ", "Sha256Sum runs", 120000);
        int right = 0;
        for (const auto& w : want) right += Has(out, w);
        Check(right == int(want.size()) && right > 0,
              "every byte read from the card is right: " + std::to_string(right) + " of " +
                  std::to_string(want.size()) + " SHA-256 checksums match the PC's");
    } else {
        Check(false, "build/aros/card.sha256 (made with the card: make aros)");
    }
    delete &d;
    }

    if (part(3)) {
    std::printf("\n== 3. The display: AROS's own screen on Iris (build/aros/flash.bin)\n");
    Machine& g = *Boot(argc, argv, "build/aros/flash.bin", std::getenv("AROS_NOCARD") ? nullptr : "build/aros/card.img");
    const Monitor& mon = g.Screen();
    // Run until the monitor shows a picture with something on it (not one color),
    // and that picture holds still for a few frames (the screen has been drawn).
    std::string log;
    auto colors = [&](const std::vector<uint32_t>& f) {
        std::vector<uint32_t> seen;
        for (size_t i = 0; i < f.size() && seen.size() < 300; i += 7)
            if (std::find(seen.begin(), seen.end(), f[i]) == seen.end()) seen.push_back(f[i]);
        return seen.size();
    };
    // Until a driver switches it on, Iris passes the test pattern through: the first
    // picture the monitor shows. AROS's screen must be something else.
    std::vector<uint32_t> last, pattern;
    int steady = 0;
    // (AROS_FRAMES=n: run at least n frames first, to see what comes later)
    const int min_frames = std::getenv("AROS_FRAMES") ? std::atoi(std::getenv("AROS_FRAMES")) : 0;
    // (Still isn't enough: drawing pauses. Since Day 5 the CPU draws through Mira into the SDRAM,
    //  more slowly than into block RAM, and a pause came before the window: wait for its text too.)
    auto banner_text = [&](const std::vector<uint32_t>& f) {
        int n = 0;
        if (mon.Width() == 1920)
            for (int y = 32; y < 96; ++y)
                for (int x = 16; x < 1200; ++x) n += (f[size_t(y) * 1920 + x] & 0xFFFFFF) == 0;
        return n;
    };
    for (int frames = 0; frames < std::max(900, min_frames) &&
                         (steady < 10 || frames < min_frames || banner_text(last) <= 2000); ++frames) {
        g.Run(kClocksPerFrame);
        const std::string got = g.Serial().TakeReceived();
        log += got;
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
        const auto& f = mon.Frame();
        if (mon.Status().state == MonitorStatus::Locked && pattern.empty() && mon.FrameSerial() > 1) pattern = f;
        if (mon.Status().state == MonitorStatus::Locked && !pattern.empty() && f != pattern && colors(f) > 1) {
            steady = (f == last) ? steady + 1 : 0;
            last = f;
        }
    }
    std::printf("\n-------------------------------\n");
    std::printf("Monitor: %s; %.2f s of machine time\n", mon.Status().Describe().c_str(), double(g.Cycles()) / kClockHz);
    const auto& f = mon.Frame();
    const int W = mon.Width(), H = mon.Height();
    Check(mon.Status().state == MonitorStatus::Locked && W == 1920 && H == 1080, "the monitor shows 1920 x 1080");
    Check(!Has(log, "Alert") && !Has(log, "alert") && !Has(log, "crashed"), "no alert on the serial port");
    const size_t n = colors(f);
    Check(!pattern.empty() && f != pattern, "the picture is no longer Iris's test pattern (a driver switched Iris on)");
    Check(n > 1 && n <= 16, "AROS's screen is on the display (" + std::to_string(n) + " colors: a 16-color screen)");
    Check(steady >= 10, "the picture holds still (the screen is drawn)");
    // 960 x 540 shown x2: every 2 x 2 block of the picture is one pixel of the screen.
    bool x2 = W == 1920 && H == 1080;
    for (int y = 0; x2 && y < H; y += 2)
        for (int x = 0; x2 && x < W; x += 2) {
            const uint32_t p = f[size_t(y) * W + x];
            x2 = f[size_t(y) * W + x + 1] == p && f[size_t(y + 1) * W + x] == p && f[size_t(y + 1) * W + x + 1] == p;
        }
    Check(x2, "a 960 x 540 screen shown x2 (every 2 x 2 block of the picture is one screen pixel)");
    // DOS's boot console: a window with AROS's banner and the shell's prompt. Text is
    // the window's text pen (black) inside its grey background: count it where the
    // banner's four lines go (with no text, the window is empty: the Day 3 lesson).
    auto count = [&](uint32_t color, int x0, int y0, int x1, int y1) {
        int n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) n += (f[size_t(y) * W + x] & 0xFFFFFF) == color;
        return n;
    };
    const int text = W == 1920 ? count(0x000000, 16, 32, 1200, 96) : 0;
    Check(text > 2000, "text on the screen: AROS's banner in the boot console window (" + std::to_string(text) +
                           " text pixels)");
    const int prompt = W == 1920 ? count(0x000000, 8, 96, 40, 112) : 0;
    Check(prompt > 20, "the shell's prompt (1>) below it");
    if (SavePpm("build/aros/screen.ppm", f.data(), W, H)) std::printf("Saved build/aros/screen.ppm\n");
    delete &g;
    }

    if (part(5)) {
    std::printf("\n== 5. The keyboard and the mouse on Ida (build/aros/flash.bin + a copy of the card)\n");
    CopyCard("build/aros/card.img", "build/aros/card-typed.img");   // a copy of the card: this part writes to it
    Machine& k = *Boot(argc, argv, "build/aros/flash.bin", "build/aros/card-typed.img");
    const Monitor& mon = k.Screen();
    // Until the Startup-Sequence is done and the screen holds still (the prompt waits).
    std::vector<uint32_t> last;
    int steady = 0;
    for (int frames = 0; frames < 900 && steady < 20; ++frames) {
        k.Run(kClocksPerFrame);
        k.Serial().TakeReceived();
        if (mon.Status().state == MonitorStatus::Locked && mon.FrameSerial() > 30) {
            steady = (mon.Frame() == last) ? steady + 1 : 0;
            last = mon.Frame();
        }
    }
    std::printf("(the prompt waits after %.2f s of machine time)\n", double(k.Cycles()) / kClockHz);
    int x0, y0;
    FindPointer(mon, x0, y0);
    Check(x0 >= 0, "AROS's pointer is on the screen (at " + std::to_string(x0) + "," + std::to_string(y0) + ")");

    // The keyboard: a command typed into the window on the screen, which writes a file.
    TypeKeys(k, "echo typed on the Mirage 2000 >SYS:typed.txt\n");
    for (int frames = 0; frames < 600; ++frames) k.Run(kClocksPerFrame);   // 10 s: typed, run, written
    // The mouse: 100 to the right and 60 down, in a few reports.
    for (int i = 0; i < 4; ++i) k.MouseEvent(25, 15, 0);
    for (int frames = 0; frames < 30; ++frames) k.Run(kClocksPerFrame);
    int x1, y1;
    FindPointer(mon, x1, y1);
    Check(x1 > x0 + 50 && y1 > y0 + 30, "the mouse moves the pointer: right and down (now at " +
                                         std::to_string(x1) + "," + std::to_string(y1) + ")");
    // A tablet (the lab bench's own mouse, over the picture): an absolute place, and the
    // pointer goes exactly there (960 x 540 shown x2: (800, 400) is screen pixel (400, 200)).
    k.TabletEvent(800, 400);
    for (int frames = 0; frames < 30; ++frames) k.Run(kClocksPerFrame);
    int x2, y2;
    FindPointer(mon, x2, y2);
    Check(std::abs(x2 - 800) <= 1 && std::abs(y2 - 400) <= 1,
          "a tablet points at (800, 400): the pointer goes exactly there (now at " + std::to_string(x2) + "," +
              std::to_string(y2) + ")");
    if (SavePpm("build/aros/screen-typed.ppm", mon.Frame().data(), mon.Width(), mon.Height()))
        std::printf("Saved build/aros/screen-typed.ppm\n");
    delete &k;

    // What the typed command wrote, read from the card image on the PC side.
    FileDevice dev;
    std::vector<uint8_t> data;
    bool read = false;
    if (dev.Open("build/aros/card-typed.img")) {
        Fat32 fs(dev);
        read = fs.Mount() && fs.ReadFile("/TYPED.TXT", data);
    }
    const std::string text(data.begin(), data.end());
    Check(read && Has(text, "typed on the Mirage 2000"),
          "typed on Ida's keyboard, the shell ran it: SYS:typed.txt says \"" +
              text.substr(0, text.find('\n')) + "\"");
    }
 // 6. The Workbench (Day 4): only when asked for (AROS_PART=6, make test-workbench): the whole
    //    system on its own card, a long boot at the lab bench's speed (minutes).
    //    AROS_PART=7: the same boot, then the mouse's wheel and the windows' order (a part of its own,
    //    so they can run side by side). AROS_PART=8: a window dragged whole and fast (Opaque).
    if (only && std::atoi(only) >= 6 && std::atoi(only) <= 8) {
    const int part = std::atoi(only);
    const bool order = part == 7;
    std::printf("\n== 6. The Workbench (build/aros/flash.bin + a copy of build/aros/workbench.img)\n");
    // Exploring (the tools of the Day 4 hunt), instead of the test:
    //   AROS_FRAMES=n     just run n frames (AROS_SNAP=n: a picture every n frames, AROS_SNAPNAME=path prefix)
    //   AROS_SEND="a|b"   type commands on the serial port, each at the next 1> prompt (with
    //                     AROS_FLASH=build/aros/flash-shell.bin: the boot console on the serial port)
    //   AROS_PCS=n        from frame n on, note where the CPU is, 64 times a frame; at the end the places it was
    //                     at most often, and the main memory in build/aros/memory.bin (AROS_MEMORY=another file)
    //   AROS_WBCARD=img   start from another card; AROS_RUNCARD=img: another name for its copy
    const bool explore = std::getenv("AROS_FRAMES") || std::getenv("AROS_SEND");
    const char* run_card = std::getenv("AROS_RUNCARD") ? std::getenv("AROS_RUNCARD") : order ? "build/aros/workbench-run7.img" : part == 8 ? "build/aros/workbench-run8.img" : "build/aros/workbench-run.img";
    CopyCard(std::getenv("AROS_WBCARD") ? std::getenv("AROS_WBCARD") : "build/aros/workbench.img", run_card);
    Machine& w = *Boot(argc, argv, std::getenv("AROS_FLASH") ? std::getenv("AROS_FLASH") : "build/aros/flash.bin", run_card);
    const Monitor& mon = w.Screen();
    std::string heard;
    const int pcs_from = std::getenv("AROS_PCS") ? std::atoi(std::getenv("AROS_PCS")) : 0;
    std::map<uint32_t, int> pcs;
    int frames_run = 0;
    auto frame = [&]() {
        if (pcs_from && ++frames_run >= pcs_from)
            for (int i = 0; i < 64; ++i) {
                w.Run(kClocksPerFrame / 64);
                ++pcs[w.Cpu().cpu.pc];
            }
        else
            w.Run(kClocksPerFrame);
        const std::string got = w.Serial().TakeReceived();
        heard += got;
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
    };
    auto seconds = [&]() { return double(w.Cycles()) / kClockHz; };
    if (explore) {
        const int frames_max = std::getenv("AROS_FRAMES") ? std::atoi(std::getenv("AROS_FRAMES")) : 3600;
        const int snap = std::getenv("AROS_SNAP") ? std::atoi(std::getenv("AROS_SNAP")) : 600;
        std::vector<std::string> sends;
        if (const char* e = std::getenv("AROS_SEND")) {
            const std::string all = e;
            for (size_t at = 0; at <= all.size();) {
                const size_t bar = std::min(all.find('|', at), all.size());
                sends.push_back(all.substr(at, bar - at));
                at = bar + 1;
            }
        }
        for (int frames = 1; frames <= frames_max; ++frames) {
            frame();
            if (!sends.empty() && Has(heard, "1> ")) {
                w.Serial().Send(sends.front() + "\r");
                sends.erase(sends.begin());
                heard.clear();
            }
            // (AROS_SNAPLAST=1: only once the last command has been typed)
            if (snap > 0 && frames % snap == 0 && !(std::getenv("AROS_SNAPLAST") && !sends.empty()) && mon.Status().state == MonitorStatus::Locked) {
                const std::string name = std::string(std::getenv("AROS_SNAPNAME") ? std::getenv("AROS_SNAPNAME")
                                                                                   : "build/aros/wb") +
                                         "-" + std::to_string(frames) + ".ppm";
                SavePpm(name, mon.Frame().data(), mon.Width(), mon.Height());
                std::printf("\n[%.1f s of machine time: %s]\n", seconds(), name.c_str());
            }
        }
        if (pcs_from) {
            std::vector<std::pair<int, uint32_t>> most;
            for (const auto& [pc, n] : pcs) most.push_back({n, pc});
            std::sort(most.rbegin(), most.rend());
            std::printf("\nWhere the CPU was:\n");
            for (size_t i = 0; i < most.size() && i < 60; ++i) std::printf("  %6d x %08X\n", most[i].first, most[i].second);
            const char* name = std::getenv("AROS_MEMORY") ? std::getenv("AROS_MEMORY") : "build/aros/memory.bin";
            if (std::FILE* f = std::fopen(name, "wb")) {
                uint8_t v;
                for (uint32_t a = 0; a < 0x08000000 && w.Cpu().PeekDdr(a, v); ++a) std::fputc(v, f);
                std::fclose(f);
            }
        }
    } else {
        const int W = 1920, H = 1080;
        // Run until the picture holds still for `still` frames (at most `max` frames); true if it did.
        auto settle = [&](int still, int max) {
            std::vector<uint32_t> last;
            int same = 0;
            for (int f = 0; f < max; ++f) {
                frame();
                if (mon.Status().state != MonitorStatus::Locked) continue;
                same = (mon.Frame() == last) ? same + 1 : 0;
                last = mon.Frame();
                if (same >= still) return true;
            }
            return false;
        };
        auto save = [&](const char* name) {
            if (SavePpm(name, mon.Frame().data(), mon.Width(), mon.Height())) std::printf("Saved %s\n", name);
        };
        auto colors = [&]() {
            std::vector<uint32_t> seen;
            const auto& f = mon.Frame();
            for (size_t i = 0; i < f.size() && seen.size() < 300; i += 7)
                if (std::find(seen.begin(), seen.end(), f[i]) == seen.end()) seen.push_back(f[i]);
            return seen.size();
        };
        // Where two pictures differ (a box), and how many pixels: below the screen's title bar (its
        // memory figure changes) and right of the icons' column (the selected icon changes).
        struct Box { int x0 = W, y0 = H, x1 = -1, y1 = -1; long n = 0; };
        auto diff = [&](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
            Box r;
            for (int y = 44; y < H; ++y)
                for (int x = 170; x < W; ++x)
                    if (a[size_t(y) * W + x] != b[size_t(y) * W + x]) {
                        r.x0 = std::min(r.x0, x); r.y0 = std::min(r.y0, y);
                        r.x1 = std::max(r.x1, x); r.y1 = std::max(r.y1, y);
                        ++r.n;
                    }
            return r;
        };
        auto box = [](const Box& b) {
            return "(" + std::to_string(b.x0) + "," + std::to_string(b.y0) + ")-(" + std::to_string(b.x1) + "," +
                   std::to_string(b.y1) + ")";
        };
        // The pointer, parked in the bottom-right corner while a picture is compared.
        auto park = [&]() { w.TabletEvent(W - 4, H - 4); settle(20, 600); };
        // A click as a hand makes it: the button held for 50 ms, then 50 ms up. (AROS's mouse driver
        // reads Ida's BUTTONS 100 times a second: a press and release within one reading is never seen.)
        auto click = [&]() {
            w.MouseEvent(0, 0, 1);
            for (int f = 0; f < 3; ++f) frame();
            w.MouseEvent(0, 0, 0);
            for (int f = 0; f < 3; ++f) frame();
        };

        // 1. The boot: the screen comes on and holds still (the Workbench is drawn).
        bool desktop = false;
        for (int tries = 0; tries < 12 && !desktop; ++tries)       // up to 12 x 10 s
            desktop = settle(120, 600) && colors() > 150;         // (with its wallpaper: before that, a grey screen)
        std::printf("\n-------------------------------\n(the desktop holds still after %.1f s of machine time)\n", seconds());
        Check(!Has(heard, "Alert") && !Has(heard, "alert") && !Has(heard, "crashed"), "no alert on the serial port");
        Check(desktop, "the Workbench comes up: a picture with " + std::to_string(colors()) + " colours that holds still");
        park();
        const std::vector<uint32_t> d0 = mon.Frame();
        save("build/aros/workbench-1-desktop.ppm");
        // Wanderer's screen title bar: light grey along the top, with its text (the memory in it).
        int bar = 0, text = 0;
        for (int x = 0; x < W; ++x) {
            const uint32_t c = d0[size_t(4) * W + x] & 0xFFFFFF;
            bar += (c >> 16) > 0xC0 && ((c >> 8) & 0xFF) > 0xC0 && (c & 0xFF) > 0xC0;
            for (int y = 8; y < 30; ++y) text += (d0[size_t(y) * W + x] & 0xFFFFFF) == 0;
        }
        Check(bar > W * 3 / 4 && text > 300, "Wanderer's screen title bar across the top, with its text (" +
                                                 std::to_string(text) + " text pixels)");

        // 2. A double-click on the card's icon (the second one down, at 960 x 540: (47, 130)):
        //    its drawer window opens.
        const int ix = 47 * 2, iy = 130 * 2;
        w.TabletEvent(ix, iy);
        settle(10, 300);
        click();
        click();
        settle(120, 3600);
        park();
        const std::vector<uint32_t> d1 = mon.Frame();
        save("build/aros/workbench-2-drawer.ppm");
        const Box opened = diff(d0, d1);
        std::printf("(the drawer: %ld pixels changed in %s, %.1f s)\n", opened.n, box(opened).c_str(), seconds());
        Check(opened.n > 100000 && opened.x1 - opened.x0 > 300 && opened.y1 - opened.y0 > 200,
              "a double-click on the Mirage2000 icon opens its drawer: a window " + box(opened));

        if (order) {
            const auto at = [&](const std::vector<uint32_t>& f, int x, int y) { return f[size_t(y) * W + x]; };
            // How much of window `b` (its box, less its frame) looks the same in two pictures.
            auto alike = [&](const std::vector<uint32_t>& a, const std::vector<uint32_t>& c, const Box& b) {
                long same = 0, all = 0;
                for (int y = b.y0 + 40; y < b.y1 - 40; ++y)
                    for (int x = b.x0 + 20; x < b.x1 - 40; ++x) { ++all; same += at(a, x, y) == at(c, x, y); }
                return 100.0 * double(same) / double(all);
            };
            auto percent = [](double v) { char t[32]; std::snprintf(t, sizeof t, "%.1f %%", v); return std::string(t); };
            // The wheel over the drawer: towards you, its icons move up; as many steps back, they're where they were.
            w.TabletEvent((opened.x0 + opened.x1) / 2, (opened.y0 + opened.y1) / 2);
            settle(10, 300);
            for (int i = 0; i < 3; ++i) { w.WheelEvent(-1); for (int f = 0; f < 6; ++f) frame(); }
            settle(60, 1200);
            park();
            const std::vector<uint32_t> down = mon.Frame();
            save("build/aros/workbench-6-wheel.ppm");
            Check(alike(d1, down, opened) < 95, "the wheel, 3 steps towards you: the drawer scrolls (" +
                                                    percent(alike(d1, down, opened)) + " as before)");
            w.TabletEvent((opened.x0 + opened.x1) / 2, (opened.y0 + opened.y1) / 2);
            settle(10, 300);
            w.WheelEvent(3);
            settle(60, 1200);
            park();
            Check(alike(d1, mon.Frame(), opened) > 99.5, "3 steps away from you, at once: back where it was (" +
                                                             percent(alike(d1, mon.Frame(), opened)) + " as before)");

            // A second window, over the first: the RAM Disk's drawer (the first icon). The Workbench opens it
            // a little lower, so the first one's title bar shows above it.
            const std::vector<uint32_t> one = mon.Frame();
            w.TabletEvent(47 * 2, 48 * 2);
            settle(10, 300);
            click();
            click();
            settle(120, 3600);
            park();
            const std::vector<uint32_t> over = mon.Frame();
            save("build/aros/workbench-7-over.ppm");
            Check(alike(one, over, opened) < 90, "the RAM Disk's window lies over the drawer (" +
                                                     percent(alike(one, over, opened)) + " of it to see)");
            // One click in the drawer behind (its title bar): it comes to the front.
            auto press = [&](int x, int y, const char* picture) {
                w.TabletEvent(x, y);
                settle(10, 300);
                click();
                settle(60, 1200);
                park();
                save(picture);
                return alike(one, mon.Frame(), opened);
            };
            const int mx = opened.x0 + 300, my = opened.y0 + 12;       // its title bar
            const int zx = opened.x1 - 24, zy = opened.y0 + 24;        // its depth gadget
            double seen = press(mx, my, "build/aros/workbench-8-front.ppm");
            Check(seen > 98, "one click in the window behind: it comes to the front (" + percent(seen) + " of it to see)");
            seen = press(zx, zy, "build/aros/workbench-9-back.ppm");
            Check(seen < 90, "its depth gadget: to the back (" + percent(seen) + " of it to see)");
            seen = press(zx, zy, "build/aros/workbench-10-front.ppm");
            Check(seen > 98, "its depth gadget again: to the front, and it stays there (" + percent(seen) + " of it to see)");
            Check(!Has(heard, "Alert") && !Has(heard, "[trap]"), "still no alert on the serial port");
        } else if (part == 8) {
            // Commodities/Opaque (started with the Workbench): the window itself moves with the hand, not an
            // outline. Fast, there and back: what it uncovers has to look like the desktop again soon, or old
            // copies trail behind it. `Trail`: what isn't the desktop, away from where the window is or was
            // in the last tenth of a second.
            // (How long a step of the drag takes can't be judged here, the lab bench's memory is quicker than the
            // board's: benchmarks/graphics/movewindow on the board does that.)
            const int gx = (opened.x0 + opened.x1) / 2, gy = opened.y0 + 8;
            w.TabletEvent(gx, gy);
            settle(10, 300);
            w.MouseEvent(0, 0, 1);
            for (int f = 0; f < 6; ++f) frame();
            std::vector<std::pair<int, int>> places(6, {0, 0});
            long worst = 0, late = 0, frames = 0;
            bool whole = false;
            const auto t0 = seconds();
            for (int step = 0; step <= 60; ++step) {
                const int k = step <= 24 ? step : step <= 48 ? 48 - step : 0;      // there, back, and a rest
                const int dx = 32 * k, dy = 14 * k;
                if (step <= 48) w.TabletEvent(gx + dx, gy + dy);
                for (int f = 0; f < 2; ++f) {
                    frame();
                    places.erase(places.begin());
                    places.push_back({dx, dy});
                    int x0 = W, y0 = H, x1 = 0, y1 = 0;
                    for (const auto& p : places) {
                        x0 = std::min(x0, opened.x0 + p.first - 40); y0 = std::min(y0, opened.y0 + p.second - 40);
                        x1 = std::max(x1, opened.x1 + p.first + 40); y1 = std::max(y1, opened.y1 + p.second + 40);
                    }
                    const auto& now = mon.Frame();
                    long trail = 0;
                    for (int y = 44; y < H; ++y)
                        for (int x = 170; x < W; ++x)
                            trail += !(x >= x0 && x <= x1 && y >= y0 && y <= y1) && now[size_t(y) * W + x] != d0[size_t(y) * W + x];
                    if (trail > worst) { worst = trail; save("build/aros/workbench-11-trail.ppm"); }
                    late += trail > 20000;
                    ++frames;
                }
                if (step == 24) {                                  // all the way there: a window, not an outline?
                    for (int f = 0; f < 12; ++f) frame();
                    const Box there = diff(d0, mon.Frame());
                    whole = there.n > 100000 && std::abs(there.x1 - opened.x1 - 32 * 24) <= 8;
                    save("build/aros/workbench-12-there.ppm");
                }
            }
            std::printf("(the drag: %.1f s; the longest trail %ld pixels, %ld of %ld pictures with one)\n",
                        seconds() - t0, worst, late, frames);
            Check(whole, "dragged fast, the whole window moves, not an outline");
            Check(late == 0, "it leaves no trail of old copies behind");
            w.MouseEvent(0, 0, 0);
            settle(60, 1200);
            park();
            const Box rest = diff(d1, mon.Frame());
            save("build/aros/workbench-13-home.ppm");
            Check(rest.n < 2000, "brought back, everything is as it was (" + std::to_string(rest.n) + " pixels differ)");
            Check(!Has(heard, "Alert") && !Has(heard, "[trap]"), "still no alert on the serial port");
        } else {
        // 3. Drag the window by its title bar: 200 pixels right and 120 down (at 960 x 540: 100, 60).
        //    (Its title bar, not the screen's: that one drags the whole screen down, the Amiga way.)
        const int gx = (opened.x0 + opened.x1) / 2, gy = opened.y0 + 8;
        w.TabletEvent(gx, gy);
        settle(10, 300);
        w.MouseEvent(0, 0, 1);                                    // press on the title bar (and hold)
        settle(10, 300);
        for (int step = 1; step <= 4; ++step) {                    // and move, as a hand would
            w.TabletEvent(gx + 50 * step, gy + 30 * step);
            settle(5, 300);
        }
        w.MouseEvent(0, 0, 0);                                    // let go
        settle(60, 1200);
        park();
        const std::vector<uint32_t> d2 = mon.Frame();
        save("build/aros/workbench-3-moved.ppm");
        const Box moved = diff(d0, d2);
        std::printf("(after the drag: %ld pixels differ from the desktop in %s, %.1f s)\n", moved.n,
                    box(moved).c_str(), seconds());
        // The window's right and bottom edges move by the drag (its left and top may still be
        // inside the old place's trace: the desktop redrawn there).
        Check(std::abs((moved.x1 - opened.x1) - 200) <= 4 && std::abs((moved.y1 - opened.y1) - 120) <= 4,
              "dragged by its title bar, the window moves 200 right and 120 down (now ends at " +
                  std::to_string(moved.x1) + "," + std::to_string(moved.y1) + ")");

        // 4. Drag the whole screen down by its title bar, the Amiga way, and back up. Iris moves it
        //    (nothing is drawn): black above it, the same picture lower down, soon after the hand.
        const int sx = 1000, sy = 10, down = 300;
        w.TabletEvent(sx, sy);
        settle(10, 300);
        w.MouseEvent(0, 0, 1);
        settle(10, 300);
        for (int step = 1; step <= 5; ++step) {
            w.TabletEvent(sx, sy + down / 5 * step);
            for (int f = 0; f < 6; ++f) frame();                   // a tenth of a second a step
        }
        const std::vector<uint32_t> d3 = mon.Frame();
        save("build/aros/workbench-4-screen-down.ppm");
        long black = 0, same = 0, looked = 0;
        for (int y = 0; y < down - 4; ++y)
            for (int x = 0; x < W; ++x) black += (d3[size_t(y) * W + x] & 0xFFFFFF) == 0;
        for (int y = 60; y < H - down; ++y)                        // (below the title bar, whose clock and memory change)
            for (int x = 170; x < W; ++x) {
                ++looked;
                same += d3[size_t(y + down) * W + x] == d2[size_t(y) * W + x];
            }
        Check(black == long(down - 4) * W && same > looked * 99 / 100,
              "the screen dragged down by its title bar: black above it, the same picture " + std::to_string(down) +
                  " lines lower (" + std::to_string(100.0 * same / looked) + " % the same)");
        for (int step = 4; step >= 0; --step) {
            w.TabletEvent(sx, sy + down / 5 * step);
            for (int f = 0; f < 6; ++f) frame();
        }
        w.TabletEvent(sx, 0);                                     // and further up than it goes
        settle(10, 300);
        w.MouseEvent(0, 0, 0);
        settle(30, 600);
        park();
        const Box back = diff(d2, mon.Frame());
        save("build/aros/workbench-5-screen-back.ppm");
        Check(back.n < 2000, "dragged back up, it is where it was (" + std::to_string(back.n) + " pixels differ)");
        }
        std::printf("(%.1f s of machine time in all)\n", seconds());
    }
    delete &w;
    }
    std::printf(g_failures ? "\naros test: FAIL (%d)\n" : "\naros test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
