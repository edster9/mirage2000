// ============================================================================
// Mirage 2000 — the virtual machine on the lab bench (sim/common/machine.h)
// ============================================================================
// Machine = the Verilated hardware (Vsystem_top, "the motherboard") + everything
// plugged into its pins:
//   - the A25 stand-in (a25.h) on the ahb_* pins: the CPU and its DDR3
//   - a monitor on the video pins
//   - a USB-serial adapter on the uart_* pins
//   - three switches
// Shared by every front-end (the lab bench window, the headless tools, the
// tests); they only differ in how they draw and loop.
//
// The rule (ROADMAP.md, "the pin boundary"): the lab bench talks to the
// computer ONLY through system_top's pins, like lab equipment. The debugger may
// LOOK (the CPU's registers, the program's symbols), never touch.
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <type_traits>
#include <utility>

#include "Vsystem_top.h"
#include "Vsystem_top___024root.h"   // (for the falling-edge shortcut below)
#include "a25.h"
#include "elf.h"
#include "monitor.h"
#include "sdram.h"
#include "sd_card.h"
#include "serial_port.h"
#include "spi_flash.h"
#include "verilated.h"

// The master clock: the pixel clock of 1920 x 1080 at 60 Hz (CEA-861).
constexpr double kClockHz = 148'500'000.0;
// The picture's timing, in master clocks (video_timing.v).
constexpr uint64_t kClocksPerLine = 2200;
constexpr uint64_t kClocksPerFrame = 2200 * 1125;
// The CPU's clock (Sipeed's figure for the A25 in this FPGA).
constexpr double kCpuHz = 800'000'000.0;
// The serial console's speed (rtl/io/uart.v: 148.5 MHz / 1289 per bit).
constexpr double kSerialBaud = 115200.0;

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

// A key or a mouse report for Ida's pins (the keyboard and mouse plugged into the
// machine: the lab bench's own, or a test's).
struct InputEvent {
    bool mouse = false;
    bool tablet = false;       // (mouse) an absolute place on the picture: dx, dy = x, y
    uint8_t code = 0;          // a key: its USB code (SDL's scancodes ARE USB codes)
    bool down = false;         //        pressed / released
    int dx = 0, dy = 0;        // the mouse: a move (any size: sent in steps of up to 127)
    uint8_t buttons = 0;       //            bit 0 left, 1 right, 2 middle
    int wheel = 0;             //            its wheel's steps, + away from you
};

