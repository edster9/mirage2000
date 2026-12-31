// ============================================================================
// Mirage 2000 — sdhost.v: the SD card, in its own language (four data wires)
// ============================================================================
// Until board day 2 the card was spoken to over SPI: simple, one bit at a time.
// This is an SD card's native mode ("SD bus"): a clock, a wire for commands and
// their answers (CMD), and FOUR wires for data (DAT0..3), both ways:
//
//   CMD   host: 0 1 | 6 bits: which | 32 bits: argument | CRC-7 | 1     (48 bits)
//         card: 0 0 | the same shape: an answer (R2, a long one: 136 bits)
//   DAT   0 on every wire | 512 bytes, four bits a clock, high half first |
//         a CRC-16 for each wire | 1
//
// The CPU gives commands and takes answers; whole blocks go through a queue of
// 512 words (4 blocks), so one command moves as many blocks as the CPU likes.
// All checksums are made and checked here. The card only moves when its clock
// does: when the CPU is slow to fetch, the clock stops until there's room.
//
//   +0x00 CMD      write: starts a command: bits 5:0 which, bit 6 = an answer comes,
//                         bit 7 = a long one (136 bits)
//                  read:  bit 31 BUSY, bit 0 = no answer came, bit 1 = its checksum
//                         was wrong (R3 answers have none: ignore it there)
//   +0x04 ARG      its argument (write it first)
//   +0x08 .. +0x14 ANSWER: the last 128 bits received, the last of them in bit 0 of
//                  +0x08. (A 48-bit answer: its 32 bits are ANSWER bits 39:8.)
//   +0x18 CTRL     bits 7:0  DIVIDER: SCK = clock / (2 x (DIVIDER + 1)), 1 or more
//                            (at 148.75 MHz: 185 = 400 kHz, 2 = 24.8 MHz, 1 = 37.2 MHz)
//                  bits 10:8 SAMPLE: look at the card's wires SAMPLE + 1 clocks after SCK
//                            rises (what it sends takes a while to get here: below)
//                  bit 11    WIDE: four data wires (0: DAT0 only, as a card starts)
//                  bit 12    CLOCK: SCK runs all the time (a busy card needs it)
//                  bit 31    read: PRESENT (the socket's sense pin)
//   +0x1C DATA     write: bit 0 READ, bit 1 WRITE, bit 2 SMALL (blocks of 64 bytes, as CMD6
//                         answers); 0 = stop. Any write empties the queue.
//                  read:  bit 0 = on, bit 1 = ERROR (it stopped: a wrong checksum, or the
//                         card refused a block), bit 2 = the card is BUSY (DAT0 low),
//                         bit 3 = all that was given has been written, bits 6:4 = whole
//                         blocks in the queue, bits 31:16 = 0x5344 ("SD")
//   +0x20 QUEUE    the next 4 bytes, the first in bits 7..0. Reading: only from blocks that
//                  DATA counts (their checksums were right). Writing: when it counts < 4.
//
// When to look. SCK leaves through a pin, crosses the board, the card takes up to 14 ns
// to put the next bit out, and that travels back: some 22 ns in all, and at 37 MHz a
// clock is only 27. So the wires are caught in flip-flops on every one of OUR clocks
// (6.7 ns), and SAMPLE picks the one that's surely right. It's anything
// while a wire changes, so take the middle between two changes. At 25 MHz (DIVIDER 2) that's
// SAMPLE 2 as a card starts, when it sends after SCK falls, and 5 in high-speed mode, when it
// sends after SCK rises; at 37 MHz, software tries all 8 and takes the middle of what works.
// ============================================================================

