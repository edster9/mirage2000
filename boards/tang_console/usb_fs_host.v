// ============================================================================
// Mirage 2000 — a full-speed USB host for a mouse and a keyboard
// (boards/tang_console/usb_fs_host.v)
// ============================================================================
// USB has two old speeds. Low speed (1.5 Mbit/s) is for simple keyboards and
// mice: nand2mario's usb_hid_host speaks it. Many mice, and every wireless
// receiver, are full speed (12 Mbit/s) and only that: this module speaks it.
// The device says which it is by the line it pulls high: D- low speed, D+ full.
//
// On the wire, a USB conversation is small packets, always started by the host:
//
//   SOF                                  every millisecond: "frame number n"
//   IN  addr,ep   ->  DATA (or NAK)  -> ACK     "anything new?" "this" / "no"
//   SETUP addr,0  ->  DATA (8 bytes) -> ACK     a request ("control transfer")
//
// A packet: SYNC (0000 0001), a PID (which kind; its 4 bits, then inverted), the
// bytes, a CRC, and the end: both lines low for two bits (SE0). Bits are sent
// low bit first, NRZI (a 0 changes the lines, a 1 leaves them), and after six 1s
// a 0 is stuffed in, so there's always a change to keep time by.
//
// Four parts, each a small machine, from the wire up:
//   RX  the lines -> bytes      TX  bytes -> the lines
//   X   one transaction: a token, the data, the handshake
//   M   the device's life: plugged in, reset, asked what it is, given an address,
//       set up, then asked for news for ever; unplugged: from the start
//
// What M asks: the device's first 8 bytes (its packet size), then, after a second
// reset, SET_ADDRESS, its
// configuration (which interfaces: a wireless receiver is often a keyboard AND a
// mouse), SET_CONFIGURATION, and for each of the two SET_PROTOCOL "boot" (the
// fixed report every PC's BIOS understands: a mouse's is buttons, dx, dy) and
// SET_IDLE. The standard lets a mouse add bytes of its own after those three: by
// custom the first is the wheel (Linux's simple mouse driver reads it so too).
// No hubs.
//
// The boot report has to be asked for: after every reset a device is back at the one
// of its own, and a wireless receiver may refuse the request for a while (seen after
// a reload of the FPGA, which leaves the receiver powered: its own report starts with
// a number, which read as "the left button is held"). So M asks which of the two it
// is at (GET_PROTOCOL) and doesn't go on before it's the right one.
// ============================================================================

