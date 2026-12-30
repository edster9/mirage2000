// ============================================================================
// Mirage 2000 — spi.v: an SPI controller (the flash, the SD card)
// ============================================================================
// SPI ("Serial Peripheral Interface") is four wires: the controller drives a
// clock (SCK) and a data line out (MOSI, "master out, slave in"), the device
// answers on MISO, and CS ("chip select", active low) says "I'm talking to
// you". Every clock pulse moves one bit each way at once: 8 pulses swap a
// byte. Flash chips and SD cards both speak it, so the Mirage 2000 has two of
// these controllers: one for the flash (0xEF02_0000), one for the SD card
// (0xEF03_0000). The Mirage 64's spi.v, on the 32-bit register bus.
//
//   +0x00 DATA     write: send this byte (bits 7..0), receiving one at the
//                         same time (ignored while a transfer is running)
//                  read:  bit 31 = BUSY (a transfer is running), bits 7..0 =
//                         the byte received by the last transfer. One read
//                         both waits and fetches: loop while bit 31 is set.
//   +0x04 CTRL     write: bit 0 = CS (1 = select the device: cs_n goes low)
//                  read:  bit 0 = CS, bit 1 = PRESENT (the socket's card-detect
//                         switch: 1 = a card is in; the flash is always there)
//   +0x08 DIVIDER  read/write: SCK = master clock / (2 x (DIVIDER + 1)).
//                  At 148.5 MHz: 185 = 399 kHz (an SD card starts at <= 400
//                  kHz: the reset value), 2 = 24.75 MHz (SD cards' top speed
//                  in SPI mode), 1 = 37.1 MHz (the flash's READ command)
//
// SPI mode 0: SCK rests low; MOSI is set up before each rising edge; MISO is
// sampled on the rising edge; MOSI moves to the next bit on the falling edge.
// ============================================================================

`default_nettype none

module spi #(
    parameter [7:0] RESET_DIV = 8'd185          // the slow clock, safe for any device
) (
    input  wire        clk,
    input  wire        reset,
    // register bus
    input  wire        req,
    input  wire [3:2]  reg_sel,
    input  wire        we,
    input  wire [31:0] wdata,
    input  wire [3:0]  wstrb,
    output reg         ready,
    output reg  [31:0] rdata,
    // pins
    output wire        cs_n,
    output reg         sck,
    output wire        mosi,
    input  wire        miso,
    input  wire        present_n                // card detect: 0 = something is in the socket
);

    reg       cs, busy;
    reg [7:0] tx, rx;             // shift registers: out (MSB first) and in
    reg [2:0] bits;               // bits done in this byte
    reg [7:0] div, count;         // half an SCK period = div + 1 master clocks (counted down)
    reg       count_0;            // count is 0: a flip-flop (board day: compared on the spot, too slow)

    assign cs_n = ~cs;
    assign mosi = tx[7];

    /* verilator lint_off UNUSEDSIGNAL */
    wire [23:0] unused_wdata = wdata[31:8];     // (every register is 8 bits or less)
    wire [2:0]  unused_wstrb = wstrb[3:1];
    /* verilator lint_on UNUSEDSIGNAL */

    // The CPU's write, held a clock in flip-flops before it does anything (board day 2: which
    // register, and "not busy", decided on the spot, were too slow at 148.75 MHz). The CPU's
    // next access is several clocks away: it never sees the difference.
    reg       wr_data, wr_ctrl, wr_div;
    reg [7:0] wd;
    always @(posedge clk) begin
        wr_data <= req && we && wstrb[0] && reg_sel == 2'd0 && !reset;
        wr_ctrl <= req && we && wstrb[0] && reg_sel == 2'd1 && !reset;
        wr_div  <= req && we && wstrb[0] && reg_sel == 2'd2 && !reset;
        wd      <= wdata[7:0];
    end

    always @(posedge clk) begin
        ready <= req;
        if (reset) begin
            cs    <= 1'b0;
            busy  <= 1'b0;
            sck   <= 1'b0;
            tx    <= 8'hFF;
            div   <= RESET_DIV;
            count <= 8'd0;
        end else if (busy) begin
            if (!count_0) begin
                count   <= count - 8'd1;
                count_0 <= (count == 8'd1);
            end else begin
                count   <= div;
                count_0 <= (div == 8'd0);
                if (!sck) begin                           // rising edge: sample MISO
                    sck <= 1'b1;
                    rx  <= {rx[6:0], miso};
                end else begin                            // falling edge: next bit out
                    sck  <= 1'b0;
                    tx   <= {tx[6:0], 1'b1};
                    bits <= bits + 3'd1;
                    if (bits == 3'd7) busy <= 1'b0;
                end
            end
        end else if (wr_data) begin                       // DATA: start a transfer
            tx      <= wd;
            busy    <= 1'b1;
            bits    <= 3'd0;
            count   <= div;
            count_0 <= (div == 8'd0);
        end
        if (!reset) begin
            if (wr_ctrl) cs  <= wd[0];
            if (wr_div)  div <= wd;
        end
        if (req) begin
            case (reg_sel)
                2'd0:    rdata <= {busy, 23'd0, rx};
                2'd1:    rdata <= {30'd0, ~present_n, cs};
                2'd2:    rdata <= {24'd0, div};
                default: rdata <= 32'd0;
            endcase
        end
    end

endmodule

`default_nettype wire
