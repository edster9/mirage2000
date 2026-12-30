// ============================================================================
// Mirage 2000 — a queue between two clocks (boards/tang_console/async_fifo.v)
// (From the Mirage 64, boards/primer25k/async_fifo.v, where it ran on the real board.)
// ============================================================================
// Our chips run at 148.5 MHz, the SDRAM controller on its own clock. Requests go
// one way and answers the other through queues like this one: the writer puts
// entries in on its clock, the reader takes them out on its own.
//
// The two sides never look at each other's counters directly: a counter that
// changes on one clock, read on another, could be caught halfway through a
// change. So each position is passed across in GRAY CODE (from one value to the
// next, only one bit changes: a half-seen change is either the old or the new
// value, never garbage), through two flip-flops (to let a bit that was caught
// changing settle). The textbook design (Clifford Cummings, 2002).
//
//   writer: wr (put wdata in), full (no room: don't)
//   reader: rdata is the oldest entry while empty = 0; rd takes it out
// The entries are flip-flops (the board builds use no LUT RAM).
// ============================================================================

`default_nettype none

module async_fifo #(
    parameter integer WIDTH = 8,
    parameter integer ABITS = 4                // 2^ABITS entries
) (
    input  wire             wclk,
    input  wire             wrst,
    input  wire             wr,
    input  wire [WIDTH-1:0] wdata,
    output wire             full,
    output reg  [ABITS:0]   wcount,            // entries as the writer sees them (at least)

    input  wire             rclk,
    input  wire             rrst,
    input  wire             rd,
    output wire [WIDTH-1:0] rdata,
    output wire             empty
);
    // (flip-flops: this FPGA has no small RAMs of the kind that's read without a clock)
    (* syn_ramstyle = "registers" *) reg [WIDTH-1:0] mem [0:(1 << ABITS) - 1];

    // binary counters (one bit more than the address: full vs empty) and their Gray codes
    reg  [ABITS:0] wbin, wgray, rbin, rgray;
    reg  [ABITS:0] rgray_w1, rgray_w2;          // the reader's position, on the writer's clock
    reg  [ABITS:0] wgray_r1, wgray_r2;          // the writer's position, on the reader's clock

    function [ABITS:0] gray2bin(input [ABITS:0] g);
        integer i;
        begin
            gray2bin[ABITS] = g[ABITS];
            for (i = ABITS - 1; i >= 0; i = i - 1) gray2bin[i] = gray2bin[i + 1] ^ g[i];
        end
    endfunction

    // ---- The writer -----------------------------------------------------------
    // What comes in waits a clock in flip-flops of its own: the writers' decision to send comes late in
    // theirs. (Board day 2: this left no room for anything else to grow.)
    reg             wr_i;
    reg [WIDTH-1:0] wdata_i;
    always @(posedge wclk) begin wr_i <= wr && !wrst; wdata_i <= wdata; end
    wire [ABITS:0] wbin_n  = wbin + {{ABITS{1'b0}}, (wr_i & ~full)};
    wire [ABITS:0] wgray_n = (wbin_n >> 1) ^ wbin_n;
    // The memory is written a clock after the decision (its place and data in flip-flops
    // meanwhile), and the reader is told of the entry (wgray_pub) only once it's there.
    // (Board prep, Day 5: the decision and the write in one clock were too slow at 148.5 MHz.)
    // Which entry: one flip-flop per entry (board day 2: a 4-bit number decoded in the write's own
    // clock was too slow).
    localparam integer ENTRIES = 1 << ABITS;
    reg [ENTRIES-1:0] wr_q;
    integer          e;
    reg [WIDTH-1:0]  wd_q;
    reg [ABITS:0]    wgray_pub;
    // "full" and "empty" are flip-flops, made from the NEXT positions at each edge (Cummings'
    // own form; the Mirage 2000's board prep, Day 5: worked out on the spot, they sat in front of
    // every entry's write enable, too slow at 148.5 MHz)
    reg full_r, empty_r;
    assign full = full_r;
    always @(posedge wclk) begin
        // (from the position as it IS: "full" comes a clock late, so writers keep a margin, as the
        //  Mirage 2000's two do: Mira's plug stops at 10 of 16, the answers well short of full)
        full_r <= (wgray == {~rgray_w2[ABITS:ABITS-1], rgray_w2[ABITS-2:0]});
        for (e = 0; e < ENTRIES; e = e + 1) begin
            wr_q[e] <= wr_i && !full && wbin[ABITS-1:0] == e[ABITS-1:0];
            if (wr_q[e]) mem[e] <= wd_q;
        end
        wd_q <= wdata_i;
        wgray_pub <= wgray;
        wbin  <= wbin_n;
        wgray <= wgray_n;
        {rgray_w2, rgray_w1} <= {rgray_w1, rgray};
        wcount <= wbin_n - gray2bin(rgray_w2);
        if (wrst) begin
            wbin <= 0; wgray <= 0; rgray_w1 <= 0; rgray_w2 <= 0; wcount <= 0; full_r <= 1'b0;
            wr_q <= {ENTRIES{1'b0}}; wgray_pub <= 0;
        end
    end

    // ---- The reader -----------------------------------------------------------
    wire [ABITS:0] rbin_n  = rbin + {{ABITS{1'b0}}, (rd & ~empty)};
    wire [ABITS:0] rgray_n = (rbin_n >> 1) ^ rbin_n;
    assign empty = empty_r;
    assign rdata = mem[rbin[ABITS-1:0]];
    always @(posedge rclk) begin
        empty_r <= (rgray_n == wgray_r2);                                       // (likewise)
        rbin  <= rbin_n;
        rgray <= rgray_n;
        {wgray_r2, wgray_r1} <= {wgray_r1, wgray_pub};
        if (rrst) begin
            rbin <= 0; rgray <= 0; wgray_r1 <= 0; wgray_r2 <= 0; empty_r <= 1'b1;
        end
    end
endmodule

`default_nettype wire
