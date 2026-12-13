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
    for (int frames = 0; frames < std::max(900, min_frames) && (steady < 10 || frames < min_frames); ++frames) {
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
    //    system on its own card, a long boot at the lab bench's speed.
    if (only && std::atoi(only) == 6) {
    std::printf("\n== 6. The Workbench (build/aros/flash.bin + a copy of build/aros/workbench.img)\n");
    // (AROS_FLASH=build/aros/flash-shell.bin: the boot console on the serial port, to read what the
    //  Startup-Sequence says; AROS_RUNCARD: another name for the card's copy, to run two at once)
    const char* run_card = std::getenv("AROS_RUNCARD") ? std::getenv("AROS_RUNCARD") : "build/aros/workbench-run.img";
    // (AROS_WBCARD: another card to start from, for experiments)
    CopyCard(std::getenv("AROS_WBCARD") ? std::getenv("AROS_WBCARD") : "build/aros/workbench.img", run_card);
    Machine& w = *Boot(argc, argv, std::getenv("AROS_FLASH") ? std::getenv("AROS_FLASH") : "build/aros/flash.bin", run_card);
    const Monitor& mon = w.Screen();
    // (AROS_FRAMES=n: how long to watch; AROS_SNAP=n: a picture every n frames)
    const int frames_max = std::getenv("AROS_FRAMES") ? std::atoi(std::getenv("AROS_FRAMES")) : 3600;
    const int snap = std::getenv("AROS_SNAP") ? std::atoi(std::getenv("AROS_SNAP")) : 600;
    // (AROS_SEND="cmd1|cmd2|...": typed on the serial port, each at the next 1> prompt, with the shell Kickstart)
    std::vector<std::string> sends;
    if (const char* e = std::getenv("AROS_SEND")) {
        std::string all = e;
        for (size_t at = 0; at <= all.size();) {
            const size_t bar = std::min(all.find('|', at), all.size());
            sends.push_back(all.substr(at, bar - at));
            at = bar + 1;
        }
    }
    std::string heard;
    for (int frames = 1; frames <= frames_max; ++frames) {
        w.Run(kClocksPerFrame);
        const std::string got = w.Serial().TakeReceived();
        heard += got;
        if (!sends.empty() && Has(heard, "1> ")) {
            w.Serial().Send(sends.front() + "\r");
            sends.erase(sends.begin());
            heard.clear();
        }
        for (char c : got) if (c != '\r') std::putchar(c);
        std::fflush(stdout);
        if (snap > 0 && frames % snap == 0 && mon.Status().state == MonitorStatus::Locked) {
            char name[64];
            std::snprintf(name, sizeof name, "%s-%05d.ppm", std::getenv("AROS_SNAPNAME") ? std::getenv("AROS_SNAPNAME") : "build/aros/wb", frames);
            SavePpm(name, mon.Frame().data(), mon.Width(), mon.Height());
            std::printf("\n[%.1f s of machine time: %s]\n", double(w.Cycles()) / kClockHz, name);
        }
    }
    delete &w;
    }
    std::printf(g_failures ? "\naros test: FAIL (%d)\n" : "\naros test: PASS\n", g_failures);
    return g_failures ? 1 : 0;
}