`default_nettype none

module usb_fs_host (
    input  wire        clk,                // 48 MHz: 4 clocks a bit
    input  wire        rst,
    input  wire        dp_i, dm_i,         // the lines, as the pins see them
    output reg         oe,                 // we drive them ...
    output reg         dp_o, dm_o,         // ... like this
    output wire        active,             // a full-speed device is here (the low-speed host must keep off)
    output reg         k_flip,             // flips with each new keyboard report ...
    output reg  [39:0] k_snap,             // ... {key4, key3, key2, key1, modifiers}
    output reg         m_flip,             // flips with each mouse report ...
    output reg  [26:0] m_snap,             // ... {wheel (+ away from you), buttons, dy, dx}
    output wire [63:0] spy                 // for the recorder (usb_spy.v)
);
    localparam [15:0] MS = 16'd48_000;       // clocks in a millisecond

    // ---- RX: the lines to bytes --------------------------------------------------------
    // The lines through two flip-flops, then a 4-clock bit clock that starts over at every
    // change: a bit is looked at in its middle.
    reg [2:0] dps, dms;
    always @(posedge clk) begin dps <= {dps[1:0], dp_i}; dms <= {dms[1:0], dm_i}; end
    wire      line_dp = dps[1], line_dm = dms[1];
    wire      change  = (dps[1] != dps[2]) || (dms[1] != dms[2]);
    reg [1:0] ph;
    always @(posedge clk) ph <= change ? 2'd0 : ph + 2'd1;
    wire      sample = (ph == 2'd1) && !oe && !change;
    wire      se0    = !line_dp && !line_dm;

    reg        rx_on;                       // inside a packet (after its SYNC)
    reg        rx_last;                     // the line's last level (1: J, D+ high)
    reg [7:0]  rx_sh;                       // the bits, the newest at the top
    reg [2:0]  rx_ones, rx_bit;
    reg [6:0]  rx_n;                        // bytes so far, the PID included
    reg [7:0]  rx_pid;
    reg [15:0] rx_crc;
    reg        rx_bad;                      // a missing stuffed 0
    reg        rx_done;                     // one clock: the packet has ended (rx_pid, rx_n, rx_ok)
    reg        rx_ok;                       // PID and CRC right, whole bytes
    reg        rx_we;                       // a byte for the buffer: rx_sh, at rx_n - 2
    wire       rx_b = (line_dp == rx_last); // NRZI: no change = 1

    function [15:0] crc16(input [15:0] c, input b);
        crc16 = {1'b0, c[15:1]} ^ ((c[0] ^ b) ? 16'hA001 : 16'h0000);
    endfunction

    always @(posedge clk) begin
        rx_done <= 1'b0;
        rx_we   <= 1'b0;
        if (rst || oe) begin
            rx_on   <= 1'b0;
            rx_last <= 1'b1;
            rx_sh   <= 8'hFF;
        end else if (sample) begin
            rx_last <= line_dp;
            if (!rx_on) begin
                rx_sh <= {rx_b, rx_sh[7:1]};
                if ({rx_b, rx_sh[7:2]} == 7'b1000000 && !se0) begin     // SYNC's end: 000000 1
                    rx_on   <= 1'b1;
                    rx_ones <= 3'd1;                            // (its 1 counts for the stuffing)
                    rx_bit  <= 3'd0;
                    rx_n    <= 7'd0;
                    rx_bad  <= 1'b0;
                    rx_crc  <= 16'hFFFF;
                end
                if (se0) rx_sh <= 8'hFF;
            end else if (se0) begin                             // the end of the packet
                rx_on   <= 1'b0;
                rx_sh   <= 8'hFF;
                rx_done <= 1'b1;
                rx_ok   <= !rx_bad && rx_n != 7'd0 && rx_pid[3:0] == ~rx_pid[7:4] &&
                           (rx_n == 7'd1 || rx_crc == 16'hB001);      // (what's left when the CRC is right)
            end else if (rx_ones == 3'd6) begin                 // the stuffed 0: thrown away
                rx_ones <= 3'd0;
                if (rx_b) rx_bad <= 1'b1;
            end else begin
                rx_ones <= rx_b ? rx_ones + 3'd1 : 3'd0;
                rx_sh   <= {rx_b, rx_sh[7:1]};
                rx_bit  <= rx_bit + 3'd1;
                if (rx_n != 7'd0) rx_crc <= crc16(rx_crc, rx_b);
                if (rx_bit == 3'd7) begin
                    if (rx_n == 7'd0) rx_pid <= {rx_b, rx_sh[7:1]};
                    else              rx_we  <= 1'b1;
                    if (rx_n != 7'd127) rx_n <= rx_n + 7'd1;
                end
            end
        end
    end

    // The last data packet's bytes (and its CRC after them).
    reg  [7:0] mem [0:127];
    reg  [6:0] rd_at;
    reg  [7:0] rd;
    always @(posedge clk) if (rx_we) mem[rx_n - 7'd2] <= rx_sh;
    always @(posedge clk) rd <= mem[rd_at];

    reg         bus_reset;                  // M: hold both lines low

    // ---- TX: bytes to the lines ----------------------------------------------------------
    // A packet is its PID and then nothing (a handshake), a token's 16 bits, or data and a CRC.
    localparam [1:0] K_PID = 2'd0, K_TOKEN = 2'd1, K_DATA = 2'd2;
    reg        tx_go;                       // one clock: send ...
    reg  [3:0] tx_pid;
    reg  [1:0] tx_kind;
    reg [10:0] tx_token;                    // {endpoint, address}, or the frame number
    reg        tx_setup;                    // K_DATA: the 8 bytes of the request (else none)
    reg        tx_done;                     // one clock: all sent, the lines let go
    reg [63:0] request;                     // the request, its first byte lowest

    function [4:0] crc5(input [10:0] d);
        integer i;
        reg [4:0] c;
        begin
            c = 5'h1F;
            for (i = 0; i < 11; i = i + 1) c = {1'b0, c[4:1]} ^ ((c[0] ^ d[i]) ? 5'h14 : 5'h00);
            crc5 = ~c;
        end
    endfunction

    reg [1:0]  tx_ph;
    reg [2:0]  tx_st;                       // 0 idle, 1 bits, 2 a clock to end, 3-4 SE0, 5 J
    reg [95:0] tx_sh;                       // everything but the data's CRC, the next bit lowest
    reg [6:0]  tx_left;
    reg [15:0] tx_crc;
    reg [6:0]  tx_crc_at;                   // the CRC covers the bits from this many left
    reg        tx_with_crc, tx_in_crc;
    reg [2:0]  tx_ones;
    wire       tx_b = tx_in_crc ? ~tx_crc[0] : tx_sh[0];

    always @(posedge clk) begin
        tx_done <= 1'b0;
        tx_ph   <= tx_ph + 2'd1;
        if (rst || bus_reset) begin
            tx_st <= 3'd0;
            oe    <= bus_reset && !rst;      // a USB reset: both lines low
            dp_o  <= 1'b0;
            dm_o  <= 1'b0;
        end else if (tx_st == 3'd0) begin
            oe    <= 1'b0;
            tx_ph <= 2'd0;
            if (tx_go) begin
                tx_st       <= 3'd1;
                oe          <= 1'b1;
                dp_o        <= 1'b1;         // from J ...
                dm_o        <= 1'b0;
                tx_ones     <= 3'd0;
                tx_crc      <= 16'hFFFF;
                tx_in_crc   <= 1'b0;
                tx_with_crc <= tx_kind == K_DATA;
                tx_crc_at   <= tx_setup ? 7'd64 : 7'd0;
                tx_left     <= tx_kind == K_TOKEN ? 7'd32 : (tx_kind == K_DATA && tx_setup) ? 7'd80 : 7'd16;
                tx_sh       <= {16'd0, tx_kind == K_TOKEN ? {48'd0, crc5(tx_token), tx_token} : request,
                                ~tx_pid, tx_pid, 8'h80};
            end
        end else if (tx_ph == 2'd3) begin
            case (tx_st)
                3'd1: begin
                    if (tx_ones == 3'd6) begin                  // stuff a 0
                        dp_o <= ~dp_o; dm_o <= ~dm_o;
                        tx_ones <= 3'd0;
                        if (tx_left == 7'd0) tx_st <= 3'd2;
                    end else begin
                        if (!tx_b) begin dp_o <= ~dp_o; dm_o <= ~dm_o; end
                        tx_ones <= tx_b ? tx_ones + 3'd1 : 3'd0;
                        if (tx_in_crc)                                tx_crc <= {1'b1, tx_crc[15:1]};
                        else if (tx_with_crc && tx_left <= tx_crc_at) tx_crc <= crc16(tx_crc, tx_sh[0]);
                        tx_sh   <= {1'b0, tx_sh[95:1]};
                        tx_left <= tx_left - 7'd1;
                        if (tx_left == 7'd1) begin
                            if (tx_with_crc && !tx_in_crc) begin
                                tx_in_crc <= 1'b1;
                                tx_left   <= 7'd16;
                            end else if (!(tx_b && tx_ones == 3'd5)) begin
                                tx_st <= 3'd2;                  // (a sixth 1 at the very end: one more 0 first)
                            end
                        end
                    end
                end
                3'd2: begin dp_o <= 1'b0; dm_o <= 1'b0; tx_st <= 3'd3; end      // SE0, two bits
                3'd3: tx_st <= 3'd4;
                3'd4: begin dp_o <= 1'b1; tx_st <= 3'd5; end                    // J, one bit
                3'd5: begin oe <= 1'b0; tx_st <= 3'd0; tx_done <= 1'b1; end
                default: tx_st <= 3'd0;
            endcase
        end
    end

    // ---- X: one transaction --------------------------------------------------------------
    localparam [3:0] PID_OUT = 4'h1, PID_IN = 4'h9, PID_SOF = 4'h5, PID_SETUP = 4'hD,
                     PID_DATA0 = 4'h3, PID_DATA1 = 4'hB, PID_ACK = 4'h2, PID_NAK = 4'hA, PID_STALL = 4'hE;
    localparam [3:0] X_IDLE = 4'd0, X_TOKEN = 4'd1, X_GAP = 4'd2, X_DATA = 4'd3, X_WAIT = 4'd4, X_ACKGAP = 4'd5,
                     X_ACK = 4'd6, X_SOF = 4'd7, X_REST = 4'd8;
    localparam [1:0] R_OK = 2'd0, R_NAK = 2'd1, R_STALL = 2'd2, R_ERR = 2'd3;
    reg        x_go, sof_go;                // one clock: do this transaction / send a SOF
    reg  [3:0] x_pid;                       // SETUP, IN or OUT (an OUT is always empty: a request's end)
    reg  [3:0] x_ep;
    reg  [6:0] x_addr;
    reg [10:0] frame;
    reg  [3:0] x;
    reg  [7:0] x_t;
    reg        x_done;                      // one clock: finished ...
    reg  [1:0] x_res;                       // ... like this
    reg  [6:0] x_len;                       // IN: the data's bytes ...
    reg        x_tog;                       // ... and DATA0 or DATA1

    always @(posedge clk) begin
        tx_go  <= 1'b0;
        x_done <= 1'b0;
        x_t    <= x_t + 8'd1;
        if (rst || bus_reset) begin
            x <= X_IDLE;
        end else case (x)
            X_IDLE: begin
                tx_kind  <= K_TOKEN;
                tx_setup <= 1'b0;
                if (sof_go) begin
                    tx_pid <= PID_SOF; tx_token <= frame; tx_go <= 1'b1; x <= X_SOF;
                end else if (x_go) begin
                    tx_pid <= x_pid; tx_token <= {x_ep, x_addr}; tx_go <= 1'b1; x <= X_TOKEN;
                end
            end
            X_SOF: if (tx_done) x <= X_IDLE;                    // (M leaves it time)
            X_TOKEN: if (tx_done) begin x_t <= 8'd0; x <= x_pid == PID_IN ? X_WAIT : X_GAP; end
            X_GAP: if (x_t == 8'd12) begin                      // three bits, then our data
                tx_kind  <= K_DATA;
                tx_setup <= x_pid == PID_SETUP;
                tx_pid   <= x_pid == PID_SETUP ? PID_DATA0 : PID_DATA1;
                tx_go    <= 1'b1;
                x        <= X_DATA;
            end
            X_DATA: if (tx_done) begin x_t <= 8'd0; x <= X_WAIT; end
            X_WAIT: begin                                       // the device's turn: 18 bits at most, and a margin
                if (rx_on || change) x_t <= 8'd0;               // (any change: it's still sending, if badly)
                x_tog <= rx_pid[3];
                x_len <= rx_n - 7'd3;                           // (less the PID and the CRC)
                if (rx_done) begin
                    x_t <= 8'd0;
                    if (rx_ok && x_pid == PID_IN && rx_pid[2:0] == 3'b011 && rx_n >= 7'd3) begin
                        x_res <= R_OK; x <= X_ACKGAP;
                    end else begin
                        x_res  <= !rx_ok ? R_ERR : rx_pid[3:0] == PID_NAK ? R_NAK : rx_pid[3:0] == PID_STALL ? R_STALL :
                                  (rx_pid[3:0] == PID_ACK && x_pid != PID_IN) ? R_OK : R_ERR;
                        x      <= X_REST;
                    end
                end else if (x_t == 8'd120) begin
                    x_t <= 8'd0; x_res <= R_ERR; x <= X_REST;
                end
            end
            X_ACKGAP: if (x_t == 8'd10) begin                   // (2 to 7.5 bits after the packet's end)
                tx_kind <= K_PID; tx_pid <= PID_ACK; tx_go <= 1'b1; x <= X_ACK;
            end
            X_ACK: if (tx_done) begin x_t <= 8'd0; x <= X_REST; end
            X_REST: if (x_t == 8'd12) begin                     // two bits of rest before the next packet: the
                x_done <= 1'b1; x <= X_IDLE;                    //  device still drives its last one when we get here
            end
            default: x <= X_IDLE;
        endcase
    end

    // ---- M: the device's life --------------------------------------------------------------
    localparam [3:0] M_GONE = 4'd0, M_RESET = 4'd1, M_SETTLE = 4'd2, M_ASK = 4'd3, M_SETUP = 4'd4, M_DATA = 4'd5,
                     M_READ = 4'd6, M_STATUS = 4'd7, M_NEXT = 4'd8, M_POLL = 4'd9, M_POLLED = 4'd10, M_REPORT = 4'd11,
                     M_NOTHING = 4'd12, M_WAITF = 4'd13;
    reg  [3:0]  m;
    reg  [2:0]  step;                       // which request
    reg  [15:0] ms_t;                       // clocks in this frame
    reg  [7:0]  ms_n;                       // milliseconds waited
    reg         sof_due, busy;
    reg  [7:0]  gone_t;                     // both lines low this long: unplugged
    reg  [7:0]  tries;                      // things gone wrong in a row (or NAKs, in frames)
    reg         want;                       // the data's next DATA0/DATA1
    reg  [7:0]  got;                        // the answer's bytes so far
    reg  [6:0]  at;                         // reading the buffer: this byte ...
    reg  [1:0]  at_t;                       // ... (the memory takes a clock)
    // what the device said
    reg  [6:0]  mps0;                       // endpoint 0's packet size
    reg  [7:0]  total, cfg;
    reg  [7:0]  d_len, d_type, d_at;        // the descriptor being read: length, type, where in it
    reg         in_mouse, in_kbd, alt0;     // the interface being read is one of ours
    reg  [7:0]  iface;
    reg         have_m, have_k;
    reg  [7:0]  m_if, k_if;
    reg  [3:0]  m_ep, k_ep;
    reg         m_tog, k_tog, poll_k;
    reg  [7:0]  r0, r1, r2, r3, r4;
    reg         check;                      // S_MPROTO's second half: which report is the mouse at?
    reg         refused, unknown, own;      // SET_PROTOCOL was; GET_PROTOCOL was; it's at its own report
    reg  [3:0]  again;                      // asked so many times

    assign active = m != M_GONE;
    assign spy    = {11'd0, have_k, have_m, x_go, x_done, rx_done, rx_ok, rx_we, line_dp, line_dm, m, x_pid, step,
                     x_res, rx_n, rx_pid, rx_sh, tries};

    // The requests: {length, index, value, request, type}
    localparam [2:0] S_DEV = 3'd0, S_ADDR = 3'd1, S_CONF = 3'd2, S_SETCONF = 3'd3, S_MPROTO = 3'd4, S_MIDLE = 3'd5,
                     S_KPROTO = 3'd6, S_KIDLE = 3'd7;
    always @(posedge clk)
        case (step)
            S_DEV:     request <= {16'd8,   16'd0, 16'h0100, 8'h06, 8'h80};             // GET_DESCRIPTOR, the device's
            S_ADDR:    request <= {16'd0,   16'd0, 16'd1,    8'h05, 8'h00};             // SET_ADDRESS 1
            S_CONF:    request <= {16'd255, 16'd0, 16'h0200, 8'h06, 8'h80};             // GET_DESCRIPTOR, the configuration
            S_SETCONF: request <= {16'd0,   16'd0, 8'd0, cfg, 8'h09, 8'h00};            // SET_CONFIGURATION
            S_MPROTO:  request <= check ? {16'd1, 8'd0, m_if, 16'd0, 8'h03, 8'hA1}      // GET_PROTOCOL
                                        : {16'd0, 8'd0, m_if, 16'd0, 8'h0B, 8'h21};     // SET_PROTOCOL: boot
            S_MIDLE:   request <= {16'd0,   8'd0, m_if, 16'd0, 8'h0A, 8'h21};           // SET_IDLE: only when it changes
            S_KPROTO:  request <= {16'd0,   8'd0, k_if, 16'd0, 8'h0B, 8'h21};
            default:   request <= {16'd0,   8'd0, k_if, 16'd0, 8'h0A, 8'h21};
        endcase
    wire checking  = step == S_MPROTO && check;
    wire asks_data = step == S_DEV || step == S_CONF || checking;
    // A new transaction may start: the frame's SOF is out and there's time for it before the next.
    wire room = !sof_due && !busy && ms_t > 16'd200 && ms_t < 16'd36_000;

    always @(posedge clk) begin
        x_go   <= 1'b0;
        sof_go <= 1'b0;
        if (x_done) busy <= 1'b0;

        // ---- time: frames of a millisecond, each begun by a SOF ----
        if (ms_t == MS - 16'd1) begin
            ms_t    <= 16'd0;
            ms_n    <= ms_n + 8'd1;
            sof_due <= m != M_GONE && m != M_RESET;
        end else ms_t <= ms_t + 16'd1;
        if (sof_due && !busy && x == X_IDLE && !x_go) begin
            sof_due <= 1'b0;
            sof_go  <= 1'b1;
            frame   <= frame + 11'd1;
        end

        case (m)
            M_GONE: begin                                       // nothing here (or a low-speed device)
                bus_reset <= 1'b0;
                have_m <= 1'b0; have_k <= 1'b0;
                x_addr <= 7'd0;
                step   <= S_DEV;
                check  <= 1'b0;
                again  <= 4'd0;
                busy   <= 1'b0;
                sof_due <= 1'b0;
                if (!(line_dp && !line_dm)) begin ms_n <= 8'd0; ms_t <= 16'd0; end
                else if (ms_n == 8'd100) begin                  // D+ high for 100 ms: a full-speed device
                    m <= M_RESET; ms_n <= 8'd0; bus_reset <= 1'b1;
                end
            end
            M_RESET: begin
                have_m <= 1'b0; have_k <= 1'b0;
                x_addr <= 7'd0;
                check  <= 1'b0;
                again  <= 4'd0;
                busy   <= 1'b0;
                tries  <= 8'd0;
                if (ms_n == 8'd20) begin bus_reset <= 1'b0; m <= M_SETTLE; ms_n <= 8'd0; end
            end
            M_SETTLE: if (ms_n == 8'd20) m <= M_ASK;            // (also after SET_ADDRESS)
            M_ASK: begin                                        // the next request, or straight to the news
                want  <= 1'b1;
                got   <= 8'd0;
                total <= 8'd255;
                d_at  <= 8'd0;
                tries <= 8'd0;
                in_mouse <= 1'b0; in_kbd <= 1'b0;
                m_tog <= 1'b0; k_tog <= 1'b0;
                unknown <= 1'b0; own <= 1'b0;
                if ((step == S_MPROTO || step == S_MIDLE) && !have_m) step <= S_KPROTO;
                else if ((step == S_KPROTO || step == S_KIDLE) && !have_k) m <= have_m ? M_POLL : M_NOTHING;
                else m <= M_SETUP;
            end
            M_SETUP: if (busy) begin
                if (x_done) begin
                    if (x_res == R_OK) begin m <= asks_data ? M_DATA : M_STATUS; tries <= 8'd0; end
                    else tries <= tries + 8'd1;
                end
            end else if (tries == 8'd10 && checking) begin unknown <= 1'b1; m <= M_NEXT; end
            else if (tries == 8'd10) begin m <= M_RESET; bus_reset <= 1'b1; ms_n <= 8'd0; step <= S_DEV; end
            else if (room && (tries == 8'd0 || ms_t == 16'd300)) begin     // (again: in the next frame)
                x_go <= 1'b1; busy <= 1'b1; x_pid <= PID_SETUP; x_ep <= 4'd0; end

            M_DATA: if (busy) begin                             // the answer, packet by packet
                if (x_done) begin
                    if (x_res == R_OK) begin
                        tries <= 8'd0;
                        if (x_tog == want) begin m <= M_READ; want <= ~want; at <= 7'd0; at_t <= 2'd0; end
                    end else if (x_res == R_STALL) tries <= 8'd250;
                    else tries <= tries + 8'd1;
                end
            end else if (tries >= 8'd250 && checking) begin unknown <= 1'b1; m <= M_NEXT; end
            else if (tries >= 8'd250) begin m <= M_RESET; bus_reset <= 1'b1; ms_n <= 8'd0; step <= S_DEV; end
            else if (room) begin x_go <= 1'b1; busy <= 1'b1; x_pid <= PID_IN; x_ep <= 4'd0; end

            M_READ: if (at == x_len) begin                      // its bytes, one by one
                if (step == S_DEV || got >= total || x_len < mps0) m <= M_STATUS;
                else m <= M_DATA;
            end else begin
                at_t <= at_t + 2'd1;
                if (at_t == 2'd3) begin
                    at  <= at + 7'd1;
                    if (got != 8'd255) got <= got + 8'd1;
                    if (step == S_DEV) begin
                        if (at == 7'd7) mps0 <= rd[6:0];
                    end else if (checking) begin
                        if (at == 7'd0) own <= rd[0];
                    end else begin
                        d_at <= (d_at != 8'd0 && d_at == d_len - 8'd1) ? 8'd0 : d_at + 8'd1;
                        case (d_at)
                            8'd0: d_len  <= rd < 8'd2 ? 8'd2 : rd;
                            8'd1: d_type <= rd;
                            default: case (d_type)
                                8'd2: begin                     // the configuration
                                    if (d_at == 8'd2) total <= rd;
                                    if (d_at == 8'd3 && rd != 8'd0) total <= 8'd255;
                                    if (d_at == 8'd5) cfg <= rd;
                                end
                                8'd4: begin                     // an interface: HID, boot, mouse or keyboard?
                                    if (d_at == 8'd2) begin iface <= rd; in_mouse <= 1'b0; in_kbd <= 1'b0; end
                                    if (d_at == 8'd3) alt0 <= rd == 8'd0;
                                    if (d_at == 8'd5 && rd != 8'd3) alt0 <= 1'b0;
                                    if (d_at == 8'd6 && rd != 8'd1) alt0 <= 1'b0;
                                    if (d_at == 8'd7) begin
                                        in_mouse <= alt0 && rd == 8'd2 && !have_m;
                                        in_kbd   <= alt0 && rd == 8'd1 && !have_k;
                                    end
                                end
                                8'd5: if (d_at == 8'd2 && rd[7]) begin      // its IN endpoint
                                    if (in_mouse) begin have_m <= 1'b1; m_if <= iface; m_ep <= rd[3:0]; end
                                    if (in_kbd)   begin have_k <= 1'b1; k_if <= iface; k_ep <= rd[3:0]; end
                                    in_mouse <= 1'b0; in_kbd <= 1'b0;
                                end
                                default: ;
                            endcase
                        endcase
                    end
                end
            end
            M_STATUS: if (busy) begin                           // the request's end: an empty packet the other way
                if (x_done) begin
                    if (x_res == R_OK || (x_res == R_STALL && step >= S_MPROTO)) m <= M_NEXT;   // (not every mouse
                    else if (x_res == R_STALL) tries <= 8'd250;                                  //  knows the last four)
                    if (!checking) refused <= x_res != R_OK;
                    else tries <= tries + 8'd1;
                end
            end else if (tries >= 8'd250) begin m <= M_RESET; bus_reset <= 1'b1; ms_n <= 8'd0; step <= S_DEV; end
            else if (room) begin x_go <= 1'b1; busy <= 1'b1; x_pid <= asks_data ? PID_OUT : PID_IN; x_ep <= 4'd0; end
            M_NEXT: begin
                m <= M_ASK;
                step <= step + 3'd1;
                // A second reset, then its address: the standard doesn't ask for it, but PCs do it, and
                // some devices count on it (the wireless mouse of board day 2 took its address and then
                // never answered to it).
                if (step == S_DEV) begin m <= M_RESET; bus_reset <= 1'b1; ms_n <= 8'd0; end
                if (step == S_ADDR) begin x_addr <= 7'd1; m <= M_SETTLE; ms_n <= 8'd0; end
                if (step == S_MPROTO) begin
                    check <= !check;
                    if (!check) step <= S_MPROTO;               // (asked: now, did it?)
                    else if ((unknown ? refused : own) && again != (unknown ? 4'd3 : 4'd15)) begin
                        step  <= S_MPROTO;                      // no: again, in 20 ms (a few times; one that
                        again <= again + 4'd1;                  //  knows neither request has only one report)
                        m <= M_SETTLE; ms_n <= 8'd0;
                    end
                end
                if (step == S_KIDLE) begin step <= S_KIDLE; tries <= 8'd0; m <= M_POLL; end
            end

            // ---- any news? The mouse every 2 ms, the keyboard every 4 ----
            M_POLL: if (tries >= 8'd100) begin m <= M_RESET; bus_reset <= 1'b1; ms_n <= 8'd0; step <= S_DEV; end
            else if (room && ((have_m && !frame[0]) || (have_k && frame[1:0] == 2'd1))) begin
                x_go <= 1'b1; busy <= 1'b1; x_pid <= PID_IN;
                poll_k <= frame[0];
                x_ep   <= frame[0] ? k_ep : m_ep;
                m      <= M_POLLED;
            end
            M_POLLED: if (x_done) begin
                m <= M_WAITF;
                if (x_res == R_OK) begin
                    tries <= 8'd0;
                    if (x_tog == (poll_k ? k_tog : m_tog)) begin          // (the other: one we've had; its ACK got lost)
                        if (poll_k) k_tog <= ~k_tog; else m_tog <= ~m_tog;
                        m <= M_REPORT; at <= 7'd0; at_t <= 2'd0;
                    end
                end else if (x_res == R_NAK) tries <= 8'd0;
                else tries <= tries + 8'd10;
            end
            M_REPORT: if (at == x_len || at == 7'd6) begin
                if (poll_k) begin
                    if (x_len >= 7'd6) begin k_snap <= {r4, r3, r2, r1, r0}; k_flip <= ~k_flip; end
                end else if (x_len >= 7'd3) begin m_snap <= {x_len >= 7'd4 ? r3 : 8'd0, r0[2:0], r2, r1}; m_flip <= ~m_flip; end
                m <= M_WAITF;
            end else begin
                at_t <= at_t + 2'd1;
                if (at_t == 2'd3) begin
                    at <= at + 7'd1;
                    case (at)
                        7'd0: r0 <= rd;
                        7'd1: if (!poll_k) r1 <= rd;                      // (a keyboard's second byte says nothing)
                        7'd2: if (poll_k) r1 <= rd; else r2 <= rd;
                        7'd3: if (poll_k) r2 <= rd; else r3 <= rd;
                        7'd4: if (poll_k) r3 <= rd;
                        7'd5: if (poll_k) r4 <= rd;
                        default: ;
                    endcase
                end
            end
            M_WAITF: if (ms_t < 16'd100) m <= M_POLL;            // one question a frame
            default: ;                                          // M_NOTHING: not for us; wait until it's unplugged
        endcase

        // ---- unplugged: both lines low, and not by us, for longer than any packet's end ----
        if (oe || !se0) gone_t <= 8'd0;
        else if (gone_t != 8'd255) gone_t <= gone_t + 8'd1;
        if (rst || (gone_t == 8'd254 && m != M_GONE && m != M_RESET)) begin
            m <= M_GONE; ms_n <= 8'd0; ms_t <= 16'd0;
            if (k_snap != 40'd0) begin k_snap <= 40'd0; k_flip <= ~k_flip; end     // no key held any more
            bus_reset <= 1'b0;
        end
        if (rst) begin
            k_flip <= 1'b0; m_flip <= 1'b0; k_snap <= 40'd0; m_snap <= 27'd0; frame <= 11'd0;
            tries <= 8'd0; gone_t <= 8'd0; busy <= 1'b0; sof_due <= 1'b0; mps0 <= 7'd8;
        end
        rd_at <= at;
    end
endmodule

`default_nettype wire
