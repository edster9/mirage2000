// ============================================================================
// Mirage 2000 — make test-usbfs (sim/test/usbfs_test.cpp)
// ============================================================================
// The board's full-speed USB host (boards/tang_console/usb_fs_host.v) with USB
// devices at its pins, modelled down to the bits: a mouse, and a wireless
// receiver (a keyboard, a mouse and something of the maker's own in one).
//
//   - the device has its own clock, up to 0.25% off the host's (the standard's limit)
//   - it checks all the host sends: SYNC, stuffing, PIDs, CRCs, the packet's end, a SOF
//     every millisecond counting up, a reset of 10 ms or more, answers in time
//   - it answers as real ones do: late, "nothing new" (NAK), an error for requests it
//     doesn't know (STALL); one answers to its address only if that came straight after a
//     reset, as from a PC (a real receiver does); one refuses the boot report for a while, and
//     sends its own meanwhile; and as they shouldn't: a damaged packet, no answer, an ACK it
//     never heard (so it sends the same report again, which must count once)
//   - every report must come out of the host once, right and in order; unplugged and
//     plugged in again, it all starts over
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "Vusb_fs_host.h"
#include "verilated.h"

using Bytes = std::vector<uint8_t>;
static int g_errors = 0;
static uint64_t g_clock = 0;
static void Check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_errors;
}
static void Error(const std::string& what) {
    if (g_errors < 25) std::printf("  FAIL  (%.3f ms) %s\n", double(g_clock) / 48000.0, what.c_str());
    ++g_errors;
}
static std::mt19937 g_rng(2000);
static int Random(int n) { return int(g_rng() % uint32_t(n)); }

static uint16_t Crc16(const uint8_t* p, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; ++i) for (int b = 0; b < 8; ++b)
        c = uint16_t((c >> 1) ^ (((c ^ (p[i] >> b)) & 1) ? 0xA001 : 0));
    return uint16_t(~c);
}
static uint8_t Crc5(uint32_t d) {
    uint8_t c = 0x1F;
    for (int i = 0; i < 11; ++i) c = uint8_t((c >> 1) ^ (((c ^ (d >> i)) & 1) ? 0x14 : 0));
    return uint8_t(~c & 0x1F);
}

enum Line : uint8_t { SE0 = 0, K = 1, J = 2 };        // J: D+ high

struct Interface { Bytes descriptors; };
struct Device {
    // what it is
    Bytes device, config;
    int mps0 = 8, mouse_ep = 0, key_ep = 0, mouse_if = 0;
    bool knows_boot = true;
    int refuse = 0;                                   // SET_PROTOCOLs it refuses after each reset ...
    int refusals = 0; bool own = true;                // ... so far; at its own report (a number before it)
    bool picky = false;                               // answers to its address only if it was given it
    bool introduced = false;                          //  before anything else after a reset, as PCs do it
    double period = 83333.33;                         // its bit, in ps
    // how it misbehaves (in 1000ths)
    int nak = 0, damage = 0, silent = 0, deaf = 0;
    // its state
    int addr = 0, new_addr = -1, configured = 0;
    int64_t sofs = 0, last_sof = -1, last_frame = -1;
    int resets = 0, dups = 0;
    std::string requests;
    std::deque<Bytes> mouse, keys;                    // reports waiting to be asked for
    int tog_m = 0, tog_k = 0;
    // a request being answered
    Bytes answer; size_t sent = 0; int want_tog = 0; bool in_data = false, stalled = false, last_short = false;
    int token = 0, token_ep = 0;                      // the token before a DATA packet
    int waiting_ack = 0;                              // 1: ep 0's data, 2: the mouse's, 3: the keyboard's
    size_t chunk = 0;
    // its lines: the bits it's sending from time t0 on
    std::vector<uint8_t> tx; double t0 = 0;
    double tx_end = -1;

