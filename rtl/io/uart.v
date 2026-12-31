// ============================================================================
// Mirage 2000 — uart.v: the serial port at 0xEF01_0000
// ============================================================================
// The Mirage 64's serial port (its uart.v), on the Mirage 2000's 32-bit
// register bus. A UART turns bytes into a stream of bits on one wire and back:
// the machine's console, through the board's USB-serial bridge (the BL616 on
// the Tang Console) or the lab bench's virtual adapter (sim/common/serial_port.h).
//
// One byte on the wire (115200 baud, 8N1): a start bit (0), 8 data bits,
// least significant first, a stop bit (1). No clock wire: both ends agree on
// the speed; ours is 148,500,000 / 1289 = 115,205 baud, 0.004% fast: fine.
// (The divisor is worked out from the master clock, so a new clock only
// needs a new CLK_HZ.)
//
// Around the bit-level transmitter and receiver (serial_tx / serial_rx):
//   - registers, so the CPU can read and write bytes
//   - FIFOs: 256 bytes in (bytes can arrive while the CPU is busy), 16 out
//   - an input synchronizer, a clean idle-high TX line, RTS flow control
//
// Registers (sw/include/mirage2000.h):
//
//   +0x00  DATA    read:  bits 7..0 the oldest received byte, REMOVED from the FIFO;
//                         bit 31 = 1: there was no byte (nothing removed)
//                  write: bits 7..0 queued for sending
//   +0x04  STATUS  read:  bit 0 RX_READY   a received byte is waiting
//                         bit 1 TX_READY   there's room to queue a byte
//                         bit 2 TX_IDLE    everything has been sent; the line is idle
//                         bit 3 OVERRUN    bytes were lost (the FIFO was full)
//                         bit 4 INTR       a Ctrl-C (0x03) has arrived
//                         bits 24..16      bytes waiting in the receive FIFO
//                  write: "write 1 to clear": a 1 in bit 3 clears OVERRUN, in bit 4 INTR
//   +0x08  DIVISOR read:  master clocks per bit (1289)
//   +0x0C  IRQEN   read/write: which STATUS bits (4..0) raise the interrupt line.
//                  The line (`irq`) is 1 while any STATUS bit enabled here is 1:
//                  bit 0 = "a byte is waiting" (serial input by interrupt),
//                  bit 4 = Ctrl-C. Day 3: the AE350's PLIC passes it to the CPU.
//
// (The Mirage 64's bits 7 and 6 suited the 6502's BIT instruction. RISC-V has
// no such trick, so the flags start at bit 0, and DATA's bit 31 lets a program
// read a byte and learn whether there was one in a single access.)
// ============================================================================

