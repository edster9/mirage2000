// ============================================================================
// Mirage 2000 — a virtual SPI flash chip on the flash pins (sim/common/spi_flash.h)
// ============================================================================
// The board's flash is a serial NOR flash chip (a Winbond W25Q128-class part:
// 16 MB, to verify on board day). The FPGA loads its own configuration (the
// bitstream) from the start of it at power-on; above that, the Mirage 2000
// keeps Kickstart. Like the SD card, this is lab equipment clipped onto the
// pins: it watches flash_cs_n / flash_sck / flash_mosi every clock and drives
// flash_miso, backed by an image file (build/flash.bin).
//
// A flash command: CS goes low, the host sends a command byte, maybe an
// address (3 bytes, most significant first), then keeps clocking to read the
// answer, for as long as it likes; CS goes high to end it.
//
//   0x9F  JEDEC ID           -> EF 40 18 (Winbond, SPI NOR, 2^24 bytes = 16 MB)
//   0x03  READ  a2 a1 a0     -> the bytes from address a, on and on (up to 50 MHz)
//   0x0B  FAST READ a2 a1 a0 + one dummy byte -> the bytes from a (up to 133 MHz)
//   0x05  READ STATUS        -> 0x00 (never busy: this model can't be written yet)
//   0xAB  RELEASE POWER-DOWN -> (3 dummy bytes) 0x17, the device ID
//
// Erasing and programming (so the Mirage 2000 can update its own Kickstart)
// come later.
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

class SpiFlash {
public:
    static constexpr uint32_t kSize = 16u << 20;   // 16 MB (128 Mbit)

    SpiFlash() : data_(kSize, 0xFF) {}             // erased flash reads 0xFF

    // Fill the flash from an image file (shorter files: the rest stays erased).
    bool Load(const std::string& path) {
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::fill(data_.begin(), data_.end(), 0xFF);
        const size_t n = std::fread(data_.data(), 1, data_.size(), f);
        std::fclose(f);
        path_ = path;
        loaded_ = n;
        return true;
    }
    const std::string& ImagePath() const { return path_; }
    size_t LoadedBytes() const { return loaded_; }
    std::vector<uint8_t>& Data() { return data_; }      // (the tests damage it on purpose)

    // One master clock: the pins as the board drives them now. Returns MISO.
    inline bool Clock(bool cs_n, bool sck, bool mosi) {
        if (cs_n) {                                     // not selected: the command is over
            bit_ = 0;
            count_ = 0;
            state_ = State::Command;
            out_ = 0xFF;
            last_sck_ = sck;
            return true;
        }
        if (sck && !last_sck_) {                        // rising edge: we take MOSI
            in_ = uint8_t(in_ << 1 | (mosi ? 1 : 0));
            if (++bit_ == 8) {
                bit_ = 0;
                OnByte(in_);                            // decides out_ for the next byte
            } else {
                out_bit_ = uint8_t(out_ << bit_) >> 7;
            }
        }
        if (bit_ == 0) out_bit_ = out_ >> 7;
        last_sck_ = sck;
        return out_bit_ != 0;
    }

    uint64_t bytes_read = 0;                            // data bytes sent (is it in use?)
    uint64_t commands = 0;

private:
    enum class State { Command, Address, Dummy, Data, Id, Status, Ignore };

    void OnByte(uint8_t b) {
        switch (state_) {
            case State::Command:
                ++commands;
                cmd_ = b;
                count_ = 0;
                addr_ = 0;
                switch (b) {
                    case 0x9F: state_ = State::Id;      out_ = 0xEF; break;
                    case 0x03: case 0x0B: state_ = State::Address; out_ = 0xFF; break;
                    case 0x05: state_ = State::Status;  out_ = 0x00; break;
                    case 0xAB: state_ = State::Dummy;   out_ = 0xFF; break;
                    default:   state_ = State::Ignore;  out_ = 0xFF; break;
                }
                break;
            case State::Address:
                addr_ = addr_ << 8 | b;
                if (++count_ == 3) {
                    count_ = 0;
                    if (cmd_ == 0x0B) { state_ = State::Dummy; out_ = 0xFF; }
                    else              { state_ = State::Data;  out_ = Next(); }
                }
                break;
            case State::Dummy:
                if (cmd_ == 0xAB) {                     // three dummies, then the ID, repeated
                    if (++count_ >= 3) out_ = 0x17;
                } else {
                    state_ = State::Data;
                    out_ = Next();
                }
                break;
            case State::Data:   out_ = Next(); break;
            case State::Id:     out_ = ++count_ == 1 ? 0x40 : count_ == 2 ? 0x18 : 0xFF; break;
            case State::Status: out_ = 0x00; break;
            case State::Ignore: break;
        }
    }
    uint8_t Next() {
        ++bytes_read;
        const uint8_t v = data_[addr_ & (kSize - 1)];
        addr_ = (addr_ + 1) & (kSize - 1);              // past the end: wraps to 0, as real chips do
        return v;
    }

    std::vector<uint8_t> data_;
    std::string path_;
    size_t loaded_ = 0;

    // Pin level
    bool last_sck_ = false;
    int bit_ = 0;
    uint8_t in_ = 0, out_ = 0xFF, out_bit_ = 1;

    // Protocol
    State state_ = State::Command;
    uint8_t cmd_ = 0;
    int count_ = 0;
    uint32_t addr_ = 0;
};