`default_nettype none

module sdhost #(
    parameter [7:0] RESET_DIV = 8'd185          // cards start at 400 kHz or less
) (
    input  wire        clk,
    input  wire        reset,
    // register bus
    input  wire        req,
    input  wire [5:2]  reg_sel,
    input  wire        we,
    input  wire [31:0] wdata,
    input  wire [3:0]  wstrb,
    output reg         ready,
    output reg  [31:0] rdata,
    // pins (a wire nobody drives is pulled up to 1)
    output reg         sck,
    output reg         cmd_o,
    output reg         cmd_oe,
    input  wire        cmd_i,
    output reg  [3:0]  dat_o,
    output reg         dat_oe,
    input  wire [3:0]  dat_i,
    input  wire        present_n                // card detect: 0 = something is in the socket
);
    // ---- The CPU's writes, a clock later (as in spi.v: decided on the spot, too slow) --------
    reg        wr_cmd, wr_arg, wr_ctrl, wr_data, wr_push;
    reg [31:0] wd;
    reg        rst;                             // reset, in a flip-flop of our own
    wire       wr = req && we && wstrb[0] && !reset;
    always @(posedge clk) begin
        rst     <= reset;
        wr_cmd  <= wr && reg_sel == 4'd0;
        wr_arg  <= wr && reg_sel == 4'd1;
        wr_ctrl <= wr && reg_sel == 4'd6;
        wr_data <= wr && reg_sel == 4'd7;
        wr_push <= wr && reg_sel == 4'd8;
        wd      <= wdata;
    end
    /* verilator lint_off UNUSEDSIGNAL */
    wire [2:0] unused_wstrb = wstrb[3:1];       // (whole words only)
    /* verilator lint_on UNUSEDSIGNAL */

    reg [7:0]  div;
    reg [2:0]  sample;
    reg        wide, clock_on;
    reg [31:0] arg;
    always @(posedge clk) begin
        if (reset) begin
            div      <= RESET_DIV;
            sample   <= 3'd1;
            wide     <= 1'b0;
            clock_on <= 1'b0;
        end else if (wr_ctrl) {clock_on, wide, sample, div} <= wd[12:0];
        if (wr_arg) arg <= wd;
    end

    // ---- SCK ---------------------------------------------------------------------------------
    // It rests low. What we send changes when it falls, and the card takes it when it rises.
    // (sck_q is the clock as we make it. `fell` and `rose` tell the rest of this a clock later,
    // what that does to the wires goes through a flip-flop in each pin, and so does sck_q, two
    // clocks late: at the pins they change together.)
    reg       want;                             // somebody needs the clock
    reg [7:0] count;                            // half a period = div + 1 clocks (counted down)
    reg       count_0;                          // count is 0: a flip-flop
    reg       sck_q, sck_1;
    reg       fell, rose;                       // one clock: SCK has just fallen / risen
    reg       cmd_n, cmd_oe_n;                  // what the pins are to be
    reg [3:0] dat_n;
    reg       dat_oe_n;
    always @(posedge clk) begin
        fell   <= count_0 && sck_q && !reset;
        rose   <= count_0 && !sck_q && want && !reset;
        sck_1  <= sck_q;
        sck    <= sck_1;
        cmd_o  <= cmd_n;
        cmd_oe <= cmd_oe_n;
        dat_o  <= dat_n;
        dat_oe <= dat_oe_n;
        if (reset) begin
            sck_q   <= 1'b0;
            count   <= 8'd0;
            count_0 <= 1'b1;
        end else if (count_0) begin
            if (sck_q || want) begin
                sck_q   <= !sck_q;
                count   <= div;
                count_0 <= 1'b0;                // (DIVIDER is 1 or more)
            end
        end else begin
            count   <= count - 8'd1;
            count_0 <= (count == 8'd1);
        end
    end

    // ---- The card's wires, and when to look at them -------------------------------------------
    // Every rise that somebody waits for travels down a row of flip-flops: SAMPLE says where it
    // gets off. (So nobody takes our own last bits for an answer: those rises never got on.)
    reg        cmd_p, cmd_q;                    // in the pin's own flip-flop, and nearer to us
    reg [3:0]  dat_p, dat_q;
    reg [9:0]  row_c, row_d;
    reg        look_c, look_d;                  // one clock: cmd_q / dat_q is the next bit
    reg        listen_c, listen_d;
    always @(posedge clk) begin
        cmd_p  <= cmd_i;
        dat_p  <= dat_i;
        cmd_q  <= cmd_p;
        dat_q  <= dat_p;
        row_c  <= {row_c[8:0], rose && listen_c};              // (row_c[1] is 1 as the pin rises)
        row_d  <= {row_d[8:0], rose && listen_d};
        look_c <= row_c[{1'b0, sample} + 4'd2];
        look_d <= row_d[{1'b0, sample} + 4'd2];
    end

    // ---- Commands and answers ------------------------------------------------------------------
    localparam [2:0] C_IDLE = 3'd0, C_SEND = 3'd1, C_SUM = 3'd2, C_WAIT = 3'd3, C_TAKE = 3'd4, C_REST = 3'd5;
    reg [2:0]   c;
    reg         c_on;                           // c isn't C_IDLE: a flip-flop
    reg [7:0]   c_n;
    reg [39:0]  c_out;
    reg [6:0]   crc7;
    reg [127:0] answer;
    reg         c_reply, c_long, c_none, c_bad;
    // What c_n and the rest have got to, in flip-flops: they change at most every fourth clock
    reg         c_40, c_49, c_128, c_8, c_last, c_sums, c_wrong;
    always @(posedge clk) begin
        c_40    <= (c_n == 8'd39);
        c_49    <= (c_n == 8'd48);
        c_128   <= (c_n == 8'd127);
        c_8     <= (c == C_REST) && (c_n[2:0] == 3'd7);
        c_last  <= (c_n == (c_long ? 8'd135 : 8'd47));
        // (a long answer's checksum leaves out its first 8 bits; with its own 7 bits through it
        // too, the sum is 0 if all of them were right)
        c_sums  <= !(c_long && c_n < 8'd8);
        c_wrong <= (crc7 != 7'd0);
    end

    function [6:0] next7(input [6:0] s, input d);                      // x^7 + x^3 + 1
        next7 = {s[5:3], s[2] ^ s[6] ^ d, s[1:0], s[6] ^ d};
    endfunction

    always @(posedge clk) if (look_c && listen_c) answer <= {answer[126:0], cmd_q};
    always @(posedge clk) begin
        c_on     <= (c != C_IDLE);
        listen_c <= (c == C_WAIT) || (c == C_TAKE);
        if (rst) begin
            c      <= C_IDLE;
            cmd_n  <= 1'b1;
            cmd_oe_n <= 1'b0;
            c_none <= 1'b0;
            c_bad  <= 1'b0;
        end else case (c)
            C_IDLE: if (wr_cmd) begin
                c       <= C_SEND;
                c_on    <= 1'b1;
                c_out   <= {2'b01, wd[5:0], arg};
                c_reply <= wd[6];
                c_long  <= wd[7];
                c_none  <= 1'b0;
                c_bad   <= 1'b0;
                c_n     <= 8'd0;
                crc7    <= 7'd0;
            end
            C_SEND: if (fell) begin             // 40 bits ...
                cmd_oe_n <= 1'b1;
                cmd_n  <= c_out[39];
                c_out  <= {c_out[38:0], 1'b1};
                crc7   <= next7(crc7, c_out[39]);
                c_n    <= c_n + 8'd1;
                if (c_40) c <= C_SUM;
            end
            C_SUM: if (fell) begin              // ... their checksum, a 1, and let go of the wire
                cmd_n <= crc7[6];
                crc7  <= {crc7[5:0], 1'b1};
                c_n   <= c_n + 8'd1;
                if (c_49) begin
                    cmd_oe_n <= 1'b0;
                    c      <= c_reply ? C_WAIT : C_REST;
                    c_n    <= 8'd0;
                    crc7   <= 7'd0;
                end
            end
            C_WAIT: if (look_c) begin           // the answer starts with a 0 (within 64 clocks)
                c_n <= c_n + 8'd1;
                if (!cmd_q) begin
                    c      <= C_TAKE;
                    c_n    <= 8'd1;
                end else if (c_128) begin
                    c      <= C_REST;
                    c_n    <= 8'd0;
                    c_none <= 1'b1;
                end
            end
            C_TAKE: if (look_c) begin
                c_n    <= c_n + 8'd1;
                if (c_sums && !c_last) crc7 <= next7(crc7, cmd_q);
                if (c_last) begin
                    c     <= C_REST;
                    c_n   <= 8'd0;
                    c_bad <= c_wrong;
                end
            end
            default: if (fell) begin            // 8 clocks more, which a card may need
                c_n <= c_n + 8'd1;
                if (c_8) begin
                    c    <= C_IDLE;
                    c_on <= 1'b0;
                end
            end
        endcase
    end

    // ---- The queue: 4 blocks -------------------------------------------------------------------
    reg [31:0] mem [0:511] /* synthesis syn_ramstyle = "block_ram" */;
    reg [31:0] q, w_d;
    reg [8:0]  wa, ra;
    reg        w_en, pop_q, take, tiny;
    reg        reading, writing, bad;
    reg        to_card;                         // which way the queue goes. (Not `reading`: after a wrong
                                                // block the right ones before it can still be fetched)
    reg        r_good, t_done;                  // a right block came in / one has been written
    reg [2:0]  full;                            // whole blocks (reading: right ones)
    reg        blk_in, blk_out;
    reg [9:0]  level;                           // words (reading)
    reg        stall;                           // nearly full: SCK stops (a word or so is still on its way)
    wire       pop = req && !we && reg_sel == 4'd8;
    wire       ra_last = tiny ? (&ra[3:0]) : (&ra[6:0]);
    wire       wa_last = &wa[6:0];
    reg [31:0] in;                              // the bits from the card, the first at the top
    reg        in_word;                         // `in` is a whole word
    always @(posedge clk) begin
        if (w_en) mem[wa] <= w_d;
        q <= mem[ra];
    end
    always @(posedge clk) begin
        w_en    <= !rst && (in_word || (wr_push && writing));
        w_d     <= to_card ? wd : {in[7:0], in[15:8], in[23:16], in[31:24]};
        pop_q   <= pop && !to_card;
        blk_out <= to_card ? t_done : (pop_q && ra_last);
        blk_in  <= to_card ? (w_en && wa_last) : r_good;
        if (w_en) wa <= wa + 9'd1;
        if (pop_q || take) ra <= ra + 9'd1;
        level <= level + {9'd0, w_en} - {9'd0, pop_q};
        stall <= (level >= 10'd480);
        full  <= full + {2'd0, blk_in} - {2'd0, blk_out};
        if (rst || wr_data) begin
            wa <= 9'd0; ra <= 9'd0; level <= 10'd0; full <= 3'd0; stall <= 1'b0;
            w_en <= 1'b0; pop_q <= 1'b0; blk_in <= 1'b0; blk_out <= 1'b0;
        end
        want <= c_on || (reading ? !stall : (writing || clock_on));
    end

    // ---- Blocks ----------------------------------------------------------------------------------
    localparam [3:0] D_OFF = 4'd0,
                     R_WAIT = 4'd1, R_DATA = 4'd2, R_SUM = 4'd3, R_END = 4'd4,
                     T_WAIT = 4'd5, T_START = 4'd6, T_DATA = 4'd7, T_SUM = 4'd8, T_END = 4'd9,
                     T_SAID = 4'd10, T_BUSY = 4'd11, T_REST = 4'd12;
    reg [3:0]  d;
    reg [6:0]  words;                           // words done
    reg [4:0]  steps;                           // steps into this word (or the sum, or a wait)
    reg [31:0] out;
    reg [15:0] crc [0:3];
    reg [3:0]  zero;                            // each wire's sum is 0
    reg        sum_right;
    reg [2:0]  said;                            // the card's word on a block: 010 = "taken"
    reg [6:0]  patience;
    // (`steps` and `words` change at most every fourth clock too)
    reg        word_end, block_end, sum_end, steps_0, steps_3, steps_4, waiting;
    always @(posedge clk) begin
        word_end  <= wide ? (steps[2:0] == 3'd7) : (steps == 5'd31);
        block_end <= tiny ? (words[3:0] == 4'd15) : (words == 7'd127);
        sum_end   <= (steps[3:0] == 4'd15);
        steps_0   <= (steps == 5'd0);
        steps_3   <= (steps == 5'd3);
        steps_4   <= (steps == 5'd4);
        waiting   <= (full != 3'd0);
    end
    wire [3:0] out_now = wide ? out[31:28] : {3'b111, out[31]};
    wire [31:0] q_first = {q[7:0], q[15:8], q[23:16], q[31:24]};

    function [15:0] next16(input [15:0] s, input b);                   // x^16 + x^12 + x^5 + 1
        next16 = {s[14:0], 1'b0} ^ ((s[15] ^ b) ? 16'h1021 : 16'h0000);
    endfunction

    integer i;
    always @(posedge clk) begin
        in_word <= 1'b0;
        r_good  <= 1'b0;
        t_done  <= 1'b0;
        take    <= 1'b0;
        // (worked out over two clocks: the next look at the wires is at least four away)
        for (i = 0; i < 4; i = i + 1) zero[i] <= (crc[i] == 16'd0);
        sum_right <= zero[0] && (!wide || (&zero[3:1]));
        listen_d  <= reading || (d == T_SAID) || (d == T_BUSY);
        case (d)
            D_OFF: begin
                dat_oe_n <= 1'b0;
                dat_n    <= 4'hF;
            end
            // reading
            R_WAIT: if (look_d && !dat_q[0]) begin
                d     <= R_DATA;
                words <= 7'd0;
                steps <= 5'd0;
                for (i = 0; i < 4; i = i + 1) crc[i] <= 16'd0;
            end
            R_DATA: if (look_d) begin
                in    <= wide ? {in[27:0], dat_q} : {in[30:0], dat_q[0]};
                steps <= steps + 5'd1;
                for (i = 0; i < 4; i = i + 1) crc[i] <= next16(crc[i], dat_q[i]);
                if (word_end) begin
                    in_word <= 1'b1;
                    steps   <= 5'd0;
                    words   <= words + 7'd1;
                    if (block_end) d <= R_SUM;
                end
            end
            R_SUM: if (look_d) begin
                steps <= steps + 5'd1;
                for (i = 0; i < 4; i = i + 1) crc[i] <= next16(crc[i], dat_q[i]);
                if (sum_end) d <= R_END;
            end
            R_END: if (look_d) begin
                if (sum_right) begin
                    r_good <= 1'b1;
                    d      <= R_WAIT;
                end else begin
                    bad     <= 1'b1;
                    reading <= 1'b0;
                    d       <= D_OFF;
                end
            end
            // writing
            T_WAIT: if (fell) begin
                steps <= waiting ? steps + 5'd1 : 5'd0;
                if (steps_3 && waiting) begin        // (a few clocks between blocks)
                    d      <= T_START;
                    dat_oe_n <= 1'b1;           // the start: 0 on every wire
                    dat_n  <= wide ? 4'h0 : 4'hE;
                    out    <= q_first;
                    take   <= 1'b1;
                end
            end
            T_START: begin
                d     <= T_DATA;
                words <= 7'd0;
                steps <= 5'd0;
                for (i = 0; i < 4; i = i + 1) crc[i] <= 16'd0;
            end
            T_DATA: if (fell) begin
                dat_n <= out_now;
                out   <= wide ? {out[27:0], 4'hF} : {out[30:0], 1'b1};
                steps <= steps + 5'd1;
                for (i = 0; i < 4; i = i + 1) crc[i] <= next16(crc[i], out_now[i]);
                if (word_end) begin
                    steps <= 5'd0;
                    words <= words + 7'd1;
                    out   <= q_first;
                    if (block_end) d <= T_SUM;
                    else           take <= 1'b1;
                end
            end
            T_SUM: if (fell) begin
                dat_n <= {crc[3][15] || !wide, crc[2][15] || !wide, crc[1][15] || !wide, crc[0][15]};
                for (i = 0; i < 4; i = i + 1) crc[i] <= {crc[i][14:0], 1'b1};
                steps <= steps + 5'd1;
                if (sum_end) begin
                    d     <= T_END;
                    steps <= 5'd0;
                end
            end
            T_END: if (fell) begin              // a 1, then let go
                dat_n <= 4'hF;
                steps <= 5'd1;
                if (steps[0]) begin
                    dat_oe_n <= 1'b0;
                    d        <= T_SAID;
                    steps    <= 5'd0;
                    patience <= 7'd0;
                end
            end
            T_SAID: if (look_d) begin           // 0, three bits, 1
                patience <= patience + 7'd1;
                if (steps_0) begin
                    if (!dat_q[0])     steps <= 5'd1;
                    else if (&patience) begin   // it says nothing
                        bad     <= 1'b1;
                        writing <= 1'b0;
                        d       <= D_OFF;
                    end
                end else begin
                    steps <= steps + 5'd1;
                    if (!steps_4) said <= {said[1:0], dat_q[0]};
                    else if (said == 3'b010) begin
                        d     <= T_BUSY;
                        steps <= 5'd0;
                    end else begin
                        bad     <= 1'b1;
                        writing <= 1'b0;
                        d       <= D_OFF;
                    end
                end
            end
            T_BUSY: if (look_d) begin           // it holds DAT0 low while it writes (from the 2nd clock on)
                if (!steps_3)        steps <= steps + 5'd1;
                else if (dat_q[0]) begin
                    t_done <= 1'b1;
                    steps  <= 5'd0;
                    d      <= T_REST;
                end
            end
            default: begin                      // T_REST: until `full` has heard of it
                steps <= steps + 5'd1;
                if (steps == 5'd5) begin        // (not 3: steps_3 would still say so in T_WAIT)
                    steps <= 5'd0;
                    d     <= T_WAIT;
                end
            end
        endcase
        if (rst || wr_data) begin
            reading <= !rst && wd[0];
            writing <= !rst && wd[1] && !wd[0];
            to_card <= wd[1] && !wd[0];
            tiny    <= wd[2];
            bad     <= 1'b0;
            dat_oe_n <= 1'b0;
            dat_n   <= 4'hF;
            steps   <= 5'd0;
            in_word <= 1'b0;
            take    <= 1'b0;
            r_good  <= 1'b0;
            t_done  <= 1'b0;
            d       <= rst ? D_OFF : wd[0] ? R_WAIT : wd[1] ? T_WAIT : D_OFF;
        end
    end

    // ---- What the CPU reads ------------------------------------------------------------------------
    reg all_written;
    always @(posedge clk) begin
        all_written <= (d == T_WAIT) && full == 3'd0 && !blk_in && !w_en;
        ready <= req;
        if (req) case (reg_sel)
            4'd0:    rdata <= {c_on, 29'd0, c_bad, c_none};
            4'd1:    rdata <= arg;
            4'd2:    rdata <= answer[31:0];
            4'd3:    rdata <= answer[63:32];
            4'd4:    rdata <= answer[95:64];
            4'd5:    rdata <= answer[127:96];
            4'd6:    rdata <= {!present_n, 18'd0, clock_on, wide, sample, div};
            4'd7:    rdata <= {16'h5344, 9'd0, full, all_written, !dat_q[0], bad, reading || writing};
            4'd8:    rdata <= q;
            default: rdata <= 32'd0;
        endcase
    end
endmodule

`default_nettype wire