`default_nettype none

module uart #(
    parameter integer CLK_HZ       = 148_500_000,   // the master clock
    parameter integer BAUD         = 115_200,
    parameter integer CLKS_PER_BIT = (CLK_HZ + BAUD / 2) / BAUD,   // rounded: 1289.06 -> 1289
    parameter integer FIFO_BITS    = 8,     // 256-byte receive FIFO
    parameter integer TX_FIFO_BITS = 4      // 16-byte transmit FIFO (flip-flops: the wire is the limit anyway)
) (
    input  wire        clk,
    input  wire        reset,
    // register bus
    input  wire        req,
    input  wire [3:2]  reg_sel,    // which register (word address inside the chip)
    input  wire        we,
    /* verilator lint_off UNUSEDSIGNAL */
    input  wire [31:0] wdata,      // (a byte-wide chip: only bits 7..0 and their strobe count)
    input  wire [3:0]  wstrb,
    /* verilator lint_on UNUSEDSIGNAL */
    output reg         ready,
    output reg  [31:0] rdata,
    // pins
    input  wire        rx,         // serial data IN  (from the PC)
    output wire        tx,         // serial data OUT (to the PC)
    output reg         rts_n,      // 0 = "send me more", 1 = "stop!" (to the PC's CTS input)
    output wire        irq         // interrupt request (STATUS & IRQEN)
);

    wire sel_data   = (reg_sel == 2'd0);
    wire sel_status = (reg_sel == 2'd1);
    wire sel_irqen  = (reg_sel == 2'd3);

    // ========================================================================
    // Receive: pin -> synchronizer -> serial_rx -> RX FIFO -> CPU
    // ========================================================================
    // The rx pin changes whenever the PC decides, not in step with our clock:
    // two flip-flops in a row let a "metastable" moment settle before anything
    // looks at it. Reset to 1: an idle line, not a start bit.
    reg [1:0] rx_sync;
    always @(posedge clk) begin
        if (reset) rx_sync <= 2'b11;
        else       rx_sync <= {rx_sync[0], rx};
    end

    wire       rx_valid;          // one-clock pulse: a byte has arrived
    wire [7:0] rx_byte;
    serial_rx #(.CLKS_PER_BIT(CLKS_PER_BIT)) receiver (
        .clk(clk), .rx(rx_sync[1]), .valid(rx_valid), .data(rx_byte)
    );

    wire               rx_empty, rx_full;

    // Is a byte REALLY there for the CPU? The FIFO's output register shows the front
    // byte one clock after it arrives, and the next byte one clock after a byte is
    // taken. A read on exactly that clock would get the OLD byte while removing the
    // new one (found on Day 2: "Hi!" typed, "HH!" echoed). So a byte counts as
    // waiting only from the clock after the FIFO stopped being empty, and not in the
    // clock right after a take.
    reg  rx_avail;
    wire take;                    // (below: a read of DATA takes the byte)
    always @(posedge clk) begin
        if (reset) rx_avail <= 1'b0;
        else       rx_avail <= ~rx_empty & ~take;
    end
    wire [7:0]         rx_dout;
    wire [FIFO_BITS:0] rx_count;
    assign take = req & ~we & sel_data & rx_avail;

    fifo #(.ADDR_BITS(FIFO_BITS)) rx_fifo (
        .clk(clk), .reset(reset), .wr(rx_valid), .din(rx_byte), .rd(take),
        .dout(rx_dout), .empty(rx_empty), .full(rx_full), .count(rx_count)
    );

    // RTS ("request to send", active low): STOP when the FIFO is 3/4 full; the
    // last quarter catches what the PC already had on its way.
    localparam [FIFO_BITS:0] RTS_STOP_LEVEL = (1 << FIFO_BITS) * 3 / 4;
    always @(posedge clk) begin
        if (reset) rts_n <= 1'b1;
        else       rts_n <= (rx_count >= RTS_STOP_LEVEL);
    end

    // OVERRUN (a byte arrived to a full FIFO) and INTR (a Ctrl-C arrived): sticky
    // until the CPU writes a 1 to their bit in STATUS ("write 1 to clear").
    wire clear_flags = req & we & sel_status & wstrb[0];
    reg  overrun, intr;
    always @(posedge clk) begin
        if (reset)                                overrun <= 1'b0;
        else if (rx_valid & rx_full)              overrun <= 1'b1;
        else if (clear_flags & wdata[3])          overrun <= 1'b0;
    end
    always @(posedge clk) begin
        if (reset)                                intr <= 1'b0;
        else if (rx_valid & (rx_byte == 8'h03))   intr <= 1'b1;
        else if (clear_flags & wdata[4])          intr <= 1'b0;
    end

    // ========================================================================
    // Transmit: CPU -> TX FIFO -> serial_tx -> pin
    // ========================================================================
    wire       tx_empty, tx_full, tx_done, tx_serial;
    wire [7:0] tx_dout;
    /* verilator lint_off UNUSEDSIGNAL */
    wire [TX_FIFO_BITS:0] tx_count;   // (not needed on the transmit side)
    /* verilator lint_on UNUSEDSIGNAL */

    // IDLE -> the FIFO has a byte? ask for it; FETCH -> it's on tx_dout: start
    // serial_tx; BUSY -> wait for its "done".
    localparam [1:0] TX_IDLE = 2'd0, TX_FETCH = 2'd1, TX_BUSY = 2'd2;
    reg [1:0] tx_state;
    always @(posedge clk) begin
        if (reset) tx_state <= TX_IDLE;
        else case (tx_state)
            TX_IDLE:  if (!tx_empty) tx_state <= TX_FETCH;
            TX_FETCH: tx_state <= TX_BUSY;
            TX_BUSY:  if (tx_done) tx_state <= TX_IDLE;
            default:  tx_state <= TX_IDLE;
        endcase
    end

    // The CPU's byte, held a clock in flip-flops (as in spi.v: decided on the spot, too slow)
    reg       tx_wr;
    reg [7:0] tx_din;
    always @(posedge clk) begin
        tx_wr  <= req & we & sel_data & wstrb[0] & ~reset;
        tx_din <= wdata[7:0];
    end

    fifo #(.ADDR_BITS(TX_FIFO_BITS)) tx_fifo (
        .clk(clk), .reset(reset), .wr(tx_wr), .din(tx_din),
        .rd((tx_state == TX_IDLE) & ~tx_empty), .dout(tx_dout),
        .empty(tx_empty), .full(tx_full), .count(tx_count)
    );

    serial_tx #(.CLKS_PER_BIT(CLKS_PER_BIT)) transmitter (
        .clk(clk), .reset(reset), .send(tx_state == TX_FETCH), .byte_in(tx_dout),
        .line(tx_serial), .done(tx_done)
    );

    // The pin: idle high whenever we're not mid-byte; driven from a flip-flop.
    reg tx_q;
    always @(posedge clk) tx_q <= (reset || tx_state != TX_BUSY) ? 1'b1 : tx_serial;
    assign tx = tx_q;

    // ========================================================================
    // Register reads: one clock after the request
    // ========================================================================
    wire tx_idle = tx_empty & (tx_state == TX_IDLE);
    /* verilator lint_off WIDTHEXPAND */
    wire [31:0] status = {7'd0, rx_count, 11'd0, intr, overrun, tx_idle, ~tx_full, rx_avail};
    /* verilator lint_on WIDTHEXPAND */
    localparam [31:0] DIVISOR = CLKS_PER_BIT;

    reg [4:0] irqen;
    always @(posedge clk) begin
        if (reset)                              irqen <= 5'd0;
        else if (req & we & sel_irqen & wstrb[0]) irqen <= wdata[4:0];
    end
    assign irq = |(status[4:0] & irqen);

    always @(posedge clk) begin
        ready <= req;
        if (req) begin
            case (reg_sel)
                2'd0:    rdata <= rx_avail ? {24'd0, rx_dout} : 32'h8000_0000;
                2'd1:    rdata <= status;
                2'd2:    rdata <= DIVISOR;
                default: rdata <= {27'd0, irqen};
            endcase
        end
    end

endmodule

`default_nettype wire
