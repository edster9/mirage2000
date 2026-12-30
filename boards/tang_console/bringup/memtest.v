// ============================================================================
// Mirage 2000 — the SDRAM module, tested on the board (boards/tang_console/bringup/memtest.v)
// ============================================================================
// The computer's own controller (../sdram32.v) and pins, with a tester on the chip RAM
// plug in Mira's place. Each pass, over all 32 MB:
//   1. write every word with random data (stream A)
//   2. write every word again with other data (stream B), only some of its bytes
//   3. read every word: each byte must be B's or A's, as the byte masks said
// Even passes go through the memory in order (rows stay open, as Iris reads); odd
// passes with the address bits reversed (another row on every access).
// The streams are xorshift32: the same start gives the same words again, so nothing
// needs remembering, and a word at a wrong address is an error too.
//
// Serial, 115200 baud, a line a second (numbers in hex):
//   Memtest pass=0007 bad=00000000 bits=00000000 last=00000000 read=0123 lock=11 got=00000000 exp=00000000
//   bad = wrong words in all passes, bits = which data bits were ever wrong, last = wrong
//   words in the last pass, read = the last in-order pass's reading time, in 2^17 clocks
//   of 148.75 MHz (0.88 ms); lock = the two PLLs; got, exp = the last in-order pass's first
//   wrong word, and what it should have been
// ============================================================================

