// ============================================================================
// Mirage 2000 — boot_rom.v: where the CPU's first instruction comes from
// ============================================================================
// 16 KB of block RAM, filled when the FPGA is configured (in simulation: when
// the model starts) from a hex file made by `make sw` (sw/boot/). The CPU
// starts here after reset (address 0x8000_0000, ROADMAP "the boot"), through
// the AHB port. 4096 words of 32 bits: the bus reads a whole word; the CPU
// picks the bytes it wants.
//
// One clock to answer, like any block RAM: the address goes in on one edge, the
// word comes out on the next.
// ============================================================================

`default_nettype none

module boot_rom #(
    parameter ROM_FILE = "build/sw/boot.hex",   // one 32-bit word per line (hex)
    parameter integer ADDR_BITS = 12            // 4096 words = 16 KB
) (
    input  wire                 clk,
    input  wire                 req,            // one clock: a request
    input  wire [ADDR_BITS-1:0] word,           // which word
    output reg                  ready,          // one clock: rdata is valid
    output reg  [31:0]          rdata
);

    reg [31:0] mem [0:(1 << ADDR_BITS) - 1];
    initial $readmemh(ROM_FILE, mem);

    always @(posedge clk) begin
        ready <= req;                           // (writes to a ROM are simply ignored)
        rdata <= mem[word];
    end

endmodule

`default_nettype wire
