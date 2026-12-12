// ============================================================================
// Mirage 2000 — chip_ram.v: the chip RAM (512 KB of block RAM, for now)
// ============================================================================
// "Chip RAM" is the Amiga's name for the memory the custom chips can reach:
// screens, sounds, sprites live there. The Mirage 2000's chip RAM will be the
// SDRAM module(s) behind Mira (ROADMAP: the memory decision). Until Mira and
// its SDRAM controller are built, this stands in: 512 KB of the FPGA's block
// RAM (as much chip RAM as an Amiga 500 had), at 0x9000_0000 for the CPU.
//
// Two ports, as two customers use it at once:
//   A  the register bus (the CPU, through the AHB port): read and write, with
//      byte strobes; `ready` one clock after `req`
//   B  a memory STREAM for the chips (Iris now): ask for a word, the answer
//      comes later (here: one clock), in order. Iris is built to wait for
//      the answer however long it takes, so SDRAM's longer waits change nothing
//      for it: the rule from the memory decision.
// The four byte lanes are separate memories, so a byte write is one write.
// ============================================================================

`default_nettype none

module chip_ram #(
    parameter integer AW = 17                   // word address bits: 2^17 words = 512 KB
) (
    input  wire          clk,
    // port A: the register bus
    input  wire          req,
    input  wire [AW-1:0] a_word,
    input  wire          we,
    input  wire [31:0]   wdata,
    input  wire [3:0]    wstrb,
    output reg           ready,
    output reg  [31:0]   rdata,
    // port B: the chips' read stream
    input  wire          b_req,
    input  wire [AW-1:0] b_word,
    output reg           b_valid,
    output reg  [31:0]   b_data
);

    reg [7:0] lane0 [0:(1<<AW)-1];
    reg [7:0] lane1 [0:(1<<AW)-1];
    reg [7:0] lane2 [0:(1<<AW)-1];
    reg [7:0] lane3 [0:(1<<AW)-1];

    always @(posedge clk) begin
        ready <= req;
        if (req && we) begin
            if (wstrb[0]) lane0[a_word] <= wdata[7:0];
            if (wstrb[1]) lane1[a_word] <= wdata[15:8];
            if (wstrb[2]) lane2[a_word] <= wdata[23:16];
            if (wstrb[3]) lane3[a_word] <= wdata[31:24];
        end
        if (req) rdata <= {lane3[a_word], lane2[a_word], lane1[a_word], lane0[a_word]};
    end

    always @(posedge clk) begin
        b_valid <= b_req;
        if (b_req) b_data <= {lane3[b_word], lane2[b_word], lane1[b_word], lane0[b_word]};
    end

endmodule

`default_nettype wire
