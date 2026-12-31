// ============================================================================
// Mirage 2000 — sysctl.v: the system controller
// ============================================================================
// The machine's identity card and its small switches and lights, at
// 0xEF00_0000 (sw/include/mirage2000.h). Every register is readable (the rule
// from Day 1: the OS can always see, save and restore a chip's state).
//
//   +0x00  ID        read:  0x4D32_4B30  ("M2K0": the Mirage 2000, version 0)
//   +0x04  BUILD     read:  what built this machine: 0 = the lab bench (simulator),
//                           1 = the board (Gowin's tools)
//   +0x08  CLOCK     read:  the master clock in Hz (148,500,000)
//   +0x0C  SWITCHES  read:  the 3 board switches (bits 2..0)
//   +0x10  LEDS      read/write: the 8 LEDs (bits 7..0)
//   +0x14  SCRATCH   read/write: 32 bits of nothing in particular, for testing
//                           the bus: byte and halfword writes change only
//                           their own bytes
//   other offsets: read 0, writes ignored
// ============================================================================

`default_nettype none

module sysctl #(
    parameter integer CLK_HZ = 148_500_000,
    parameter [31:0]  BUILD  = 32'd0
) (
    input  wire        clk,
    input  wire        reset,
    // register bus
    input  wire        req,
    input  wire [7:2]  reg_sel,    // which register (word address inside the chip)
    input  wire        we,
    input  wire [31:0] wdata,
    input  wire [3:0]  wstrb,
    output reg         ready,
    output reg  [31:0] rdata,
    // pins
    input  wire [2:0]  sw,
    output reg  [7:0]  leds
);

    localparam [31:0] ID = 32'h4D32_4B30;    // "M2K0"
    localparam [31:0] CLOCK = CLK_HZ;
    reg [31:0] scratch;

    // Write only the bytes whose strobe is set.
    function [31:0] merge(input [31:0] old, input [31:0] nu, input [3:0] strb);
        merge = {strb[3] ? nu[31:24] : old[31:24], strb[2] ? nu[23:16] : old[23:16],
                 strb[1] ? nu[15:8]  : old[15:8],  strb[0] ? nu[7:0]   : old[7:0]};
    endfunction

    // The CPU's writes, held a clock in flip-flops (as in spi.v: decided on the spot, too slow)
    reg        wr_leds, wr_scratch;
    reg [31:0] wd;
    reg [3:0]  ws;
    always @(posedge clk) begin
        wr_leds    <= req && we && reg_sel == 6'h04 && wstrb[0];
        wr_scratch <= req && we && reg_sel == 6'h05;
        wd         <= wdata;
        ws         <= wstrb;
    end

    always @(posedge clk) begin
        ready <= req;
        if (reset) begin
            leds    <= 8'd0;
            scratch <= 32'd0;
        end else begin
            if (wr_leds)    leds    <= wd[7:0];
            if (wr_scratch) scratch <= merge(scratch, wd, ws);
        end
        if (req) begin
            case (reg_sel)
                6'h00:   rdata <= ID;
                6'h01:   rdata <= BUILD;
                6'h02:   rdata <= CLOCK;
                6'h03:   rdata <= {29'd0, sw};
                6'h04:   rdata <= {24'd0, leds};
                6'h05:   rdata <= scratch;
                default: rdata <= 32'd0;
            endcase
        end
    end

endmodule

`default_nettype wire