`default_nettype none

module mirage2000_memtest #(
    parameter integer AW = 23,              // words = 2^AW (the simulation: fewer)
    parameter integer SECOND = 50_000_000,  // clk50 clocks between lines
    parameter integer SDRAM_MHZ = 100
) (
    input  wire        clk50,
    input  wire        btn_reset_n,
    output wire        uart_tx,
    output wire        sdram_clk,
    output wire        sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n,
    output wire [1:0]  sdram_ba,
    output wire [12:0] sdram_a,
    output wire [1:0]  sdram_dqm,
    inout  wire [15:0] sdram_dq,
    output wire        led_heartbeat,
    output wire        led_ddr3             // (here: lit while every pass was perfect)
);
    wire clk, clk_5x, lock_v, clk2, clk2_sd, clk_usb, lock_m;
    Gowin_PLL_Video pll_v (.clkin(clk50), .clkout0(clk), .clkout1(clk_5x), .lock(lock_v), .enclk0(1'b1), .enclk1(1'b1));
    Gowin_PLL_Misc  pll_m (.clkin(clk50), .clkout0(clk2), .clkout1(clk_usb), .clkout2(clk2_sd), .clkout3(), .lock(lock_m),
                           .enclk0(1'b1), .enclk1(1'b1), .enclk2(1'b1), .enclk3(1'b1));

    reg [16:0] por = 17'd0;
    reg [1:0]  btn = 2'b11, lk = 2'b00;
    always @(posedge clk50) begin
        btn <= {btn[0], btn_reset_n};
        lk  <= {lk[0], lock_v & lock_m};
        if (!btn[1] || !lk[1]) por <= 17'd0;
        else if (!por[16])     por <= por + 17'd1;
    end
    reg r1 = 1'b1, reset = 1'b1;
    always @(posedge clk) {reset, r1} <= {r1, ~por[16]};

    // ---- the controller, as in top.v ----
    reg         req;
    wire        ready, rvalid;
    wire [22:0] addr;
    wire [31:0] wdata, rdata;
    wire [3:0]  wstrb;
    wire [15:0] dq_out;
    wire [15:0] dq_oen;
    reg  [1:0]  phase;                      // 0, 1: the writes; 2: the reads; 3: wait for the last answers
    sdram32 #(.CLK2_MHZ(SDRAM_MHZ)) chipram (
        .clk(clk), .reset(reset), .clk2(clk2),
        .cr_req(req), .cr_we(~phase[1]), .cr_addr(addr), .cr_wdata(wdata), .cr_wstrb(wstrb),
        .cr_ready(ready), .cr_rvalid(rvalid), .cr_rdata(rdata),
        .sdram_cs_n(sdram_cs_n), .sdram_ras_n(sdram_ras_n), .sdram_cas_n(sdram_cas_n),
        .sdram_we_n(sdram_we_n), .sdram_ba(sdram_ba), .sdram_a(sdram_a), .sdram_dqm(sdram_dqm),
        .sdram_dq_out(dq_out), .sdram_dq_oen(dq_oen), .sdram_dq_in(sdram_dq)
    );
    // the chip's clock: clk2 shifted (the PLL's third output), out through an ODDR; the data pins
    ODDR sdram_clk_out (.Q0(sdram_clk), .Q1(), .D0(1'b1), .D1(1'b0), .TX(1'b0), .CLK(clk2_sd));
    genvar k;
    generate for (k = 0; k < 16; k = k + 1) begin : g_dq assign sdram_dq[k] = dq_oen[k] ? 1'bz : dq_out[k]; end endgenerate

    // ---- the tester ----
    function [31:0] next(input [31:0] v);   // xorshift32
        reg [31:0] t;
        begin t = v ^ (v << 13); t = t ^ (t >> 17); next = t ^ (t << 5); end
    endfunction
    function [31:0] mask(input [3:0] m);
        mask = {{8{m[3]}}, {8{m[2]}}, {8{m[1]}}, {8{m[0]}}};
    endfunction

    reg [15:0]   pass;
    reg [31:0]   seed_a, seed_b;            // where this pass's streams start
    reg [31:0]   w;                         // the word being written (stream A, then B)
    reg [31:0]   ea, eb;                    // the streams again, for the answers
    reg [AW-1:0] n;                         // requests
    reg [AW:0]   got;                       // answers
    wire [AW-1:0] rev;
    generate for (k = 0; k < AW; k = k + 1) begin : g_rev assign rev[k] = n[AW-1-k]; end endgenerate
    reg [AW-1:0] at;                        // the address: n, or n's bits reversed
    assign addr  = {{(23-AW){1'b0}}, at};
    assign wdata = w;
    assign wstrb = phase[0] ? w[11:8] : 4'hF;

    reg         c1_v, c2_v, c3_v;
    reg [31:0]  c1_got, c1_a, c1_b, c2_diff, c3_diff, c2_got, c3_got, one_got, one_exp;
    reg         one;                        // this pass already kept its wrong word
    reg         c3_bad;
    reg [31:0]  bad, bits, bad_pass, last;
    reg [31:0]  clocks;
    reg [15:0]  read_time;
    reg         perfect;

    // one request at a time is prepared (addr, data in flip-flops), then offered until taken
    reg         prep;                       // 1: `at` is being made from n
    always @(posedge clk) begin
        prep <= 1'b0;
        if (prep) begin
            at  <= pass[0] ? rev : n;
            req <= 1'b1;
        end else if (req && ready) begin
            req <= 1'b0;
            w   <= next(w);
            n   <= n + 1'b1;
            if (&n) begin
                phase <= phase + 2'd1;
                if (phase == 2'd0) w <= seed_b;
                if (phase != 2'd2) prep <= 1'b1;
            end else prep <= 1'b1;
        end

        clocks <= (phase[1]) ? clocks + 32'd1 : 32'd0;

        // the answers: compare in steps
        c1_v <= rvalid; c1_got <= rdata; c1_a <= ea; c1_b <= eb;
        if (rvalid) begin ea <= next(ea); eb <= next(eb); got <= got + 1'b1; end
        c2_v <= c1_v;
        c2_diff <= c1_got ^ ((c1_b & mask(c1_b[11:8])) | (c1_a & ~mask(c1_b[11:8])));
        c2_got <= c1_got; c3_got <= c2_got;
        if (c3_v && c3_bad && !one && !pass[0]) begin one <= 1'b1; one_got <= c3_got; one_exp <= c3_got ^ c3_diff; end
        c3_v <= c2_v; c3_bad <= |c2_diff; c3_diff <= c2_diff;
        if (c3_v && c3_bad) begin
            bad <= bad + 32'd1; bad_pass <= bad_pass + 32'd1; bits <= bits | c3_diff; perfect <= 1'b0;
        end

        // all answered: the next pass, from where the streams got to
        if (phase == 2'd3 && got[AW] && !(c1_v | c2_v | c3_v | rvalid)) begin
            pass <= pass + 16'd1; last <= bad_pass; bad_pass <= 32'd0;
            if (!pass[0]) read_time <= clocks[32-1:17] & 16'hFFFF;
            one <= 1'b0;
            phase <= 2'd0; got <= {(AW+1){1'b0}}; n <= {AW{1'b0}};
            seed_a <= ea; seed_b <= eb; w <= ea;
            prep <= 1'b1;
        end
        if (reset) begin
            pass <= 16'd0; phase <= 2'd0; n <= {AW{1'b0}}; got <= {(AW+1){1'b0}};
            seed_a <= 32'h2000_0001; seed_b <= 32'h1BAD_CAFE; w <= 32'h2000_0001;
            ea <= 32'h2000_0001; eb <= 32'h1BAD_CAFE;
            req <= 1'b0; prep <= 1'b1; {c1_v, c2_v, c3_v} <= 3'b000;
            bad <= 32'd0; bits <= 32'd0; bad_pass <= 32'd0; last <= 32'd0; read_time <= 16'd0; perfect <= 1'b1;
            one <= 1'b0; one_got <= 32'd0; one_exp <= 32'd0;
        end
    end

    // ---- the report (clk50; the numbers brought over twice: they change rarely) ----
    reg [25:0]  tick = 26'd0;
    wire        second = (tick == SECOND - 1);
    always @(posedge clk50) tick <= second ? 26'd0 : tick + 26'd1;
    assign led_heartbeat = (tick >= SECOND / 2);
    reg [130:0] s1, s2;
    reg [63:0]  o1, o2;
    always @(posedge clk50) begin
        s1 <= {perfect && pass != 16'd0, lock_v, lock_m, pass, bad, bits, last, read_time}; s2 <= s1;
        o1 <= {one_got, one_exp}; o2 <= o1;
    end
    assign led_ddr3 = ~s2[130];

    function [7:0] hex(input [3:0] v);
        hex = (v < 4'd10) ? 8'h30 + {4'd0, v} : 8'h37 + {4'd0, v};
    endfunction
    function [31:0] h4(input [15:0] v);
        h4 = {hex(v[15:12]), hex(v[11:8]), hex(v[7:4]), hex(v[3:0])};
    endfunction
    localparam integer N = 104;
    wire [8*N-1:0] line = {"Memtest pass=", h4(s2[127:112]), " bad=", h4(s2[111:96]), h4(s2[95:80]),
        " bits=", h4(s2[79:64]), h4(s2[63:48]), " last=", h4(s2[47:32]), h4(s2[31:16]), " read=", h4(s2[15:0]),
        " lock=", 7'h18, s2[129], 7'h18, s2[128],
        " got=", h4(o2[63:48]), h4(o2[47:32]), " exp=", h4(o2[31:16]), h4(o2[15:0]), 8'h0D, 8'h0A};
    reg [8*N-1:0] text = {8*N{1'b0}};
    reg [6:0]     left = 7'd0;
    reg [9:0]     shift = 10'h3FF;
    reg [3:0]     nbits = 4'd0;
    reg [8:0]     baud = 9'd0;
    assign uart_tx = shift[0];
    always @(posedge clk50) begin
        if (second) begin
            text <= line; left <= N[6:0];
        end else if (nbits != 4'd0) begin
            if (baud == 9'd433) begin
                baud <= 9'd0; shift <= {1'b1, shift[9:1]}; nbits <= nbits - 4'd1;
            end else baud <= baud + 9'd1;
        end else if (left != 7'd0) begin
            shift <= {1'b1, text[8*N-1 -: 8], 1'b0}; nbits <= 4'd10; baud <= 9'd0;
            text  <= {text[8*N-9:0], 8'd0};
            left  <= left - 7'd1;
        end
    end
    /* verilator lint_off UNUSEDSIGNAL */
    wire unused = clk_5x ^ clk_usb;
    /* verilator lint_on UNUSEDSIGNAL */
endmodule

`default_nettype wire
