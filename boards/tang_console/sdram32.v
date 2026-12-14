// ============================================================================
// Mirage 2000 — the chip RAM on the board: Mira's plug to the SDRAM module
// (boards/tang_console/sdram32.v)
// ============================================================================
// Mira (rtl/mira/mira.v) ends at the chip RAM plug: requests of 32-bit words
// (taken when cr_ready), read answers later, in order. On the lab bench a model
// answers it (sim/common/sdram.cpp); on the board, this: the controller of
// Sipeed's Tang SDRAM module (Winbond W9825G6KH: 32 MB, 16 data bits, 4 banks of
// 8,192 rows of 512 words), from the Mirage 64's sdram16.v (proven on the same
// module, at 50 MHz).
//
// Two clocks. The plug's side runs on ours (clk, 148.5 MHz); the controller on
// its own (clk2: 100 MHz to start: the controller's logic reaches ~105 in the build,
// and the true-colour Workbench needs ~100 (make test-iris with M2K_SDRAM_MHZ); Sipeed
// runs this module at up to 133 on the Tang Console; board day measures what works). Between them, two queues
// (async_fifo.v): requests in, answers out, in order.
//
// How SDRAM works (and why "open rows"): to read or write, a bank's ROW must be
// open (ACTIVE); then a READ or WRITE of any word in that row is quick. Opening
// another row first closes the old one (PRECHARGE). So a row stays open after an
// access: the next one is often in the same row (Iris reads lines in order).
// Every 7.8 us all rows close for a REFRESH.
//
// A 32-bit word is two of the chip's 16-bit words, next to each other: one READ
// or WRITE with a BURST of 2. A write's bytes that don't count (cr_wstrb) are
// masked (DQM) on their half.
//   16-bit word address (24 bits) = 2 x the 32-bit word = {row 13, bank 2, column 9}
//
// The timings are in nanoseconds and become clocks here (CLK2_MHZ): change the
// clock in one place. sdram_clk is clk2 INVERTED: the chip reads each command
// half a clock after we change it, and its data comes CAS latency clocks after
// that; we take it CAPTURE clocks after the READ (the Mirage 64 found both on
// its board: both stay parameters, for board day).
//
// To verify on board day: the clock that works over the header, CAPTURE, the CAS
// latency (2 up to 133 MHz on this -6 chip, 3 above).
// ============================================================================

