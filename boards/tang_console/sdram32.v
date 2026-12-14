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
// its own (clk2: 133 MHz to start, Sipeed's figure for this module on the Tang
// Console; board day measures what works). Between them, two queues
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
    parameter integer CLK2_MHZ   = 133,        // the controller's clock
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
    output wire        cr_ready,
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
    /* verilator lint_off UNUSEDSIGNAL */
    wire [4:0]      rq_wcount, rs_wcount_unused;
    /* verilator lint_on UNUSEDSIGNAL */
    wire [31:0]     rs_wdata, rs_rdata;
    wire            rs_full, rs_empty, rs_wr;
    wire [4:0]      rs_wcount;

    reg rst2_a, rst2;
    always @(posedge clk2) {rst2, rst2_a} <= {rst2_a, reset};

    assign cr_ready = ~rq_full;
    always @(posedge clk) begin
        cr_rvalid <= ~rs_empty;
        cr_rdata  <= rs_rdata;
        if (reset) cr_rvalid <= 1'b0;
    end

    async_fifo #(.WIDTH(RQ_W), .ABITS(4)) rq (
        .wclk(clk), .wrst(reset), .wr(cr_req & ~rq_full), .wdata({cr_we, cr_wstrb, cr_addr, cr_wdata}),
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

    // the request at the front of the queue
    wire        h_valid = ~rq_empty;
    wire        h_we    = rq_rdata[59];
    wire [3:0]  h_strb  = rq_rdata[58:55];
    wire [22:0] h_word  = rq_rdata[54:32];
    wire [31:0] h_wdata = rq_rdata[31:0];
    wire [12:0] h_row   = h_word[22:10];
    wire [1:0]  h_bank  = h_word[9:8];
    wire [8:0]  h_col   = {h_word[7:0], 1'b0};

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

    wire any_open     = b_open[0] | b_open[1] | b_open[2] | b_open[3];
    wire all_closable = (b_act[0] >= TRAS) && (b_act[1] >= TRAS) && (b_act[2] >= TRAS) && (b_act[3] >= TRAS) &&
                        (b_wr[0] >= TWR) && (b_wr[1] >= TWR) && (b_wr[2] >= TWR) && (b_wr[3] >= TWR);
    wire all_rested   = (b_pre[0] >= TRP) && (b_pre[1] >= TRP) && (b_pre[2] >= TRP) && (b_pre[3] >= TRP);
    wire hit          = b_open[h_bank] && (b_row[h_bank] == h_row);

    wire run      = (state == S_RUN) && !second;
    wire do_rfpre = run && rf_due && any_open && all_closable;
    wire do_rf    = run && rf_due && !any_open && all_rested && (since_rf >= TRFC);
    wire go       = run && !rf_due && h_valid && (since_rf >= TRFC);
    wire do_write = go && hit && h_we && (b_act[h_bank] >= TRCD) && (since_rd >= T_BUS);
    wire do_read  = go && hit && !h_we && (b_act[h_bank] >= TRCD) && rs_room;
    wire do_pre   = go && !hit && b_open[h_bank] && (b_act[h_bank] >= TRAS) && (b_wr[h_bank] >= TWR);
    wire do_act   = go && !b_open[h_bank] && (b_pre[h_bank] >= TRP) && (b_act[h_bank] >= TRC);
    assign rq_rd  = do_write | do_read;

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
        end
        since_rd <= sat(since_rd);
        since_rf <= sat(since_rf);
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
                        if (b_open[i]) b_pre[i] <= 4'd0;
                        b_open[i] <= 1'b0;
                    end
                end else if (do_rf) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_REFRESH;
                    rf_due   <= 1'b0;
                    since_rf <= 4'd0;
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
                end else if (do_read) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_READ;
                    sdram_ba <= h_bank;
                    sdram_a  <= {4'b0000, h_col};
                    since_rd <= 4'd0;
                    p_on[0]  <= 1'b1;
                    second   <= 1'b1;                             // (the burst's second clock: no command)
                end else if (do_pre) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_PRECHARGE;
                    sdram_ba    <= h_bank;
                    sdram_a[10] <= 1'b0;                          // this bank only
                    b_open[h_bank] <= 1'b0;
                    b_pre[h_bank]  <= 4'd0;
                end else if (do_act) begin
                    {sdram_cs_n, sdram_ras_n, sdram_cas_n, sdram_we_n} <= C_ACTIVE;
                    sdram_ba <= h_bank;
                    sdram_a  <= h_row;
                    b_open[h_bank] <= 1'b1;
                    b_row[h_bank]  <= h_row;
                    b_act[h_bank]  <= 4'd0;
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
            since_rd <= 4'd15;
            since_rf <= 4'd15;
            p_on     <= 0;
            for (i = 0; i < 4; i = i + 1) begin
                b_open[i] <= 1'b0;
                b_act[i]  <= 4'd15;
                b_pre[i]  <= 4'd15;
                b_wr[i]   <= 4'd15;
            end
        end
    end

    /* verilator lint_off UNUSEDSIGNAL */
    wire unused = rs_full;
    /* verilator lint_on UNUSEDSIGNAL */
endmodule

`default_nettype wire
