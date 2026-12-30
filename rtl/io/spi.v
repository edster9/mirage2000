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
//   +0x0C STREAM   the BLOCK COLLECTOR (BLOCKS = 1: the SD card's controller), see below.
//                  write: bit 0 = RUN (0: stop, and forget what's been collected)
//                  read:  bit 0 = RUN, bit 1 = ERROR (it stopped: an error token or a wrong
//                         checksum), bits 6:4 = whole blocks waiting (0 to 4)
//   +0x10 WORD     read:  the next 4 bytes of those blocks (the first in bits 7..0)
//
// The block collector. Byte by byte, the CPU spends all of its time asking "is it here yet?"
// (measured on board day 2: 83 % of AROS's start-up). An SD card can send many blocks after
// one command (CMD18), each as: $FF while it looks for it, $FE ("here it comes"), 512 bytes,
// a 16-bit checksum. With RUN on, this does all of that by itself: it keeps the clock going,
// waits for $FE, stores the 512 bytes, checks the sum, and waits (the clock stopped, which
// cards don't mind) when 4 blocks haven't been fetched yet. A block counts as "waiting" only
// once its checksum was right. (The CPU mustn't touch DATA while RUN is on.)
//
// SPI mode 0: SCK rests low; MOSI is set up before each rising edge; MISO is
// sampled on the rising edge; MOSI moves to the next bit on the falling edge.
// ============================================================================