    void PowerOn() {
        addr = 0; new_addr = -1; configured = 0; last_sof = last_frame = -1; tog_m = tog_k = 0; waiting_ack = 0;
        tx.clear(); token = 0; answer.clear(); sent = 0; introduced = false; refusals = 0; own = true;
    }
    uint8_t Drive(double t, bool& driving) {
        driving = false;
        if (tx.empty() || t < t0) return J;
        const size_t i = size_t((t - t0) / period);
        if (i >= tx.size()) { if (tx_end < t0) tx_end = t0 + double(tx.size() - 1) * period; return J; }
        driving = true;
        return tx[i];
    }
    void Send(Bytes bytes, double now, bool data) {
        if (Random(1000) < silent) return;
        if (data) { const uint16_t c = Crc16(bytes.data() + 1, bytes.size() - 1); bytes.push_back(uint8_t(c)); bytes.push_back(uint8_t(c >> 8)); }
        std::vector<int> bits = {0, 0, 0, 0, 0, 0, 0, 1};
        for (uint8_t b : bytes) for (int i = 0; i < 8; ++i) bits.push_back((b >> i) & 1);
        if (Random(1000) < damage) { const size_t i = size_t(Random(int(bits.size()))); bits[i] ^= 1; }
        tx.clear();
        uint8_t level = J; int ones = 0;
        for (int b : bits) {
            if (!b) level = level == J ? K : J;
            tx.push_back(level);
            ones = b ? ones + 1 : 0;
            if (ones == 6) { level = level == J ? K : J; tx.push_back(level); ones = 0; }
        }
        tx.push_back(SE0); tx.push_back(SE0); tx.push_back(J);
        t0 = now + period * (2.0 + Random(45) / 10.0);          // 2 to 6.5 bits after the host's end
        tx_end = -1;
    }
    static uint8_t Pid(int p) { return uint8_t(p | (~p & 15) << 4); }
    void Handshake(int p, double now) { Send({Pid(p)}, now, false); }

