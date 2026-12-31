// ============================================================================
// Mirage 2000 — a virtual SD card in the socket (sim/common/sd_card.cpp)
// ============================================================================
#include "sd_card.h"

#include <cstdlib>

static uint8_t Crc7(uint64_t bits, int count) {             // x^7 + x^3 + 1
    uint8_t s = 0;
    for (int i = count - 1; i >= 0; --i) {
        const int f = (s >> 6 ^ int(bits >> i)) & 1;
        s = uint8_t((s << 1 & 0x7F) ^ (f ? 0x09 : 0));
    }
    return s;
}
static void Crc16(uint16_t& s, int bit) {                   // x^16 + x^12 + x^5 + 1
    s = uint16_t(s << 1 ^ (((s >> 15) ^ bit) & 1 ? 0x1021 : 0));
}

bool SdCard::Insert(const std::string& image_path) {
    Close();
    file_ = std::fopen(image_path.c_str(), "r+b");
    if (!file_) return false;
    std::fseek(file_, 0, SEEK_END);
    blocks_ = uint64_t(std::ftell(file_)) / 512;
    path_ = image_path;
    PowerUp();
    return true;
}

void SdCard::PowerUp() {
    state_ = Idle;
    clocks_ = 0;
    dead_ = app_cmd_ = wide_ = fast_ = go_fast_ = out_of_range_ = many_ = taking_ = false;
    init_polls_ = in_bits_ = due_ = stop_in_ = 0;
    since_rise_ = 1 << 20;
    cmd_out_.clear();
    cmd_at_ = 0;
    dat_out_.clear();
    dat_at_ = 0;
    next_ = out_ = seen_ = kIdleWires;
}

void SdCard::Close() {
    if (file_) std::fclose(file_);
    file_ = nullptr;
    blocks_ = 0;
}

bool SdCard::ReadBlock(uint64_t n, uint8_t* data) {
    if (!file_ || n >= blocks_) return false;
    std::fseek(file_, long(n * 512), SEEK_SET);
    return std::fread(data, 1, 512, file_) == 512;
}

bool SdCard::WriteBlock(uint64_t n, const uint8_t* data) {
    if (!file_ || n >= blocks_) return false;
    std::fseek(file_, long(n * 512), SEEK_SET);
    const bool ok = std::fwrite(data, 1, 512, file_) == 512;
    std::fflush(file_);
    ++changes;
    return ok;
}

void SdCard::Fault(const char* what) {
    if (!faults++) std::fprintf(stderr, "The virtual SD card: %s (a real card may do anything now)\n", what);
    fault = what;
}

