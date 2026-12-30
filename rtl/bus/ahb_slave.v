// ============================================================================
// Mirage 2000 — ahb_slave.v: the CPU's door into our chips
// ============================================================================
// The A25 RISC-V (a hard block inside the FPGA, outside our Verilog) reaches
// our logic through an AHB port: AHB is ARM's on-chip bus, the A25's
// "extended AHB slave" port speaks it (Gowin's AE350 wrapper: EXTS_*). This
// module listens on that port and turns each AHB transfer into ONE request on
// our own, simpler register bus, which every chip of the Mirage 2000 uses:
//
//   AHB (from the CPU)                       our register bus (to the chips)
//   ──────────────────                       ───────────────────────────────
//   HADDR, HTRANS, HWRITE, HSIZE ──▶         req (one clock), addr, we,
//   HWDATA (one clock later)     ──▶         wdata, wstrb (which bytes)
//   HRDATA, HREADYOUT            ◀──         ready (one clock), rdata
//
// An AHB transfer has two phases:
//
//   clock edge:   E0               E1               E2 ...          En
//   address phase ├── HADDR etc. ──┤
//   data phase                     ├── HWDATA ──── (HREADYOUT low: wait) ──┤ done
//
//   At E0 the slave takes the address. From then on it holds HREADYOUT low
//   until its answer is ready; the transfer ends at the first edge where
//   HREADYOUT is high (and a read's HRDATA is taken there). A write's data
//   arrives one clock AFTER its address: that's why the request to the chip is
//   made in the data phase, not at E0.
//
// Simplifications (fine for the A25, which waits for each transfer): one
// transfer at a time; bursts are handled as a series of single transfers;
// the reply is always OKAY (HRESP = 0). Every chip answers with `ready`: a
// chip can take as many clocks as it needs.
//
// Byte lanes: the bus is 32 bits, little-endian. A byte written to an address
// with low bits 2 travels on HWDATA[23:16]; `wstrb` says which lanes count.
// ============================================================================

`default_nettype none

module ahb_slave (
    input  wire        clk,
    input  wire        reset,

    // ---- AHB (from the CPU) ----
    input  wire        hsel,       // this slave is addressed
    input  wire [31:0] haddr,
    /* verilator lint_off UNUSEDSIGNAL */
    input  wire [1:0]  htrans,     // 0 IDLE, 1 BUSY, 2 NONSEQ, 3 SEQ (bit 1: a real transfer;
                                   //  NONSEQ and SEQ are the same to us)
    /* verilator lint_on UNUSEDSIGNAL */
    input  wire        hwrite,
    input  wire [2:0]  hsize,      // 0 byte, 1 halfword, 2 word
    input  wire        hready,     // the bus is ready (a new address phase may start)
    input  wire [31:0] hwdata,
    output reg  [31:0] hrdata,
    output reg         hreadyout,  // 0 = "wait": our answer isn't ready
    output wire        hresp,      // 0 = OKAY

    // ---- our register bus (to the chips) ----
    output reg         req,        // one clock: a request
    output reg  [31:0] addr,       // byte address (bits 1:0 say where inside the word)
    output reg         we,         // 1 = write
    output reg  [31:0] wdata,      // the whole word, bytes in their lanes
    output reg  [3:0]  wstrb,      // which bytes of wdata count (writes)
    input  wire        ready,      // one clock: the chip has finished (rdata valid for reads)
    input  wire [31:0] rdata
);

    assign hresp = 1'b0;

    localparam [1:0] IDLE = 2'd0, DATA = 2'd1, WAIT = 2'd2, TAKE = 2'd3;
    reg [1:0] state;

    // The address phase's signals, copied every clock (no condition: nothing wide hangs off
    // "a transfer starts"), and taken from the copies a clock later (TAKE). (Board prep,
    // Day 5: taken straight at the address phase, under that condition, it was the slowest
    // path at 148.5 MHz. One clock more per transfer; the CPU waits anyway.)
    reg [31:0] haddr_q;
    reg        hwrite_q;
    reg [2:0]  hsize_q;
    always @(posedge clk) begin
        haddr_q  <= haddr;
        hwrite_q <= hwrite;
        hsize_q  <= hsize;
    end

    // Which byte lanes an access of this size at this address uses.
    function [3:0] lanes(input [2:0] size, input [1:0] a);
        case (size)
            3'd0:    lanes = 4'b0001 << a;              // a byte
            3'd1:    lanes = a[1] ? 4'b1100 : 4'b0011;  // a halfword
            default: lanes = 4'b1111;                   // a word
        endcase
    endfunction

    always @(posedge clk) begin
        req <= 1'b0;
        if (reset) begin
            state     <= IDLE;
        end else begin
            case (state)
                IDLE: if (hsel && htrans[1] && hready) begin
                    // E0: the address phase: "wait" at once (the copies above take the address)
                    state <= TAKE;                // (hreadyout: below)
                end
                TAKE: begin
                    addr  <= haddr_q;
                    we    <= hwrite_q;
                    wstrb <= lanes(hsize_q, haddr_q[1:0]);
                    state <= DATA;
                end
                DATA: begin
                    // The data phase's first clock: a write's data is on HWDATA now.
                    // Ask the chip (reads too: one request per transfer).
                    wdata <= hwdata;
                    req   <= 1'b1;
                    state <= WAIT;
                end
                WAIT: if (ready) begin       // until the chip answers
                    hrdata    <= rdata;
                    state     <= IDLE;
                end
            endcase
        end
    end

    // HREADYOUT: high while idle until a transfer starts, and again once the chip answers (the
    // transfer ends at the next edge). On its own, one short expression: the address comes from
    // the far side of the CPU block, late in the clock (board day).
    wire start = hsel && htrans[1] && hready;
    always @(posedge clk)
        hreadyout <= reset || (state == IDLE && !start) || (state == WAIT && ready);

endmodule

`default_nettype wire