    // The host sent a packet (its bytes, SYNC and CRC checked for tokens here).
    void Packet(const Bytes& p, double now) {
        const int pid = p[0] & 15;
        if ((p[0] >> 4) != (~p[0] & 15)) return Error("the host's PID is wrong: " + std::to_string(p[0]));
        if (pid == 5 || pid == 9 || pid == 1 || pid == 13) {    // SOF, IN, OUT, SETUP
            if (p.size() != 3) return Error("a token of " + std::to_string(p.size()) + " bytes");
            const uint32_t d = p[1] | uint32_t(p[2] & 7) << 8;
            if ((p[2] >> 3) != Crc5(d)) return Error("a token's CRC is wrong");
            if (pid == 5) {
                if (last_sof >= 0) {
                    const int64_t gap = int64_t(g_clock) - last_sof;
                    if (gap < 47990 || gap > 48010) Error("a SOF after " + std::to_string(gap) + " clocks");
                    if (int64_t(d) != ((last_frame + 1) & 2047)) Error("the frame number doesn't count up");
                }
                last_sof = int64_t(g_clock); last_frame = d; ++sofs;
                return;
            }
            token = 0;
            if (int(d & 127) != addr) return;
            token = pid; token_ep = int(d >> 7);
            if (pid == 9) In(now);
            return;
        }
        if (pid == 2) {                                         // ACK
            if (!waiting_ack) return Error("an ACK for nothing");
            if (Random(1000) < deaf) { ++dups; waiting_ack = 0; return; }
            if (waiting_ack == 1) { sent += chunk; want_tog ^= 1; if (!in_data && new_addr >= 0) { addr = new_addr; new_addr = -1; } }
            if (waiting_ack == 2) { mouse.pop_front(); tog_m ^= 1; }
            if (waiting_ack == 3) { keys.pop_front(); tog_k ^= 1; }
            waiting_ack = 0;
            return;
        }
        if (pid == 3 || pid == 11) {                            // DATA0, DATA1
            if (p.size() < 3 || Crc16(p.data() + 1, p.size() - 3) != (p[p.size() - 2] | p[p.size() - 1] << 8))
                return Error("a data packet's CRC is wrong");
            if (!token) return;
            if (token == 13) { if (pid != 3) Error("a SETUP's data isn't DATA0"); Setup(Bytes(p.begin() + 1, p.end() - 2), now); }
            else if (token == 1) {
                if (p.size() != 3 || pid != 11) Error("a request's end isn't an empty DATA1");
                Handshake(2, now);
            }
            token = 0;
            return;
        }
        Error("a packet the host shouldn't send: PID " + std::to_string(pid));
    }
    void Setup(const Bytes& r, double now) {
        if (r.size() != 8) return Error("a request of " + std::to_string(r.size()) + " bytes");
        const int type = r[0], req = r[1], value = r[2] | r[3] << 8, length = r[6] | r[7] << 8;
        answer.clear(); sent = 0; want_tog = 1; stalled = false; in_data = false; new_addr = -1;
        if (type == 0x80 && req == 6 && value == 0x100) { answer = device; requests += "D"; introduced = true; }
        else if (type == 0x80 && req == 6 && value == 0x200) { answer = config; requests += "C"; }
        else if (type == 0 && req == 5) { new_addr = value; requests += "A"; if (picky && introduced) new_addr = 127; }
        else if (type == 0 && req == 9) { configured = value; tog_m = tog_k = 0; requests += "S"; if (value != config[5]) Error("the wrong configuration"); }
        else if (type == 0x21 && req == 0x0B) { requests += "P" + std::to_string(r[4]); if (value) Error("not the boot protocol");
            if (!knows_boot || refusals < refuse) { stalled = true; ++refusals; } else if (r[4] == mouse_if) own = false; }
        else if (type == 0xA1 && req == 0x03) { requests += "G"; if (length != 1 || r[4] != mouse_if) Error("a wrong GET_PROTOCOL"); answer = {uint8_t(own)}; if (!knows_boot) stalled = true; }
        else if (type == 0x21 && req == 0x0A) { requests += "I" + std::to_string(r[4]); if (!knows_boot) stalled = true; }
        else { Error("an unknown request"); stalled = true; }
        if (type & 0x80) { in_data = true; if (answer.size() > size_t(length)) answer.resize(size_t(length)); }
        Handshake(2, now);
    }
    void In(double now) {
        waiting_ack = 0;
        if (token_ep == 0) {
            if (stalled) return Handshake(14, now);
            if (Random(1000) < nak) return Handshake(10, now);
            chunk = std::min(size_t(mps0), answer.size() - std::min(sent, answer.size()));
            Bytes p = {Pid(want_tog ? 11 : 3)};
            p.insert(p.end(), answer.begin() + long(std::min(sent, answer.size())), answer.begin() + long(std::min(sent, answer.size()) + chunk));
            waiting_ack = 1;
            return Send(p, now, true);
        }
        if (!configured) return Error("a question before the configuration is set");
        const bool m = token_ep == mouse_ep;
        if (!m && token_ep != key_ep) return Error("a question to endpoint " + std::to_string(token_ep));
        auto& q = m ? mouse : keys;
        if (q.empty() || Random(1000) < nak) return Handshake(10, now);
        Bytes p = {Pid((m ? tog_m : tog_k) ? 11 : 3)};
        if (m && own && knows_boot) p.push_back(1);             // (its own report: number 1)
        p.insert(p.end(), q.front().begin(), q.front().end());
        waiting_ack = m ? 2 : 3;
        Send(p, now, true);
    }
};