// SCK rose: take the host's bits, and work out what we send next.
void SdCard::Rise(bool cmd, uint8_t dat, bool cmd_oe, bool dat_oe) {
    // (148.5 MHz: 400 kHz while it starts, 25 MHz, 50 MHz in high speed)
    if (since_rise_ < (state_ <= Ident ? 370 : fast_ ? 3 : 6)) Fault("its clock is too fast");
    since_rise_ = 0;
    if (clocks_ < 1000) ++clocks_;
    if ((cmd_oe && !(seen_ & 16)) || (dat_oe && (seen_ & 15) != 15)) Fault("the host drives a wire that the card is using");

    // CMD in
    if (cmd_at_ >= cmd_out_.size() && (in_bits_ || !cmd)) {
        in_ = in_ << 1 | (cmd ? 1 : 0);
        if (++in_bits_ == 48) {
            in_bits_ = 0;
            const uint64_t c = in_ & 0xFFFFFFFFFFFFull;
            bytes += 6;
            if ((c >> 46) == 1 && (c & 1) && (c >> 1 & 0x7F) == Crc7(c >> 8, 40))
                Command(uint8_t(c >> 40 & 0x3F), uint32_t(c >> 8), !(dat & 8));
        }
    }
    // DAT in: a block from the host
    if (state_ == Receiving && dat_at_ >= dat_out_.size()) {
        if (!taking_) {
            if (!(dat & 1)) {
                if (wide_ && dat != 0) Fault("a block that doesn't start on every wire");
                taking_ = true;
                dat_in_.clear();
            }
        } else {
            dat_in_.push_back(dat);
            if (dat_in_.size() == (wide_ ? 1024u : 4096u) + 17u) TakeBlock();
        }
    }
    // CMD and DAT out
    uint8_t next = kIdleWires;
    if (cmd_at_ < cmd_out_.size() && !cmd_out_[cmd_at_++]) next &= 0x0F;
    if (stop_in_ && !--stop_in_) {                                  // CMD12: quiet, then busy a moment
        dat_out_.assign(2, 15);
        dat_out_.insert(dat_out_.end(), 40, 14);
        dat_at_ = 0;
    }
    if (dat_at_ >= dat_out_.size()) {
        if (state_ == Sending && !stop_in_) {
            if (!many_) state_ = Transfer;
            else if (!out_of_range_ && !SendBlock(block_++)) out_of_range_ = true;
        }
        if (go_fast_) {                                             // CMD6's answer is out: from now on
            go_fast_ = false;
            fast_ = true;
        }
    }
    if (dat_at_ < dat_out_.size()) next = uint8_t((next & 16) | dat_out_[dat_at_++]);
    next_ = next;
}

// A block from the host is complete: its data, a CRC-16 for each wire, a 1.
void SdCard::TakeBlock() {
    taking_ = false;
    const int lines = wide_ ? 4 : 1, clocks = wide_ ? 1024 : 4096;
    bool ok = dat_in_.back() == 15;
    uint16_t crc[4] = {};
    for (int i = 0; i < clocks + 16; ++i)
        for (int l = 0; l < lines; ++l) Crc16(crc[l], dat_in_[i] >> l & 1);
    for (int l = 0; l < lines; ++l) ok &= crc[l] == 0;
    if (refuse_write_after && !--refuse_write_after) ok = false;
    bytes += 512;
    dat_out_ = {15};
    if (ok) {
        uint8_t data[512] = {};
        for (int i = 0; i < clocks; ++i) {
            if (wide_) data[i / 2] = uint8_t(data[i / 2] << 4 | dat_in_[i]);
            else data[i / 8] = uint8_t(data[i / 8] << 1 | (dat_in_[i] & 1));
        }
        if (WriteBlock(block_, data)) ++writes;
        else out_of_range_ = true;
        ++block_;
    }
    for (int b : {0, ok ? 0 : 1, ok ? 1 : 0, ok ? 0 : 1, 1}) dat_out_.push_back(uint8_t(14 | b));   // 010 or 101
    if (ok) dat_out_.insert(dat_out_.end(), 300, 14);               // busy: it's writing
    dat_at_ = 0;
    if (!many_) state_ = Transfer;
}

bool SdCard::SendBlock(uint64_t n) {
    uint8_t data[512];
    if (!ReadBlock(n, data)) return false;
    ++reads;
    bytes += 512;
    SendData(data, 512, 12);
    return true;
}

// Data as the card sends it: a wait, 0 on every wire in use, the data, a CRC-16 for each wire, a 1.
void SdCard::SendData(const uint8_t* data, int size, int wait) {
    const int lines = wide_ ? 4 : 1;
    dat_out_.assign(size_t(wait), 15);
    dat_out_.push_back(wide_ ? 0 : 14);
    uint16_t crc[4] = {};
    for (int i = 0; i < size * 8; i += lines) {
        const int v = wide_ ? (data[i / 8] >> (4 - i % 8)) & 15 : 14 | (data[i / 8] >> (7 - i % 8) & 1);
        for (int l = 0; l < lines; ++l) Crc16(crc[l], v >> l & 1);
        dat_out_.push_back(uint8_t(v));
    }
    if (size == 512 && break_crc_after && !--break_crc_after) crc[lines - 1] ^= 0x0100;   // (a test: gone wrong on the way)
    for (int b = 15; b >= 0; --b) {
        int v = wide_ ? 0 : 14;
        for (int l = 0; l < lines; ++l) v |= (crc[l] >> b & 1) << l;
        dat_out_.push_back(uint8_t(v));
    }
    dat_out_.push_back(15);
    dat_at_ = 0;
}

