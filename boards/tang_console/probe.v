// ============================================================================
// Mirage 2000 — how far did the board get? (boards/tang_console/probe.v)
// ============================================================================
// Hardware that needs no CPU: while the computer's serial port has been quiet for two
// seconds, a line a second on the same pin (115200 baud):
//   Probe locks=F run=1 ddr3=1 cpu=1 rom=0012 80000048 chips=0003 E8000004
//   locks  the four PLLs: 8 video, 4 CPU, 2 DDR3, 1 SDRAM/USB
//   run    our chips are out of reset      ddr3   its controller says it's ready
//   cpu    the CPU is out of reset
//   rom    transfers on the CPU's boot ROM port, and the last one's address
//   chips  transfers on its port to our chips (EXTS), and the last one's address
// ============================================================================

`default_nettype none

module board_probe (
    input  wire        clk50,
    input  wire [3:0]  locks,
    input  wire        run, ddr3, cpu,
    input  wire        clk,                         // the buses' clock
    input  wire        rom_take, chips_take,        // a transfer's address phase, taken
    input  wire [31:0] rom_addr, chips_addr,
    input  wire        tx_in,                       // the computer's serial output
    output wire        tx_out,
    input  wire        spy_sending, spy_tx,         // the USB recorder prints on the same pin (usb_spy.v) ...
    output wire        idle                         // ... when nobody else does
);
    reg [15:0] rom_n = 16'd0, chips_n = 16'd0;
    reg [31:0] rom_a = 32'd0, chips_a = 32'd0, rom_q, chips_q;
    reg        rom_t = 1'b0, chips_t = 1'b0;
    always @(posedge clk) begin
        rom_t <= rom_take; chips_t <= chips_take; rom_q <= rom_addr; chips_q <= chips_addr;
        if (rom_t)   begin rom_n   <= rom_n + 16'd1;   rom_a   <= rom_q;   end
        if (chips_t) begin chips_n <= chips_n + 16'd1; chips_a <= chips_q; end
    end

    reg [102:0] s1, s2;                             // (as they are: they stand still when it matters)
    always @(posedge clk50) begin
        s1 <= {locks, run, ddr3, cpu, rom_n, rom_a, chips_n, chips_a}; s2 <= s1;
    end

    reg [25:0] tick = 26'd0;
    wire       second = (tick == 26'd49_999_999);
    reg [1:0]  quiet = 2'd0;                        // seconds since the computer last sent
    reg [1:0]  txs = 2'b11;
    always @(posedge clk50) begin
        tick <= second ? 26'd0 : tick + 26'd1;
        txs  <= {txs[0], tx_in};
        if (!txs[1])                       quiet <= 2'd0;
        else if (second && quiet != 2'd3)  quiet <= quiet + 2'd1;
    end

    function [7:0] hex(input [3:0] v);
        hex = (v < 4'd10) ? 8'h30 + {4'd0, v} : 8'h37 + {4'd0, v};
    endfunction
    function [31:0] h4(input [15:0] v);
        h4 = {hex(v[15:12]), hex(v[11:8]), hex(v[7:4]), hex(v[3:0])};
    endfunction
    localparam integer N = 72;
    wire [8*N-1:0] line = {"Probe locks=", hex(s2[102:99]), " run=", hex({3'd0, s2[98]}), " ddr3=", hex({3'd0, s2[97]}),
        " cpu=", hex({3'd0, s2[96]}), " rom=", h4(s2[95:80]), " ", h4(s2[79:64]), h4(s2[63:48]),
        " chips=", h4(s2[47:32]), " ", h4(s2[31:16]), h4(s2[15:0]), 8'h0D, 8'h0A};
    reg [8*N-1:0] text = {8*N{1'b0}};
    reg [6:0]     left = 7'd0;
    reg [9:0]     shift = 10'h3FF;
    reg [3:0]     nbits = 4'd0;
    reg [8:0]     baud = 9'd0;                      // 50 MHz / 434 = 115,207
    always @(posedge clk50) begin
        if (second && quiet == 2'd3 && !spy_sending) begin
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
    assign tx_out = tx_in & shift[0] & spy_tx;      // (all rest at 1)
    assign idle   = quiet == 2'd3 && left == 7'd0 && nbits == 4'd0;
endmodule

`default_nettype wire
