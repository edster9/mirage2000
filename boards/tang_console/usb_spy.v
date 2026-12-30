// ============================================================================
// Mirage 2000 — what do a USB port and its device say to each other?
// (boards/tang_console/usb_spy.v)
// ============================================================================
// A recorder next to one full-speed host (usb_fs_host.v), for a device that
// doesn't work. It needs no CPU: every 8 seconds, while the computer's serial
// port is quiet, it prints all it has, in hex, 8 words a line (sw/tools/usbspy.py
// reads it):
//   FEED + the host's state now, and how much of the time each line is high
//   512 words   what happened since power-on, until full (the same thing again and
//               again is noted once):
//                 1  the host's state changed     2  a transaction ended
//                 3  a byte came in
//   256 words   both lines, 48 million times a second, during the last
//               transaction that went wrong (or simply the last one)
// ============================================================================

`default_nettype none

module usb_spy #(parameter integer PAUSE = 400_000_000) (
    input  wire        clk48,
    input  wire [63:0] spy,                         // from the host
    input  wire        clk50,
    input  wire        may_send,                    // the serial pin is free
    output reg         sending,
    output wire        tx
);
    wire        x_go, x_done, rx_done, rx_ok, rx_we, line_dp, line_dm;
    wire [3:0]  m, x_pid;
    wire [2:0]  step;
    wire [1:0]  x_res;
    wire [6:0]  rx_n;
    wire [7:0]  rx_pid, rx_byte, tries;
    wire [1:0]  have;
    assign {have, x_go, x_done, rx_done, rx_ok, rx_we, line_dp, line_dm, m, x_pid, step, x_res, rx_n, rx_pid, rx_byte, tries}
         = spy[52:0];

    // ---- What happened --------------------------------------------------------------------
    reg [31:0] ev [0:511];
    reg [9:0]  ev_n = 10'd0;
    reg        ev_we = 1'b0;
    reg [31:0] ev_d = 32'd0, last_x = 32'd0;
    reg [3:0]  m_q = 4'd0;
    reg        seen = 1'b0, ok = 1'b0;              // an answer came in this transaction, a whole one
    wire [31:0] x_word = {4'h2, m, 1'b0, step, x_pid, seen, ok, x_res, rx_pid, rx_n[3:0]};
    wire       quiet_state = m >= 4'd9 && m != 4'd12;        // (asking for news, for ever)
    always @(posedge clk48) begin
        ev_we <= 1'b0;
        m_q   <= m;
        if (x_go) begin seen <= 1'b0; ok <= 1'b0; end
        if (rx_done) begin seen <= 1'b1; ok <= rx_ok; end
        if (rx_we) begin
            ev_we <= 1'b1; ev_d <= {4'h3, 1'b0, rx_n, 12'd0, rx_byte};
        end else if (x_done) begin
            if (x_word != last_x) begin ev_we <= 1'b1; ev_d <= x_word; last_x <= x_word; end
        end else if (m != m_q && !(quiet_state && m_q >= 4'd9)) begin
            ev_we <= 1'b1; ev_d <= {4'h1, m, 1'b0, step, 2'd0, have, 8'd0, tries};
        end
        if (ev_we && !ev_n[9]) begin ev[ev_n[8:0]] <= ev_d; ev_n <= ev_n + 10'd1; end
    end

    // ---- The lines during a transaction ------------------------------------------------------
    reg [31:0] raw [0:255];
    reg [31:0] raw_sh = 32'd0;
    reg [12:0] raw_n = 13'h1000;                    // samples so far (bit 12: full)
    reg        raw_keep = 1'b0;                     // one that went wrong: keep it
    always @(posedge clk48) begin
        raw_sh <= {raw_sh[29:0], line_dp, line_dm};
        if (x_done && (x_res == 2'd3 || (step == 3'd1 && x_pid == 4'h9))) raw_keep <= 1'b1;   // (or SET_ADDRESS's end)
        if (x_go && !raw_keep) raw_n <= 13'd0;
        else if (!raw_n[12])   raw_n <= raw_n + 13'd1;
        if (!raw_n[12] && raw_n[3:0] == 4'd15) raw[raw_n[11:4]] <= {raw_sh[29:0], line_dp, line_dm};
    end

    // ---- How often each line is high, in 256ths --------------------------------------------------
    reg [19:0] t = 20'd0, n_dp = 20'd0, n_dm = 20'd0;
    reg [15:0] high = 16'd0;
    always @(posedge clk48) begin
        t <= t + 20'd1;
        if (t == 20'hFFFFF) begin high <= {n_dp[19:12], n_dm[19:12]}; n_dp <= 20'd0; n_dm <= 20'd0; end
        else begin n_dp <= n_dp + {19'd0, line_dp}; n_dm <= n_dm + {19'd0, line_dm}; end
    end

    // ---- Printing it ------------------------------------------------------------------------------
    reg [28:0] pause = 29'd0;
    reg [9:0]  at = 10'd0;                          // 0-1: the head, then 512 + 256 words
    reg [3:0]  ch = 4'd0;                           // 8 digits, a space or the line's end
    reg [31:0] ev_q = 32'd0, raw_q = 32'd0, live1 = 32'd0, live2 = 32'd0;
    reg [2:0]  wait_q = 3'd0;
    reg [9:0]  shift = 10'h3FF;
    reg [3:0]  nbits = 4'd0;
    reg [8:0]  baud = 9'd0;
    wire [9:0] idx  = at - 10'd2;
    wire [31:0] word = at == 10'd0 ? live1 : at == 10'd1 ? live2 : idx[9] ? raw_q : ev_q;
    wire [3:0] digit = word[31 - 4 * ch[2:0] -: 4];
    wire       eol  = at[2:0] == 3'd7 || at == 10'd769;
    wire [7:0] char = ch == 4'd8 ? (eol ? 8'h0D : 8'h20) : ch == 4'd9 ? 8'h0A :
                      (digit < 4'd10 ? 8'h30 + {4'd0, digit} : 8'h37 + {4'd0, digit});
    initial sending = 1'b0;
    always @(posedge clk50) begin
        ev_q  <= ev[idx[8:0]];
        raw_q <= raw[idx[7:0]];
        live1 <= {16'hFEED, 1'b0, step, m, tries};  // (read while it may change: good enough to look at)
        live2 <= {high, 6'd0, ev_n};
        if (!sending) begin
            if (pause != PAUSE[28:0]) pause <= pause + 29'd1;
            else if (may_send) begin sending <= 1'b1; at <= 10'd0; ch <= 4'd0; wait_q <= 3'd0; end
        end else if (nbits != 4'd0) begin
            if (baud == 9'd433) begin baud <= 9'd0; shift <= {1'b1, shift[9:1]}; nbits <= nbits - 4'd1; end
            else baud <= baud + 9'd1;
        end else if (wait_q != 3'd7) wait_q <= wait_q + 3'd1;                  // (the memories' turn)
        else if (at == 10'd770) begin sending <= 1'b0; pause <= 29'd0; end
        else begin
            shift <= {1'b1, char, 1'b0}; nbits <= 4'd10; baud <= 9'd0;
            if (ch == (eol ? 4'd9 : 4'd8)) begin ch <= 4'd0; at <= at + 10'd1; wait_q <= 3'd0; end
            else ch <= ch + 4'd1;
        end
    end
    assign tx = shift[0];
endmodule

`default_nettype wire