// 48 bits: 0 0, `first` (the command's number, or 3F), 32 bits, CRC-7 (or 7F), 1
void SdCard::Answer(uint8_t first, uint32_t value, bool checksum) {
    uint64_t a = uint64_t(first) << 32 | value;
    a = a << 8 | (checksum ? Crc7(a, 40) << 1 : 0xFE) | 1;
    cmd_out_.assign(5, 1);                                          // some clocks of thinking
    for (int i = 47; i >= 0; --i) cmd_out_.push_back(a >> i & 1);
    cmd_at_ = 0;
}
// 136 bits: 0 0 3F, 15 bytes, their CRC-7, 1
void SdCard::AnswerLong(const uint8_t (&reg)[15]) {
    cmd_out_.assign(5, 1);
    cmd_out_.insert(cmd_out_.end(), {0, 0, 1, 1, 1, 1, 1, 1});
    uint8_t s = 0;
    for (uint8_t v : reg)
        for (int i = 7; i >= 0; --i) {
            const int b = v >> i & 1, f = (s >> 6 ^ b) & 1;
            s = uint8_t((s << 1 & 0x7F) ^ (f ? 0x09 : 0));
            cmd_out_.push_back(uint8_t(b));
        }
    for (int i = 6; i >= 0; --i) cmd_out_.push_back(s >> i & 1);
    cmd_out_.push_back(1);
    cmd_at_ = 0;
}

uint32_t SdCard::Status() const {
    return (out_of_range_ ? 0x80000000u : 0) | uint32_t(state_) << 9 | 0x100 | (app_cmd_ ? 0x20 : 0);
}