static Bytes ConfigOf(const std::vector<Bytes>& parts, int interfaces, int value) {
    Bytes c = {9, 2, 0, 0, uint8_t(interfaces), uint8_t(value), 0, 0xA0, 50};
    for (const Bytes& p : parts) c.insert(c.end(), p.begin(), p.end());
    c[2] = uint8_t(c.size()); c[3] = uint8_t(c.size() >> 8);
    return c;
}
static Bytes Hid(int number, int sub, int proto, int ep, int mps, int alt = 0) {
    return {9, 4, uint8_t(number), uint8_t(alt), 1, 3, uint8_t(sub), uint8_t(proto), 0,
            9, 0x21, 0x11, 1, 0, 1, 0x22, 52, 0,
            7, 5, uint8_t(0x80 | ep), 3, uint8_t(mps), 0, 1};
}

static Vusb_fs_host* top;
static Device* dev = nullptr;                                   // what's plugged in
static bool low_speed = false;                                  // a low-speed device's idle lines instead
static std::vector<uint8_t> burst;                              // the host's lines while it drives
static std::vector<uint32_t> got_m; static std::vector<uint64_t> got_k;
static int64_t resets_ms = 0;
static double jitter = 0;

static void Decode(double now) {
    if (burst.empty()) return;
    bool all0 = true;
    for (uint8_t l : burst) all0 = all0 && l == SE0;
    if (all0) {
        resets_ms = int64_t(burst.size() / 48000);
        if (resets_ms < 10) Error("a reset of only " + std::to_string(resets_ms) + " ms");
        if (dev) { dev->PowerOn(); ++dev->resets; }
        burst.clear();
        return;
    }
    if (burst.size() % 4) Error("the host's packet isn't a whole number of bits");
    std::vector<uint8_t> l;
    for (size_t i = 0; i + 3 < burst.size(); i += 4) {
        if (burst[i] != burst[i + 1] || burst[i] != burst[i + 2] || burst[i] != burst[i + 3]) Error("a change inside a bit");
        l.push_back(burst[i]);
    }
    burst.clear();
    // (the first bit time: J, as the lines were)
    size_t i = 0;
    while (i < l.size() && l[i] == J) ++i;
    std::vector<int> bits; uint8_t last = J; int ones = 0; bool stuffed = true;
    for (; i < l.size() && l[i] != SE0; ++i) {
        const int b = l[i] == last; last = l[i];
        if (ones == 6) { if (b) stuffed = false; ones = 0; continue; }
        ones = b ? ones + 1 : 0;
        bits.push_back(b);
    }
    if (!stuffed || ones == 6) Error("the host didn't stuff a 0 after six 1s");
    if (l.size() - i != 3 || l[i] != SE0 || l[i + 1] != SE0 || l[i + 2] != J) return Error("the packet's end isn't two bits of SE0 and a J");
    if (bits.size() < 16 || bits.size() % 8) return Error("the host's packet has " + std::to_string(bits.size()) + " bits");
    Bytes p;
    for (size_t b = 0; b < bits.size(); b += 8) { int v = 0; for (int k = 0; k < 8; ++k) v |= bits[b + size_t(k)] << k; p.push_back(uint8_t(v)); }
    if (p[0] != 0x80) return Error("the SYNC is wrong");
    // The rest between packets: two bits at least after the last one's end (its J), whoever sent it;
    // for our ACK 7.5 at most.
    static double host_end = -1e9;
    const double start = now - double(4 * l.size()) * 20833.33 + 83333.33;      // (after the first J)
    if (start - host_end < 2 * 83333.0) Error("a packet too soon after the host's last");
    host_end = now - 83333.33;
    if (dev && dev->tx_end > 0) {
        const double gap = (start - dev->tx_end) / 83333.33;
        if (gap < 2.0) Error("the host doesn't wait: " + std::to_string(gap) + " bits after the device's end");
        if ((p[1] & 15) == 2 && gap > 7.5) Error("the host's ACK is late: " + std::to_string(gap) + " bits");
        dev->tx_end = -1;
    }
    if (dev) dev->Packet(Bytes(p.begin() + 1, p.end()), now);
}

