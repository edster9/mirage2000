// ============================================================================
// Mirage 2000 — the picture out of the board: DVI on the HDMI port
// (boards/tang_console/dvi_out.v)
// ============================================================================
// system_top's video pins (8-bit red, green, blue; the syncs; display enable),
// as the TMDS signal an HDMI monitor takes: DVI, the picture only. (HDMI's data
// islands, for sound, come with Aria, the sound chip. The Mirage 64's
// hdmi_encode.v already builds them.)
//
// In each pixel's time, one 10-bit TMDS word on each of the three data pairs
// (blue with the syncs, green, red) and the clock pair (5 ones, 5 zeros: the
// pixel clock itself). At 1080p60 that's 148.5 MHz x 10 = 1.485 Gbit/s per
// pair: the chip's hard serializers (OSER10: ten bits per pixel clock, from a
// 5x clock on both edges, 742.5 MHz) into emulated LVDS pins (ELVDS_OBUF: the
// Tang Console's HDMI pins are LVCMOS33D, as SNESTang drives them). The fabric
// could never shift bits that fast; the Mirage 64's ODDR shifter ran at 125 MHz.
//
// To verify on board day: 1.485 Gbit/s through these pins (Gowin lists 1080p60
// for its GW5A kits; our inventory's LVDS figure was 1.25). Fallback: 720p.
// ============================================================================

`default_nettype none

module dvi_out (
    input  wire       clk,          // the pixel clock: 148.5 MHz
    input  wire       clk_5x,       // 742.5 MHz, from the same PLL
    input  wire       reset,        // (unused since Day 5: the serializers need none)
    input  wire [7:0] r, g, b,
    input  wire       hsync, vsync, de,
    output wire [2:0] tmds_d_p, tmds_d_n,     // blue, green, red
    output wire       tmds_clk_p, tmds_clk_n
);
    // (a clock first to get here from Iris, across the chip: board day 2)
    reg [7:0] r1, g1, b1;
    reg       hs1, vs1, de1;
    always @(posedge clk) {r1, g1, b1, hs1, vs1, de1} <= {r, g, b, hsync, vsync, de};

    wire [9:0] q [0:3];
    tmds_encoder enc_b (.clk(clk), .d(b1), .c({vs1, hs1}), .de(de1), .q(q[0]));
    tmds_encoder enc_g (.clk(clk), .d(g1), .c(2'b00),      .de(de1), .q(q[1]));
    tmds_encoder enc_r (.clk(clk), .d(r1), .c(2'b00),      .de(de1), .q(q[2]));
    assign q[3] = 10'b0000011111;

    wire [3:0] ser, pin_p, pin_n;
    genvar k;
    generate
        for (k = 0; k < 4; k = k + 1) begin : g_out
            OSER10 ser10 (                          // bit 0 first, as TMDS sends them
                .Q(ser[k]), .D0(q[k][0]), .D1(q[k][1]), .D2(q[k][2]), .D3(q[k][3]), .D4(q[k][4]),
                .D5(q[k][5]), .D6(q[k][6]), .D7(q[k][7]), .D8(q[k][8]), .D9(q[k][9]),
                .PCLK(clk), .FCLK(clk_5x), .RESET(1'b0)    // (no reset needed: it only shifts)
            );
            ELVDS_OBUF pair (.I(ser[k]), .O(pin_p[k]), .OB(pin_n[k]));
        end
    endgenerate
    assign {tmds_clk_p, tmds_d_p} = pin_p;
    assign {tmds_clk_n, tmds_d_n} = pin_n;
endmodule

// ---- One TMDS encoder (the DVI 1.0 specification's algorithm) ----------------
// (From the Mirage 64, boards/primer25k/hdmi_encode.v, proven on its board; here in
// two stages, a clock each: at 148.5 MHz the whole algorithm in one clock was too
// slow (board prep, Day 5). Every channel the same: the picture stays aligned.)
module tmds_encoder (
    input  wire       clk,
    input  wire [7:0] d,          // the color
    input  wire [1:0] c,          // the control bits (channel 0: {vsync, hsync}; 1, 2: CTL)
    input  wire       de,         // 1 = send the color, 0 = send the control bits
    output reg  [9:0] q
);
    // 1. Transition-minimize: each bit is the previous one XOR (or XNOR) this one.
    //    XNOR when the byte has many 1s: that's what keeps the changes few.
    function [3:0] ones8(input [7:0] v);
        ones8 = {3'd0, v[0]} + v[1] + v[2] + v[3] + v[4] + v[5] + v[6] + v[7];
    endfunction
    wire [3:0] n1d = ones8(d);
    wire       use_xnor = (n1d > 4'd4) || (n1d == 4'd4 && !d[0]);
    wire [8:0] qm;
    assign qm[0] = d[0];
    genvar i;
    generate
        for (i = 1; i < 8; i = i + 1) begin : g_qm
            assign qm[i] = use_xnor ? ~(qm[i-1] ^ d[i]) : (qm[i-1] ^ d[i]);
        end
    endgenerate
    assign qm[8] = ~use_xnor;           // (tells the receiver which one was used)

    // (stage 1: the transition-minimized word, its count of 1s, the control bits)
    reg [8:0] qm1;
    reg [3:0] n1q;
    reg [1:0] c1;
    reg       de1;
    always @(posedge clk) begin
        qm1 <= qm;
        n1q <= ones8(qm[7:0]);
        c1  <= c;
        de1 <= de;
    end

    // 2. DC balance: keep a running count of (1s - 0s) sent; invert the 8 bits
    //    when that brings the count back towards 0 (bit 9 says "inverted").
    wire signed [4:0] diff = $signed({1'b0, n1q}) - $signed(5'd4);   // (1s - 0s) / 2
    reg  signed [4:0] cnt;                                           // running (1s - 0s) / 2

    always @(posedge clk) begin
        if (!de1) begin
            cnt <= 5'sd0;
            case (c1)
                2'b00:   q <= 10'b1101010100;
                2'b01:   q <= 10'b0010101011;
                2'b10:   q <= 10'b0101010100;
                default: q <= 10'b1010101011;
            endcase
        end else if (cnt == 5'sd0 || diff == 5'sd0) begin
            q   <= {~qm1[8], qm1[8], qm1[8] ? qm1[7:0] : ~qm1[7:0]};
            cnt <= qm1[8] ? cnt + diff : cnt - diff;
        end else if ((cnt > 5'sd0 && diff > 5'sd0) || (cnt < 5'sd0 && diff < 5'sd0)) begin
            q   <= {1'b1, qm1[8], ~qm1[7:0]};
            cnt <= cnt - diff + (qm1[8] ? 5'sd1 : 5'sd0);
        end else begin
            q   <= {1'b0, qm1[8], qm1[7:0]};
            cnt <= cnt + diff - (qm1[8] ? 5'sd0 : 5'sd1);
        end
    end
endmodule

`default_nettype wire