void SdCard::Command(uint8_t cmd, uint32_t arg, bool spi) {
    static std::FILE* trace = std::getenv("SD_TRACE") ? std::fopen(std::getenv("SD_TRACE"), "w") : nullptr;
    // SD_TRACE=file: every command (for CMD12, "stop": the block the reading had got to)
    if (trace) std::fprintf(trace, "%d %u\n", cmd, cmd == 12 ? uint32_t(block_) : arg), std::fflush(trace);
    if (dead_ || clocks_ < 74) return;
    const bool app = app_cmd_;
    app_cmd_ = false;
    const bool me = arg >> 16 == rca_;
    const bool fits = arg < blocks_;
    if (cmd == 0) {                                                 // GO_IDLE_STATE
        const int clocks = clocks_;
        PowerUp();
        since_rise_ = 0;
        clocks_ = clocks;
        dead_ = spi;                                                // (DAT3 low: that's SPI's chip select)
        if (dead_) Fault("CMD0 with DAT3 low: it goes to SPI mode");
        return;
    }
    if (app) switch (cmd) {
        case 41:                                                    // SD_SEND_OP_COND: start up (takes a few tries)
            if (state_ != Idle) return;
            if ((arg & 0x00FF8000) && ++init_polls_ >= 3) state_ = Ready;
            Answer(0x3F, state_ == Ready ? 0xC0FF8000u : 0x00FF8000u, false);
            return;
        case 6:                                                     // SET_BUS_WIDTH
            if (state_ != Transfer) return;
            wide_ = (arg & 3) == 2;
            app_cmd_ = true;                                        // (its answer says "an app command it was")
            Answer(cmd, Status());
            app_cmd_ = false;
            return;
        default: break;
    }
    switch (cmd) {
        case 8:                                                     // SEND_IF_COND: echo the voltage and the pattern
            if (state_ == Idle && (arg >> 8 & 15) == 1) Answer(8, arg & 0xFFF);
            return;
        case 55:                                                    // APP_CMD
            if (state_ != Idle && !me) return;
            app_cmd_ = true;
            Answer(55, Status());
            return;
        case 2: {                                                   // ALL_SEND_CID
            if (state_ != Ready) return;
            state_ = Ident;
            static const uint8_t cid[15] = {0x4D, '2', 'K', 'M', '2', 'K', 'S', 'D', 0x10, 0, 0, 0, 1, 0x01, 0xAC};
            AnswerLong(cid);
            return;
        }
        case 3:                                                     // SEND_RELATIVE_ADDR
            if (state_ != Ident && state_ != Standby) return;
            rca_ = uint16_t(rca_ + 0x1235);
            Answer(3, uint32_t(rca_) << 16 | (Status() & 0x1FFF));
            state_ = Standby;
            return;
        case 9: {                                                   // SEND_CSD (v2: size = (C_SIZE + 1) x 512 KB)
            if (state_ != Standby || !me) return;
            const uint32_t c = uint32_t(blocks_ / 1024) - 1;
            const uint8_t csd[15] = {0x40, 0x0E, 0x00, 0x32, 0x5B, 0x59, 0x00, uint8_t(c >> 16 & 0x3F),
                                     uint8_t(c >> 8), uint8_t(c), 0x7F, 0x80, 0x0A, 0x40, 0x00};
            AnswerLong(csd);
            return;
        }
        case 7:                                                     // SELECT_CARD
            if (me && state_ == Standby) {
                Answer(7, Status());
                state_ = Transfer;
            } else if (!me && state_ == Transfer) state_ = Standby;
            return;
        case 13:                                                    // SEND_STATUS
            if (state_ < Standby || !me) return;
            Answer(13, Status());
            out_of_range_ = false;
            return;
        case 12:                                                    // STOP_TRANSMISSION
            if (state_ != Sending && state_ != Receiving) return;
            Answer(12, Status());
            out_of_range_ = false;
            state_ = Transfer;
            many_ = taking_ = false;
            stop_in_ = 2;
            return;
        default: break;
    }
    if (state_ != Transfer) return;                                 // the rest: only for a card that's selected and free
    if (dat_at_ < dat_out_.size() && cmd != 13) return;             // (still busy)
    switch (cmd) {
        case 16: Answer(16, Status() | (arg == 512 ? 0 : 0x20000000u)); return;
        case 6: {                                                   // SWITCH_FUNC: group 1, function 1 = high speed
            uint8_t s[64] = {};
            s[1] = 100;                                             // (mA)
            for (int i = 2; i < 13; i += 2) s[i] = 0x80, s[i + 1] = 1;
            s[13] = can_fast ? 0x03 : 0x01;
            const int want = arg & 15;
            const bool ok = want == 0 || want == 15 || (want == 1 && can_fast);
            s[16] = ok ? uint8_t(want == 15 ? (fast_ ? 1 : 0) : want) : 0x0F;
            Answer(6, Status());
            SendData(s, 64, 30);
            if ((arg >> 31) && ok && want == 1) go_fast_ = true;
            return;
        }
        case 17:                                                    // READ_SINGLE_BLOCK
        case 18:                                                    // READ_MULTIPLE_BLOCK
            Answer(cmd, Status() | (fits ? 0 : 0x80000000u));
            if (!fits) return;
            state_ = Sending;
            many_ = cmd == 18;
            block_ = arg + 1;
            SendBlock(arg);
            return;
        case 24:                                                    // WRITE_BLOCK
        case 25:                                                    // WRITE_MULTIPLE_BLOCK
            Answer(cmd, Status() | (fits ? 0 : 0x80000000u));
            if (!fits) return;
            state_ = Receiving;
            many_ = cmd == 25;
            taking_ = false;
            block_ = arg;
            return;
        default: return;                                            // illegal: no answer
    }
}