class Machine {
public:
    Machine(int argc, char** argv);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    // Hold reset for a few clocks, then release (the reset button: CPU too).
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
        // The CPU drives its AHB pins for this edge (seeing our chips' answer so far).
        const bool cpu_on = cpu_enabled_ && !top_->reset;
        // Two ports, as on the AE350: the boot ROM's (rom_h*) and our chips' (ahb_*, EXTS).
        if (cpu_on) {
            const bool rom = cpu_.OnRomPort();
            AhbIn in;
            in.hrdata = rom ? top_->rom_hrdata : top_->ahb_hrdata;
            in.hreadyout = rom ? top_->rom_hready : top_->ahb_hreadyout;
            AhbOut out;
            cpu_.AhbEdge(in, out);
            if (rom) {
                top_->rom_haddr = out.haddr;
                top_->rom_htrans = out.htrans;
                top_->ahb_hsel = 0;
                top_->ahb_htrans = 0;
                top_->ahb_hready = 1;
            } else {
                top_->rom_htrans = 0;
                top_->ahb_hsel = out.hsel;
                top_->ahb_haddr = out.haddr;
                top_->ahb_htrans = out.htrans;
                top_->ahb_hwrite = out.hwrite;
                top_->ahb_hsize = out.hsize;
                top_->ahb_hready = out.hready;
                top_->ahb_hwdata = out.hwdata;
            }
        }
        // The keyboard and the mouse: one event on Ida's pins for this edge, now and then.
        const bool input_now = !input_.empty() && cycles_ >= next_input_;
        if (input_now) PutInput();
        // The chip RAM (the SDRAM module on Mira's plug): this edge's answer, and the request taken.
        {
            bool ready, rvalid;
            uint32_t rdata = 0;
            chipram_.Edge(cycles_, top_->cr_req, top_->cr_we, top_->cr_addr, top_->cr_wdata, top_->cr_wstrb,
                          ready, rvalid, rdata);
            top_->cr_ready = ready;
            top_->cr_rvalid = rvalid;
            top_->cr_rdata = rdata;
        }
        MainMemoryPlug();
        top_->clk = 1;
        top_->eval();         // rising edge: every `always @(posedge clk)` block runs
        if (input_now) top_->key_valid = top_->mouse_valid = top_->tablet_valid = 0;
        ++cycles_;
        // The monitor watches the video pins; the serial adapter the UART's.
        monitor_.Sample(top_->vid_hsync, top_->vid_vsync, top_->vid_r, top_->vid_g, top_->vid_b);
        top_->uart_rx = serial_.Clock(top_->uart_tx, !top_->uart_rts_n);
        // The flash chip answers on its SPI pins, the SD card on its own.
        top_->flash_miso = flash_.Clock(top_->flash_cs_n, top_->flash_sck, top_->flash_mosi);
        const uint8_t sd = sd_.Clock(top_->sd_sck, top_->sd_cmd_o, top_->sd_cmd_oe, top_->sd_dat_o, top_->sd_dat_oe);
        top_->sd_cmd_i = sd >> 4;
        top_->sd_dat_i = sd & 15;
        // The CPU runs its share of this clock (5.39 of its cycles); its PLIC sees our
        // interrupt lines first.
        if (cpu_on) {
            cpu_.SetExtInterrupts(top_->cpu_irq);
            cpu_.Run();
        }
    }

    void Run(uint64_t n) {
        for (uint64_t i = 0; i < n; ++i) Tick();
    }
    // Run up to `n` clocks; stop early at a CPU breakpoint. Returns clocks run.
    uint64_t RunUntilBreak(uint64_t n) {
        for (uint64_t i = 0; i < n; ++i) {
            Tick();
            if (cpu_.at_breakpoint) return i + 1;
        }
        return n;
    }
    // Run until the CPU has finished one instruction (or taken a trap); max `limit` clocks.
    void StepInstruction(uint64_t limit = 100'000);

    // ---- A test can BE the CPU (--no-cpu): the A25 model stays off the AHB pins,
    //      and these make transfers on them, clock by clock, as the A25 would.
    //      (Still through the pins: the test is lab equipment in the CPU's place.)
    uint32_t BusTransfer(bool write, uint32_t addr, int size, uint32_t wdata);
    uint32_t BusRead(uint32_t addr) { return BusTransfer(false, addr, 4, 0); }
    void BusWrite(uint32_t addr, uint32_t v) { BusTransfer(true, addr, 4, v); }
    bool CpuEnabled() const { return cpu_enabled_; }
    const Sdram& ChipRam() const { return chipram_; }

    // ---- The pins and what's plugged into them ----
    void SetSwitches(uint8_t sw) { top_->sw = sw & 7; }
    uint8_t Switches() const { return top_->sw; }
    bool Led() const { return top_->led; }
    uint8_t Leds() const { return top_->leds; }
    uint16_t IrqPins() const { return top_->cpu_irq; }      // our interrupt lines to the A25 (EXT_INT)
    const Monitor& Screen() const { return monitor_; }
    SerialPort& Serial() { return serial_; }
    SpiFlash& Flash() { return flash_; }
    SdCard& Sd() { return sd_; }
    // Put a card in the socket ("" = take it out). false: the image can't be opened.
    bool InsertCard(const std::string& path);
    // The keyboard and the mouse (Ida's pins): queued, and put on the pins one at a
    // time, one every kInputClocks (a millisecond).
    void Input(const InputEvent& e) { input_.push_back(e); }
    void KeyEvent(uint8_t usb_code, bool down) { InputEvent e; e.code = usb_code; e.down = down; Input(e); }
    void MouseEvent(int dx, int dy, uint8_t buttons) {
        InputEvent e; e.mouse = true; e.dx = dx; e.dy = dy; e.buttons = held_ = buttons; Input(e);
    }
    // The wheel turns (+ away from you), the buttons as they are
    void WheelEvent(int steps) {
        InputEvent e; e.mouse = true; e.wheel = steps; e.buttons = held_; Input(e);
    }
    void TabletEvent(int x, int y) {
        InputEvent e; e.mouse = true; e.tablet = true; e.dx = x; e.dy = y; Input(e);
    }
    bool InputPending() const { return !input_.empty(); }
    A25& Cpu() { return cpu_; }
    const A25& Cpu() const { return cpu_; }
    uint64_t Cycles() const { return cycles_; }

    // ---- The debugger: look, never touch ----
    // The boot program (build/sw/boot.elf): its symbols, and its bytes for reading
    // the boot ROM in the disassembly. Kickstart's symbols are added to its
    // labels (build/sw/kickstart.elf), so the debugger names both.
    const ElfFile& Program() const { return program_; }
    // Read memory as the debugger sees it: the DDR3, and the boot ROM (from the
    // program file). false: nothing readable there.
    bool DebugRead(uint32_t addr, int size, uint32_t& v) const;
    // Run until the serial output contains `text` (max `max_ms` of machine time).
    // Returns everything received.
    std::string RunUntilSerial(const std::string& text, int max_ms);

private:
    VerilatedContext* ctx_ = nullptr;
    Vsystem_top* top_ = nullptr;
    Vsystem_top___024root* root_ = nullptr;
    uint64_t cycles_ = 0;
    bool cpu_enabled_ = true;
    Monitor monitor_{kClockHz};
    SerialPort serial_{kClockHz, kSerialBaud};
    SpiFlash flash_;
    SdCard sd_;
    Sdram chipram_{kClockHz};      // the chip RAM: the SDRAM module on Mira's plug
    // The main memory's two plugs: Iris's (rtl/mira/scan.v: blocks of 512 bytes) and Bella's
    // (rtl/bella/bella.v: reads and writes, up to 512 bytes). Like the board's (l2cache.v, the
    // DDR3): one piece of work after the other, Iris's first; 13 clocks of the memory's and one for
    // each 16 bytes (100 MHz against ours: 1.5 of ours); a read's first beat ~90 clocks after it began.
    // (Not while nothing is asked: a clock costs a few compares.)
    struct MmAsk { bool bella, we; uint32_t at, n; };
    struct MmBeat { uint64_t due; bool bella; uint32_t d[4]; };
    struct MmPiece { uint32_t d[4]; uint16_t be; };
    std::deque<MmAsk> mm_iris_, mm_bella_;
    std::deque<MmPiece> mm_out_;                              // Bella's beats to write
    std::deque<MmBeat> mm_beats_;                             // the answers on their way
    uint64_t mm_free_ = 0;                                    // when the memory can start on another
    bool mm_quiet_ = false;
    void MainMemoryPlug() {
        const bool ask = top_->mm_req, bask = top_->bm_req, bw = top_->bm_wvalid;
        if (!ask && !bask && !bw && mm_quiet_) return;
        top_->mm_ready = mm_iris_.size() < 8;
        top_->bm_ready = mm_bella_.size() < 8;
        if (ask && top_->mm_ready) mm_iris_.push_back({false, false, uint32_t(top_->mm_at) << 9, 32});
        if (bask && top_->bm_ready) mm_bella_.push_back({true, bool(top_->bm_we), uint32_t(top_->bm_at) << 4, uint32_t(top_->bm_n) + 1});
        if (bw) {
            MmPiece p;
            for (int i = 0; i < 4; ++i) p.d[i] = top_->bm_wdata[i];
            p.be = top_->bm_wbe;
            mm_out_.push_back(p);
        }
        top_->bm_wready = mm_out_.size() < 96;
        if (cycles_ >= mm_free_ && !(mm_iris_.empty() && mm_bella_.empty())) {
            auto& q = mm_iris_.empty() ? mm_bella_ : mm_iris_;
            const MmAsk a = q.front();
            q.pop_front();
            mm_free_ = cycles_ + (a.n + 13) * 3 / 2;
            for (uint32_t i = 0; i < a.n; ++i) {
                if (a.we) {
                    if (mm_out_.empty()) break;               // (a write before its beats: her mistake)
                    cpu_.MemoryWrite(a.at + 16 * i, mm_out_.front().d, mm_out_.front().be);
                    mm_out_.pop_front();
                } else {
                    MmBeat b{cycles_ + 90 + i * 3 / 2, a.bella, {}};
                    cpu_.MemoryBeat(a.at + 16 * i, b.d);
                    mm_beats_.push_back(b);
                }
            }
        }
        top_->mm_valid = top_->bm_rvalid = 0;
        if (!mm_beats_.empty() && cycles_ >= mm_beats_.front().due) {
            const MmBeat& b = mm_beats_.front();
            for (int i = 0; i < 4; ++i) top_->mm_data[i] = b.d[i];
            (b.bella ? top_->bm_rvalid : top_->mm_valid) = 1;
            mm_beats_.pop_front();
        }
        mm_quiet_ = mm_iris_.empty() && mm_bella_.empty() && mm_out_.empty() && mm_beats_.empty() && !top_->mm_valid && !top_->bm_rvalid;
    }
    std::deque<InputEvent> input_;
    uint64_t next_input_ = 0;
    // One event a millisecond, as fast as a USB keyboard or mouse reports (they're polled
    // every 1 to 10 ms). Faster, and a burst (a test typing a line at once) would overflow
    // Ida's queue of 16 between two of AROS's looks (100 a second): found on Day 3.
    static constexpr uint64_t kInputClocks = kClockHz / 1000;
    // A mouse button stays as it is for at least 20 ms of machine time (two of AROS's looks at
    // Ida's BUTTONS, 100 a second). At the lab bench's few percent of real speed, a real click
    // (~100 ms) would last only a few machine milliseconds, and could fall between two looks
    // (Day 4). Real hardware runs at full speed: it's the lab bench that compresses the hand.
    static constexpr uint64_t kButtonClocks = kClockHz / 50;
    uint8_t buttons_ = 0;
    uint8_t held_ = 0;                          // the buttons of the last event queued
    uint64_t buttons_changed_ = 0;
    void PutInput();
    A25 cpu_;
    ElfFile program_;
};

// ---------------------------------------------------------------------------
// Headless tools (no window): `--screenshot`, `--bench`.
// ---------------------------------------------------------------------------
// Show `frames` complete pictures (after the monitor locks on) with the switches at
// `switches`, then save the monitor's picture as a PPM file. Returns the exit code.
int RunScreenshot(int argc, char** argv, const std::string& path, int frames, int switches);
// Measure the simulation's speed (master clocks per second) for `seconds`.
int RunBenchmark(int argc, char** argv, double seconds, int switches);
// Save 0xAARRGGBB pixels as a PPM file (the simplest picture format there is).
bool SavePpm(const std::string& path, const uint32_t* px, int w, int h);