static void Clock(uint64_t n) {
    static uint8_t mf = 0, kf = 0; static bool was_oe = false;
    while (n--) {
        const double now = double(g_clock) * 20833.333;
        uint8_t line = SE0;                                     // nothing plugged in: the pull-downs
        bool driving = false;
        if (low_speed) line = K;
        if (dev) line = dev->Drive(now + jitter * (Random(200) - 100) / 100.0, driving);
        if (top->oe) {
            if (driving) Error("both sides drive the lines");
            line = uint8_t(top->dp_o << 1 | top->dm_o);
            burst.push_back(line);
        }
        top->dp_i = line >> 1; top->dm_i = line & 1;
        top->clk = 0; top->eval(); top->clk = 1; top->eval();
        ++g_clock;
        if (was_oe && !top->oe) Decode(double(g_clock) * 20833.333);
        was_oe = top->oe;
        if (top->m_flip != mf) { mf = top->m_flip; got_m.push_back(top->m_snap); }
        if (top->k_flip != kf) { kf = top->k_flip; got_k.push_back(top->k_snap); }
    }
}
static void Ms(int n) { Clock(uint64_t(n) * 48000); }

static void Reports(Device& d, int n, const char* name) {
    std::vector<uint32_t> want_m; std::vector<uint64_t> want_k;
    got_m.clear(); got_k.clear();
    for (int i = 0; i < n; ++i) {
        if (d.mouse_ep) {
            const uint8_t special[] = {0, 1, 0xFF, 0x7F, 0x80, 0x3F, 0xFC};
            auto any = [&]() { return Random(2) ? special[Random(7)] : uint8_t(Random(256)); };
            Bytes r = {uint8_t(Random(8)), any(), any()};
            if (Random(2)) r.push_back(any());                  // (a wheel)
            d.mouse.push_back(r);
            want_m.push_back(uint32_t(r.size() > 3 ? r[3] : 0) << 19 | uint32_t(r[0] & 7) << 16 | uint32_t(r[2]) << 8 | r[1]);
        }
        if (d.key_ep && i % 3 == 0) {
            Bytes r(8, 0);
            r[0] = uint8_t(Random(256));
            for (int k = 2; k < 8; ++k) r[size_t(k)] = uint8_t(Random(100));
            d.keys.push_back(r);
            want_k.push_back(uint64_t(r[5]) << 32 | uint64_t(r[4]) << 24 | uint64_t(r[3]) << 16 | uint64_t(r[2]) << 8 | r[0]);
        }
    }
    for (int ms = 0; ms < n * 20 && !(d.mouse.empty() && d.keys.empty()); ++ms) Ms(1);
    Ms(10);
    Check(got_m == want_m && got_k == want_k, std::string(name) + ": " + std::to_string(want_m.size()) + " mouse and " +
          std::to_string(want_k.size()) + " keyboard reports, each once and in order (got " + std::to_string(got_m.size()) + " and " +
          std::to_string(got_k.size()) + ")");
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vusb_fs_host;
    top->rst = 1; Clock(100); top->rst = 0;
    Ms(150);
    Check(!top->active && !top->oe, "nothing plugged in: the lines are left alone");
    low_speed = true; Ms(300);
    Check(!top->active && !top->oe, "a low-speed device: left to the other host");
    low_speed = false; Ms(5);

    Device mouse;
    mouse.device = {18, 1, 0, 2, 0, 0, 0, 8, 0x6D, 4, 0x77, 0xC0, 0, 0x72, 1, 2, 0, 1};
    mouse.config = ConfigOf({Hid(0, 1, 2, 1, 4)}, 1, 1);
    mouse.mps0 = 8; mouse.mouse_ep = 1;
    dev = &mouse; mouse.PowerOn();
    Ms(220);
    Check(top->active && mouse.addr == 1 && mouse.configured == 1 && mouse.requests == "DACSP0GI0",
          "a mouse: reset (" + std::to_string(resets_ms) + " ms), asked what it is, set up (" + mouse.requests + ")");
    Reports(mouse, 300, "a mouse");

    dev = nullptr; Ms(5);
    Check(!top->active, "unplugged: noticed");
    Ms(50);

    // A receiver: a keyboard on interface 0, a mouse on 1, the maker's own on 2; its clock is fast.
    Device rx;
    rx.device = {18, 1, 0, 2, 0, 0, 0, 64, 0x6D, 4, 0x2B, 0xC5, 0, 0x12, 1, 2, 0, 1};
    rx.config = ConfigOf({Hid(0, 1, 1, 1, 8), Hid(1, 1, 2, 2, 8), Hid(2, 0, 0, 3, 32)}, 3, 1);
    rx.picky = true;                                            // (as the real one of board day 2)
    rx.mps0 = 64; rx.key_ep = 1; rx.mouse_ep = 2; rx.mouse_if = 1; rx.period = 83333.33 * 0.9975; rx.nak = 300;
    dev = &rx; rx.PowerOn();
    Ms(260);
    Check(rx.configured == 1 && rx.requests == "DACSP1GI1P0I0", "a wireless receiver: its mouse and its keyboard found (" + rx.requests + ")");
    Reports(rx, 300, "a receiver, its clock 0.25% fast");
    // unplugged with a key held: let go
    got_k.clear(); rx.keys.push_back({2, 0, 4, 0, 0, 0, 0, 0}); Ms(20);
    dev = nullptr; Ms(5);
    Check(got_k.size() == 2 && got_k[0] == 0x402 && got_k[1] == 0, "unplugged with a key held: it's let go");
    Ms(20);

    // The same receiver, refusing the boot report the first times it's asked.
    rx.refuse = 5; rx.requests.clear(); rx.mouse.clear(); rx.keys.clear();
    dev = &rx; rx.PowerOn();
    Ms(500);
    Check(rx.configured == 1 && !rx.own, "a receiver that refuses the boot report 5 times: asked until it's at it (" + rx.requests + ")");
    Reports(rx, 100, "that receiver");
    dev = nullptr; Ms(20);

    // An awkward one: small packets, a long configuration whose length is a whole number of them, an
    // interface with other settings first, no boot requests, a slow clock, and a bad line.
    Device bad;
    bad.device = {18, 1, 0, 2, 0, 0, 0, 8, 0x5E, 4, 0x40, 0, 0, 1, 1, 3, 0, 1};
    bad.config = ConfigOf({{9, 4, 0, 0, 0, 0xFF, 0, 0, 0}, Hid(0, 1, 2, 5, 8, 1), Hid(1, 1, 2, 4, 8), {5, 0x24, 1, 2, 3}, {7, 0x24, 0, 0, 0, 0, 0}, {5, 0x24, 0, 0, 0}}, 2, 3);
    bad.config.resize(80, 1); bad.config[2] = 80; bad.config[78] = 2;
    bad.mps0 = 8; bad.mouse_ep = 4; bad.mouse_if = 1; bad.knows_boot = false; bad.period = 83333.33 * 1.0025; bad.nak = 200;
    bad.damage = 40; bad.silent = 20; bad.deaf = 60; jitter = 6000;
    dev = &bad; bad.PowerOn();
    Ms(600);
    Check(bad.configured == 3, "an awkward mouse on a bad line: set up (" + bad.requests + ", resets " + std::to_string(bad.resets) + ")");
    Reports(bad, 600, "an awkward mouse on a bad line");
    std::printf("        (%d ACKs it never heard, so sent the same again)\n", bad.dups);
    Check(bad.dups > 10, "the same report twice: counted once");

    std::printf(g_errors ? "\nusbfs test: FAIL (%d)\n" : "\nusbfs test: PASS\n", g_errors);
    return g_errors ? 1 : 0;
}