`default_nettype none

module sdram32 #(
    parameter integer CLK2_MHZ   = 100,        // the controller's clock
    parameter integer CL         = 2,          // CAS latency
    parameter integer CAPTURE    = 3,          // clocks from READ to taking the first data
    parameter         INVERT_CLK = 1           // 1: sdram_clk = ~clk2
) (
    input  wire        clk,                    // ours: 148.5 MHz
    input  wire        reset,                  // (on clk)
    input  wire        clk2,                   // the controller's

    // the chip RAM plug (on clk)
    input  wire        cr_req,
    input  wire        cr_we,
    input  wire [22:0] cr_addr,
    input  wire [31:0] cr_wdata,
    input  wire [3:0]  cr_wstrb,
    output reg         cr_ready,
    output reg         cr_rvalid,
    output reg  [31:0] cr_rdata,

    // the SDRAM chip (on clk2)
    output wire        sdram_clk,
    output reg         sdram_cs_n,
    output reg         sdram_ras_n,
    output reg         sdram_cas_n,
    output reg         sdram_we_n,
    output reg  [1:0]  sdram_ba,
    output reg  [12:0] sdram_a,
    output reg  [1:0]  sdram_dqm,
    output reg  [15:0] sdram_dq_out,           // the data pins: top.v makes them one inout
    output reg         sdram_dq_oe,
    input  wire [15:0] sdram_dq_in
);
    // ---- clocks from nanoseconds (rounded up) ----
    localparam integer NS10 = 10000 / CLK2_MHZ;                        // a clock, in tenths of ns
    localparam integer T_RCD = (150 + NS10 - 1) / NS10;                // 15 ns
    localparam integer T_RP  = (150 + NS10 - 1) / NS10;                // 15 ns
    localparam integer T_RAS = (420 + NS10 - 1) / NS10;                // 42 ns
    localparam integer T_RC  = (600 + NS10 - 1) / NS10;                // 60 ns
    localparam integer T_WR  = 3;                                      // 2 clocks after the last data (the burst's 2nd)
    localparam integer T_RFC = (600 + NS10 - 1) / NS10;                // 60 ns
    localparam integer REFRESH_CLOCKS = 78 * CLK2_MHZ / 10 - 20;       // 7.8 us, a little early
    localparam integer INIT_CLOCKS    = 210 * CLK2_MHZ;                // > 200 us at power-up
    localparam integer T_BUS_I = CL + 2;                               // a READ's data off the bus
    localparam [3:0]   TRCD = T_RCD[3:0], TRP = T_RP[3:0], TRAS = T_RAS[3:0], TRC = T_RC[3:0],
                       TWR = T_WR[3:0], TRFC = T_RFC[3:0], T_BUS = T_BUS_I[3:0];

    // ========================================================================
    // Our side (clk): requests into the queue, answers out of it
    // ========================================================================
    // request = {we, wstrb[3:0], addr[22:0], wdata[31:0]}
    localparam integer RQ_W = 60;
    wire [RQ_W-1:0] rq_rdata;
    wire            rq_full, rq_empty, rq_rd;
    wire [4:0]      rq_wcount;
    /* verilator lint_off UNUSEDSIGNAL */
    wire [4:0]      rs_wcount_unused;
    wire            rq_full_unused;
    /* verilator lint_on UNUSEDSIGNAL */
    wire [31:0]     rs_wdata, rs_rdata;
    wire            rs_full, rs_empty, rs_wr;
    wire [4:0]      rs_wcount;

    reg rst2_a, rst2;
    always @(posedge clk2) {rst2, rst2_a} <= {rst2_a, reset};

    // Room for a request: a flip-flop, decided a clock early with room to spare (at most
    // 11 of the 16 entries in use), so a request taken on its say-so always fits. (Board
    // prep, Day 5: "full" worked out on the spot, from the other clock's pointer, was one
    // of the slowest paths at 148.5 MHz.)
    always @(posedge clk) cr_ready <= !reset && rq_wcount <= 5'd11;
    assign rq_full_unused = rq_full;
    always @(posedge clk) begin
        cr_rvalid <= ~rs_empty;
        cr_rdata  <= rs_rdata;
        if (reset) cr_rvalid <= 1'b0;
    end

    async_fifo #(.WIDTH(RQ_W), .ABITS(4)) rq (
        .wclk(clk), .wrst(reset), .wr(cr_req & cr_ready), .wdata({cr_we, cr_wstrb, cr_addr, cr_wdata}),
        .full(rq_full), .wcount(rq_wcount),
        .rclk(clk2), .rrst(rst2), .rd(rq_rd), .rdata(rq_rdata), .empty(rq_empty)
    );
    async_fifo #(.WIDTH(32), .ABITS(4)) rs (
        .wclk(clk2), .wrst(rst2), .wr(rs_wr), .wdata(rs_wdata), .full(rs_full), .wcount(rs_wcount),
        .rclk(clk), .rrst(reset), .rd(~rs_empty), .rdata(rs_rdata), .empty(rs_empty)
    );
    assign rs_wcount_unused = rs_wcount;

    // ========================================================================
    // The controller (clk2)
    // ========================================================================
    assign sdram_clk = INVERT_CLK ? ~clk2 : clk2;

    localparam [3:0] C_NOP = 4'b0111, C_ACTIVE = 4'b0011, C_READ = 4'b0101, C_WRITE = 4'b0100,
                     C_PRECHARGE = 4'b0010, C_REFRESH = 4'b0001, C_MODE = 4'b0000;
    localparam integer CL_I = CL;
    localparam [2:0]  CL3 = CL_I[2:0];
    localparam [12:0] MODE = {3'b000, 1'b0, 2'b00, CL3, 1'b0, 3'b001};   // burst 2, sequential


    initial {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} = 4'b1111;

    // The request being served: taken out of the queue into flip-flops first (the HEAD),
    // so the decisions below start from flip-flops, not from the queue's memory. A burst's
    // second clock has no command anyway: that's when the next head comes in. (Board prep,
    // Day 5: decided straight from the queue, this controller reached 83 of its 133 MHz.)
    reg         h_valid;
    reg         h_we;
    reg  [3:0]  h_strb;
    reg  [31:0] h_wdata;
    reg  [12:0] h_row;
    reg  [1:0]  h_bank;
    reg  [8:0]  h_col;

    // the banks: open?, which row, clocks since ACTIVE / PRECHARGE / the last WRITE
    reg        b_open [0:3];
    reg [12:0] b_row  [0:3];
    reg [3:0]  b_act  [0:3];
    reg [3:0]  b_pre  [0:3];
    reg [3:0]  b_wr   [0:3];
    reg [3:0]  since_rd, since_rf;
    reg        second;                          // the second clock of a burst: no command on it
    reg        wsecond;                         // ... and it's a WRITE's: its other half goes out
    reg [15:0] w_hi;                            // ... its data
    reg [1:0]  w_hi_dqm;

    // reads on their way: stage k = k+1 clocks after the READ; the first half is
    // taken on the CAPTURE-th clock, the second half one clock later
    reg [CAPTURE:0] p_on;
    reg [15:0]      lo;

    wire rs_room = (rs_wcount <= 5'd16 - CAPTURE[4:0] - 5'd3);

    localparam [2:0] S_POWERUP = 3'd0, S_INITREF = 3'd2, S_RUN = 3'd4;
    reg [2:0]  state;
    reg [15:0] wait_n;
    initial begin state = S_POWERUP; wait_n = INIT_CLOCKS[15:0]; end
    reg [3:0]  inits;
    reg [11:0] rf_count;
    reg        rf_due;

    // The answers the decisions need, kept ready in flip-flops, per bank: has each timing
    // passed (made from the timers' NEXT values, so they're exact), and is the bank's open
    // row the head's row? The decisions then pick single bits by bank. (Board prep, Day 5:
    // comparing the timers and the rows through the bank multiplexers was too slow.)
    reg [3:0] ok_rcd, ok_ras, ok_rc, ok_rp, ok_wr;   // tRCD, tRAS, tRC (from ACTIVE), tRP, tWR
    reg [3:0] rm;                                    // the bank's row == the head's row
    reg       ok_rfc, ok_bus;                        // tRFC since the last REFRESH; the bus free of a READ

    wire any_open     = b_open[0] | b_open[1] | b_open[2] | b_open[3];
    wire all_closable = &ok_ras && &ok_wr;
    wire all_rested   = &ok_rp;
    wire hit          = b_open[h_bank] && rm[h_bank];

    wire run      = (state == S_RUN) && !second;
    wire do_rfpre = run && rf_due && any_open && all_closable;
    wire do_rf    = run && rf_due && !any_open && all_rested && ok_rfc;
    wire go       = run && !rf_due && h_valid && ok_rfc;
    wire do_write = go && hit && h_we && ok_rcd[h_bank] && ok_bus;
    wire do_read  = go && hit && !h_we && ok_rcd[h_bank] && rs_room;
    wire do_pre   = go && !hit && b_open[h_bank] && ok_ras[h_bank] && ok_wr[h_bank];
    wire do_act   = go && !b_open[h_bank] && ok_rp[h_bank] && ok_rc[h_bank];
    assign rq_rd  = ~rq_empty & ~h_valid;                      // an empty head: fill it

    // the answer: the two halves, CAPTURE and CAPTURE+1 clocks after the READ
    wire [15:0] dq_in = sdram_dq_in;
    assign rs_wr    = p_on[CAPTURE];
    assign rs_wdata = {dq_in, lo};

    integer i;
    function [3:0] sat(input [3:0] v);
        sat = (v == 4'd15) ? 4'd15 : v + 4'd1;
    endfunction

    always @(posedge clk2) begin
        {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_NOP;
        sdram_dq_oe  <= 1'b0;
        sdram_dqm <= 2'b00;
        second    <= 1'b0;
        wsecond   <= 1'b0;
        for (i = 0; i < 4; i = i + 1) begin
            b_act[i] <= sat(b_act[i]);
            b_pre[i] <= sat(b_pre[i]);
            b_wr[i]  <= sat(b_wr[i]);
            ok_rcd[i] <= b_act[i] >= TRCD - 4'd1;      // (a command below may clear them)
            ok_ras[i] <= b_act[i] >= TRAS - 4'd1;
            ok_rc[i]  <= b_act[i] >= TRC - 4'd1;
            ok_rp[i]  <= b_pre[i] >= TRP - 4'd1;
            ok_wr[i]  <= b_wr[i] >= TWR - 4'd1;
        end
        since_rd <= sat(since_rd);
        since_rf <= sat(since_rf);
        ok_bus   <= since_rd >= T_BUS - 4'd1;
        ok_rfc   <= since_rf >= TRFC - 4'd1;
        p_on     <= {p_on[CAPTURE-1:0], 1'b0};
        if (p_on[CAPTURE-1]) lo <= dq_in;                     // the first half

        if (rf_count == REFRESH_CLOCKS[11:0] - 12'd1) begin
            rf_count <= 12'd0;
            rf_due   <= 1'b1;
        end else begin
            rf_count <= rf_count + 12'd1;
        end

        if (wsecond) begin                                   // a WRITE's second half (never a READ's:
                                                             //  the chip drives the lines then)
            sdram_dq_out <= w_hi;
            sdram_dq_oe  <= 1'b1;
            sdram_dqm <= w_hi_dqm;
        end

        if (rq_rd) begin                                     // the head, from the queue
            h_valid <= 1'b1;
            h_we    <= rq_rdata[59];
            h_strb  <= rq_rdata[58:55];
            h_wdata <= rq_rdata[31:0];
            h_row   <= rq_rdata[54:42];
            h_bank  <= rq_rdata[41:40];
            h_col   <= {rq_rdata[39:32], 1'b0};
            for (i = 0; i < 4; i = i + 1) rm[i] <= (b_row[i] == rq_rdata[54:42]);
        end
        if (do_write | do_read) h_valid <= 1'b0;            // served

        if (wait_n != 16'd0) begin
            wait_n <= wait_n - 16'd1;
        end else case (state)
            // ---- Power-up: wait, precharge all, 8 refreshes, the mode register ----
            S_POWERUP: begin
                {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_PRECHARGE;
                sdram_a[10] <= 1'b1;
                wait_n <= {12'd0, TRP};
                inits  <= 4'd8;
                state  <= S_INITREF;
            end
            S_INITREF: begin
                if (inits == 4'd0) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_MODE;
                    sdram_ba <= 2'd0;
                    sdram_a  <= MODE;
                    wait_n   <= 16'd3;
                    state    <= S_RUN;
                end else begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_REFRESH;
                    inits  <= inits - 4'd1;
                    wait_n <= {12'd0, TRFC};
                end
                since_rf <= 4'd15;
                rf_due   <= 1'b0;
            end

            // ---- Running ------------------------------------------------------------
            default: begin
                if (do_rfpre) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_PRECHARGE;
                    sdram_a[10] <= 1'b1;                          // all banks
                    for (i = 0; i < 4; i = i + 1) begin
                        if (b_open[i]) begin b_pre[i] <= 4'd0; ok_rp[i] <= 1'b0; end
                        b_open[i] <= 1'b0;
                    end
                end else if (do_rf) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_REFRESH;
                    rf_due   <= 1'b0;
                    since_rf <= 4'd0;
                    ok_rfc   <= 1'b0;
                end else if (do_write) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_WRITE;
                    sdram_ba  <= h_bank;
                    sdram_a   <= {4'b0000, h_col};                // A10 = 0: the row stays open
                    sdram_dq_out <= h_wdata[15:0];
                    sdram_dq_oe  <= 1'b1;
                    sdram_dqm <= ~h_strb[1:0];                    // the bytes that don't count
                    w_hi      <= h_wdata[31:16];
                    w_hi_dqm  <= ~h_strb[3:2];
                    second    <= 1'b1;
                    wsecond   <= 1'b1;
                    b_wr[h_bank] <= 4'd0;
                    ok_wr[h_bank] <= 1'b0;
                end else if (do_read) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_READ;
                    sdram_ba <= h_bank;
                    sdram_a  <= {4'b0000, h_col};
                    since_rd <= 4'd0;
                    ok_bus   <= 1'b0;
                    p_on[0]  <= 1'b1;
                    second   <= 1'b1;                             // (the burst's second clock: no command)
                end else if (do_pre) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_PRECHARGE;
                    sdram_ba    <= h_bank;
                    sdram_a[10] <= 1'b0;                          // this bank only
                    b_open[h_bank] <= 1'b0;
                    b_pre[h_bank]  <= 4'd0;
                    ok_rp[h_bank]  <= 1'b0;
                end else if (do_act) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_ACTIVE;
                    sdram_ba <= h_bank;
                    sdram_a  <= h_row;
                    b_open[h_bank] <= 1'b1;
                    b_row[h_bank]  <= h_row;
                    b_act[h_bank]  <= 4'd0;
                    ok_rcd[h_bank] <= 1'b0;
                    ok_ras[h_bank] <= 1'b0;
                    ok_rc[h_bank]  <= 1'b0;
                    rm[h_bank]     <= 1'b1;               // it's the head's row now
                end
            end
        endcase

        if (rst2) begin
            {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_NOP;
            state    <= S_POWERUP;
            wait_n   <= INIT_CLOCKS[15:0];
            rf_count <= 12'd0;
            rf_due   <= 1'b0;
            sdram_dq_oe  <= 1'b0;
            second   <= 1'b0;
            wsecond  <= 1'b0;
            h_valid  <= 1'b0;
            since_rd <= 4'd15;
            since_rf <= 4'd15;
            p_on     <= 0;
            ok_bus   <= 1'b1;
            ok_rfc   <= 1'b1;
            for (i = 0; i < 4; i = i + 1) begin
                b_open[i] <= 1'b0;
                b_act[i]  <= 4'd15;
                b_pre[i]  <= 4'd15;
                b_wr[i]   <= 4'd15;
                ok_rcd[i] <= 1'b1; ok_ras[i] <= 1'b1; ok_rc[i] <= 1'b1; ok_rp[i] <= 1'b1; ok_wr[i] <= 1'b1;
                rm[i]     <= 1'b0;
            end
        end
    end

    /* verilator lint_off UNUSEDSIGNAL */
    wire unused = rs_full;
    /* verilator lint_on UNUSEDSIGNAL */
endmodule

`default_nettype wire
