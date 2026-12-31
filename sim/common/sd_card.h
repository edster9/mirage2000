// ============================================================================
// Mirage 2000 — a virtual SD card in the socket (sim/common/sd_card.h)
// ============================================================================
// Like the virtual USB-serial adapter, this is lab equipment clipped onto the
// board's pins: it watches the card's clock, CMD and DAT0..3 every clock and
// drives CMD and DAT back, speaking an SD card's native protocol ("SD bus"),
// backed by a disk image file. (Until board day 2 it spoke SPI: the Mirage 64's.)
//
// What a card does (the parts we need). A command is 48 bits on CMD: 0 1, six
// bits "which", a 32-bit argument, CRC-7, 1. A wrong checksum, or a command that
// makes no sense right now: no answer at all. Otherwise it answers on CMD:
//
//   CMD0   go idle (reset): one data wire, default speed      no answer
//   CMD8   interface condition, argument 0x1AA                 R7: the same back
//   CMD55  "the next command is an app command"                R1 (the card's status)
//   ACMD41 start up; bit 31 of the answer = done               R3 (its OCR, no checksum)
//   CMD2   who are you?                                        R2 (136 bits: the CID)
//   CMD3   take an address (RCA)                               R6 (the address)
//   CMD9   how big are you? (the CSD)                          R2
//   CMD7   you're the one we talk to now                       R1
//   ACMD6  four data wires (argument 2) or one (0)              R1
//   CMD6   switch: high speed (up to 50 MHz)                   R1 + a 64-byte block
//   CMD17  read block n        CMD18  ... and on until CMD12   R1 + blocks on DAT
//   CMD24  write block n       CMD25  ... and on until CMD12   R1; blocks from the host;
//                              after each the card says "010" (taken) or "101" (wrong
//                              checksum) on DAT0, then holds it low while it writes
//   CMD13  how are you?                                        R1
//
// It's SDHC (block n = bytes n*512...), and stricter than most real ones: what a
// real card may refuse, this one does; it counts what must not happen (`faults`:
// a clock that is too fast, two sides driving one wire) and says so.
// ============================================================================
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

class SdCard {
public:
    ~SdCard() { Close(); }

    // Put a card image in the socket (false: can't open it). Eject: take it out.
    bool Insert(const std::string& image_path);
    void Eject() { Close(); }
    bool Present() const { return file_ != nullptr; }
    const std::string& ImagePath() const { return path_; }
    uint64_t Blocks() const { return blocks_; }

    // One master clock: the pins as the board drives them now (oe: it does). Returns the
    // wires as the board sees them: bits 3:0 DAT, bit 4 CMD (nobody drives: 1, pulled up).
    static constexpr uint8_t kIdleWires = 0x1F;
    inline uint8_t Clock(bool sck, bool cmd, bool cmd_oe, uint8_t dat, bool dat_oe) {
        if (!file_) return Mix(kIdleWires, cmd, cmd_oe, dat, dat_oe);
        ++since_rise_;
        if (due_) {                                 // what it sent is crossing the board ...
            if (!--due_) seen_ = out_;
            else if (due_ == 1) Blur();
        }
        if (sck != last_sck_) {
            last_sck_ = sck;
            if (sck) {
                Rise(cmd_oe ? cmd : true, dat_oe ? (dat & 15) : 15, cmd_oe, dat_oe);
                if (fast_) Out();                   // high speed: it sends after SCK rises
            } else if (!fast_) Out();               // default speed: after it falls
        }
        return Mix(seen_, cmd, cmd_oe, dat, dat_oe);
    }

    // Statistics for the lab bench
    uint64_t reads = 0, writes = 0;
    uint64_t changes = 0;                           // +1 per block written (for listings to refresh)
    uint64_t bytes = 0;                             // bytes that crossed (is the card in use?)
    uint64_t faults = 0;                            // things the host must never do
    std::string fault;                              // ... the last of them

    // For tests
    int break_crc_after = 0;                        // the n-th block sent from now has a wrong CRC
    int refuse_write_after = 0;                     // the n-th block written from now "arrives" wrong
    int delay = 3;                                  // clocks from SCK's edge until the host sees the next bit
                                                    // (the clock before that a changing wire is anything)
    bool can_fast = true;                           // it knows high speed (CMD6)

    // Direct block access (the lab bench's own tools use the same image).
    bool ReadBlock(uint64_t n, uint8_t* data);
    bool WriteBlock(uint64_t n, const uint8_t* data);

private:
    static uint8_t Mix(uint8_t card, bool cmd, bool cmd_oe, uint8_t dat, bool dat_oe) {
        return uint8_t((cmd_oe ? (cmd ? 16 : 0) : card & 16) | (dat_oe ? dat & 15 : card & 15));
    }
    inline void Out() {
        const uint8_t next = next_;
        if (next != out_) {
            out_ = next;
            due_ = delay;
            if (delay <= 0) seen_ = out_;
            else if (delay == 1) Blur();
        }
    }
    inline void Blur() {
        random_ = random_ * 1103515245u + 12345u;
        seen_ ^= uint8_t((seen_ ^ out_) & (random_ >> 16));
    }
    void Close();
    void PowerUp();
    void Rise(bool cmd, uint8_t dat, bool cmd_oe, bool dat_oe);   // SCK rose: these are the wires
    void Command(uint8_t cmd, uint32_t arg, bool spi);
    void Answer(uint8_t first, uint32_t value, bool checksum = true);
    void AnswerLong(const uint8_t (&reg)[15]);
    bool SendBlock(uint64_t n);
    void SendData(const uint8_t* data, int size, int wait);
    void TakeBlock();                               // a block from the host is complete
    void Fault(const char* what);
    uint32_t Status() const;

    std::FILE* file_ = nullptr;
    std::string path_;
    uint64_t blocks_ = 0;

    // Pin level: bits 3:0 DAT, bit 4 CMD
    bool last_sck_ = false;
    uint8_t next_ = kIdleWires, out_ = kIdleWires, seen_ = kIdleWires;
    int due_ = 0;
    uint32_t random_ = 1;
    int since_rise_ = 0;

    // Protocol
    enum State { Idle, Ready, Ident, Standby, Transfer, Sending, Receiving, Programming };
    State state_ = Idle;
    int clocks_ = 0;                                // since it got power (it needs 74)
    bool dead_ = false;                             // CMD0 with DAT3 low: SPI mode, until it loses power
    bool app_cmd_ = false, wide_ = false, fast_ = false, go_fast_ = false, out_of_range_ = false;
    int init_polls_ = 0;
    uint16_t rca_ = 0;
    uint64_t in_ = 0;                               // the command coming in
    int in_bits_ = 0;
    std::vector<uint8_t> cmd_out_;                  // the answer, a bit each
    size_t cmd_at_ = 0;
    std::vector<uint8_t> dat_out_;                  // DAT, clock by clock
    size_t dat_at_ = 0;
    int stop_in_ = 0;                               // CMD12: clocks until DAT goes quiet
    bool many_ = false;                             // CMD18, CMD25: until CMD12
    uint64_t block_ = 0;                            // the next one
    bool taking_ = false;                           // a block from the host has started
    std::vector<uint8_t> dat_in_;
};