`default_nettype none

module spi #(
    parameter [7:0] RESET_DIV = 8'd185,         // the slow clock, safe for any device
    parameter       BLOCKS    = 0               // 1: with the block collector
) (
    input  wire        clk,
    input  wire        reset,
    // register bus
    input  wire        req,
    input  wire [4:2]  reg_sel,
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
    reg       wr_data, wr_ctrl, wr_div, wr_stream;
    reg [7:0] wd;
    always @(posedge clk) begin
        wr_data <= req && we && wstrb[0] && reg_sel == 3'd0 && !reset;
        wr_ctrl <= req && we && wstrb[0] && reg_sel == 3'd1 && !reset;
        wr_div  <= req && we && wstrb[0] && reg_sel == 3'd2 && !reset;
        wr_stream <= req && we && wstrb[0] && reg_sel == 3'd3 && !reset;
        wd      <= wdata[7:0];
    end

    // The block collector's wires
    wire        go;                             // it wants another byte
    wire        run, err;
    wire [2:0]  waiting;
    wire [31:0] word;
    reg         bit_in, byte_in;                // one clock: a bit is in rx[0]; a whole byte is in rx

    always @(posedge clk) begin
        ready <= req;
        bit_in  <= 1'b0;
        byte_in <= 1'b0;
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
                    bit_in <= 1'b1;
                end else begin                            // falling edge: next bit out
                    sck  <= 1'b0;
                    tx   <= {tx[6:0], 1'b1};
                    bits <= bits + 3'd1;
                    if (bits == 3'd7) begin
                        busy    <= 1'b0;
                        byte_in <= 1'b1;
                    end
                end
            end
        end else if (wr_data || go) begin                 // DATA (or the collector): start a transfer
            tx      <= go ? 8'hFF : wd;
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
                3'd0:    rdata <= {busy, 23'd0, rx};
                3'd1:    rdata <= {30'd0, ~present_n, cs};
                3'd2:    rdata <= {24'd0, div};
                3'd3:    rdata <= {25'd0, waiting, 2'd0, err, run};
                3'd4:    rdata <= word;
                default: rdata <= 32'd0;
            endcase
        end
    end

    // ---- The block collector ---------------------------------------------------------------
    generate if (BLOCKS != 0) begin : collector
        localparam [1:0] TOKEN = 2'd0, DATA = 2'd1, SUM = 2'd2;
        reg [31:0] mem [0:511] /* synthesis syn_ramstyle = "block_ram" */;    // 4 blocks
        reg [31:0] q;
        reg        on, bad, room;
        reg [1:0]  st;
        reg [8:0]  n;                           // bytes of the data (or the sum) done
        reg [8:0]  wa, ra;                      // words written, and read
        reg [23:0] part;                        // the word so far
        reg        w_en;
        reg [31:0] w_d;
        reg [2:0]  full;                        // whole, right blocks waiting
        reg [15:0] crc;
        reg        summing, check, blk_in, blk_out;
        reg        popped;
        wire       pop = req && !we && reg_sel == 3'd4;

        // A byte more: when running, nothing is moving or just ending, and there's room for
        // the block it may start (a block that has started always goes on: st says so).
        reg        idle_q;                      // the shifter rested the clock before too: what
                                                // came of the last byte has been worked out
        reg        go_q;                        // (a flip-flop: decided on the spot, too slow)
        always @(posedge clk)
            go_q <= on && !busy && !go_q && idle_q && (st != TOKEN || room) && !reset && !wr_stream;
        assign go      = go_q;
        assign run     = on;
        assign err     = bad;
        assign waiting = full;
        assign word    = q;

        always @(posedge clk) begin
            if (w_en) mem[wa] <= w_d;
            q <= mem[ra];
        end
        always @(posedge clk) begin
            idle_q  <= !busy && !go && !byte_in && !check && !blk_in;      // (then `room` is right too)
            room    <= (full + {2'd0, blk_in}) < 3'd4;
            w_en    <= 1'b0;
            blk_in  <= 1'b0;
            blk_out <= 1'b0;
            check   <= 1'b0;
            if (w_en) wa <= wa + 9'd1;

            // the checksum (CRC-16: x^16 + x^12 + x^5 + 1), a bit at a time: after the data AND the
            // sum have gone through it, it's 0 if all of them were right
            if (st == TOKEN) crc <= 16'd0;
            else if (bit_in) crc <= {crc[14:0], 1'b0} ^ ((crc[15] ^ rx[0]) ? 16'h1021 : 16'h0000);

            if (byte_in) case (st)
                TOKEN: begin
                    n <= 9'd0;
                    if (rx == 8'hFE) st <= DATA;
                    else if (rx != 8'hFF) begin           // an error token
                        on  <= 1'b0;
                        bad <= 1'b1;
                    end
                end
                DATA: begin
                    n    <= n + 9'd1;
                    part <= {rx, part[23:8]};
                    if (n[1:0] == 2'd3) begin
                        w_en <= 1'b1;
                        w_d  <= {rx, part};
                    end
                    if (n == 9'd511) st <= SUM;
                end
                default: begin
                    n <= n + 9'd1;
                    if (n[0]) begin
                        st    <= TOKEN;
                        check <= 1'b1;
                        summing <= (crc == 16'd0);
                    end
                end
            endcase
            if (check) begin
                if (summing) blk_in <= 1'b1;
                else begin
                    on  <= 1'b0;
                    bad <= 1'b1;
                end
            end

            // the CPU takes a word: the next one is ready two clocks later (its next read is
            // several away)
            popped <= pop;
            if (popped) begin
                ra <= ra + 9'd1;
                if (ra[6:0] == 7'd127) blk_out <= 1'b1;
            end
            full <= full + {2'd0, blk_in} - {2'd0, blk_out};

            if (reset || wr_stream) begin
                on      <= wr_stream && wd[0] && !reset;
                bad     <= 1'b0;
                st      <= TOKEN;
                wa      <= 9'd0;
                ra      <= 9'd0;
                full    <= 3'd0;
                room    <= 1'b1;
                blk_in  <= 1'b0;
                blk_out <= 1'b0;
                check   <= 1'b0;
                w_en    <= 1'b0;
            end
        end
    end else begin : no_collector
        assign go      = 1'b0;
        assign run     = 1'b0;
        assign err     = 1'b0;
        assign waiting = 3'd0;
        assign word    = 32'd0;
        /* verilator lint_off UNUSEDSIGNAL */
        wire unused = &{1'b0, bit_in, byte_in, wr_stream};
        /* verilator lint_on UNUSEDSIGNAL */
    end endgenerate

endmodule

`default_nettype wire
