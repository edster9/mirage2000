// ============================================================================
// Mirage 2000 — a queue between two clocks, in block RAM
// ============================================================================
// The same as async_fifo.v (its comments explain the Gray codes), for many wide entries: 128 of
// Bella's 144 bits would be 18,000 flip-flops, or 4 block RAMs.
//
// A block RAM answers a clock after it's asked. So it's always asked for the entry that will be the
// first one AFTER this clock; its answer and "not empty" for that entry arrive together, and the
// reader sees what it sees with the other queue: `rdata` is there whenever `empty` is 0.
// The writer has to look at `wcount` and stop in time: nothing here protects a full queue.
// ============================================================================

`default_nettype none

module async_ram_fifo #(
    parameter integer WIDTH = 144,
    parameter integer ABITS = 7                 // 2^ABITS entries
) (
    input  wire             wclk,
    input  wire             wrst,
    input  wire             wr,
    input  wire [WIDTH-1:0] wdata,
    output reg  [ABITS:0]   wcount,             // entries as the writer sees them (at least)

    input  wire             rclk,
    input  wire             rrst,
    input  wire             rd,
    output reg  [WIDTH-1:0] rdata,
    output reg              empty
);
    reg  [WIDTH-1:0] mem [0:(1 << ABITS) - 1] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [ABITS:0]   wbin, wgray, wgray_pub, rgray_w1, rgray_w2;
    reg  [ABITS:0]   rbin, rgray, wgray_r1, wgray_r2;

    function [ABITS:0] gray2bin(input [ABITS:0] g);
        integer i;
        begin
            gray2bin[ABITS] = g[ABITS];
            for (i = ABITS - 1; i >= 0; i = i - 1) gray2bin[i] = gray2bin[i + 1] ^ g[i];
        end
    endfunction

    // ---- The writer: the entry goes in, and a clock after that the reader is told ----
    reg              wr_i;
    reg  [WIDTH-1:0] wdata_i;
    always @(posedge wclk) if (wr_i) mem[wbin[ABITS-1:0]] <= wdata_i;
    always @(posedge wclk) begin
        wr_i      <= wr && !wrst;
        wdata_i   <= wdata;
        wbin      <= wbin + {{ABITS{1'b0}}, wr_i};
        wgray     <= (wbin >> 1) ^ wbin;
        wgray_pub <= wgray;
        {rgray_w2, rgray_w1} <= {rgray_w1, rgray};
        wcount    <= wbin - gray2bin(rgray_w2);
        if (wrst) begin
            wbin <= 0; wgray <= 0; wgray_pub <= 0; rgray_w1 <= 0; rgray_w2 <= 0; wcount <= 0;
        end
    end

    // ---- The reader ----
    wire [ABITS:0] rbin_n  = rbin + {{ABITS{1'b0}}, (rd & ~empty)};
    wire [ABITS:0] rgray_n = (rbin_n >> 1) ^ rbin_n;
    always @(posedge rclk) rdata <= mem[rbin_n[ABITS-1:0]];
    always @(posedge rclk) begin
        empty <= rgray_n == wgray_r2;
        rbin  <= rbin_n;
        rgray <= rgray_n;
        {wgray_r2, wgray_r1} <= {wgray_r1, wgray_pub};
        if (rrst) begin
            rbin <= 0; rgray <= 0; wgray_r1 <= 0; wgray_r2 <= 0; empty <= 1'b1;
        end
    end
endmodule

`default_nettype wire
