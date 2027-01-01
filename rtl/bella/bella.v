// ============================================================================
// Mirage 2000 — Bella, the blitter: Block Engine for Lines, Layers and Areas
// ============================================================================
// She fills and copies rectangles in main memory (where the screens are), 16 bytes at a
// time, while the CPU does something else. One JOB is one rectangle:
//
//     for every pixel of it:   m = its bit of the MASK (no mask: 1)
//                              m = 1:  write the SOURCE's pixel, or COLOR
//                              m = 0:  write BACK, or leave alone what's there
//
//     fill                 COLOR, no mask            a scrolled or dragged window    SOURCE, no mask
//     an icon cut out      SOURCE, mask in memory    text                            COLOR, mask in memory
//     a pattern            COLOR and BACK, mask: a small pattern in the job itself
//
// Or she MIXES the source (or COLOR) with what's there: each pixel has an ALPHA, 0 (can't be seen) to
// 255 (covers it all), from the source itself, from a mask of one byte a pixel, or 255; times the job's OPACITY:
//
//     a see-through picture    SOURCE with its alpha     a shadow, smooth text     COLOR, mask of bytes
//     a see-through window     SOURCE, only OPACITY
//
// The registers (0xEF06_0000; sw/include/mirage2000.h). A job is written into the next free
// place of a queue of 7, all the words it uses (nothing stays from the job before), GO last:
//   0x00 STATUS  R  bit 0 BUSY, 7:4 FREE places, 31:16 how many jobs are DONE (it wraps)
//   0x04 IRQ     bit 0 (write 1 to clear): a job with IRQ was done; bit 8: ENABLE
//   0x08 CAN     R  bit 0: she can MIX and REORDER (the first Bella reads 0)
//   0x0C ID      R  "BELL": she's there (an older design reads 0)
//   0x40 DST     the rectangle's first byte in main memory    0x44 STRIDES  15:0 DST's, 31:16 SRC's:
//   0x48 SIZE    11:0 width in pixels, 27:16 height                bytes from a row to the next, signed
//   0x4C SRC     the source's first byte                      0x50 COLOR, 0x54 BACK (repeated to 32 bits)
//   0x58 MASK    the mask's first byte; one bit a pixel, the leftmost one in a byte's bit 7
//   0x5C MASKING 15:0 the mask's stride; 19:16 pixels to skip at a row's start (memory: 0..7)
//                a pattern: 22:20 its first row, 25:24 its height: 1, 2, 4 or 8 rows
//   0x60..0x6C   PATTERN  8 rows of 16 pixels, the first in 15:0 of the first word
//   0x70 BEAM    10:0 first, 26:16 last: lines of the picture the job stays clear of (WAIT)
//   0x74 GO      bit 0 SOURCE from memory; 2:1 MASK: 0 none, 1 memory, 2 pattern; bit 3 OPAQUE (BACK is
//                written); 4 INVERT the mask; 6:5 bytes a pixel: 0, 1, 2 for 1, 2, 4; 7 WAIT for the
//                beam to be off the lines of BEAM before starting; 8 IRQ when done
//                only with 4 bytes a pixel: MASK 3: a mask of one byte a pixel, its alpha (no pixels skipped);
//                9 MIX; 10 REORDER the source's bytes
//   0x78 BLEND   for MIX and REORDER. 7:0 OPACITY (255: as it is); 8: byte 3 of the source, or of COLOR, is its alpha;
//                23:16 the source's byte that becomes byte 0 of the pixel (17:16), byte 1, 2 and 3 (23:22)
// A row is at most 8,000 bytes; with MIX, 7,680. Addresses in main memory only (bits 27:0).
//
// MIX, each byte of a pixel with AROS's formula (its CPU version gives exactly the same picture), all
// divisions rounded down:    a = (257 * alpha * OPACITY + 32639) / 65536       (0 where a mask's bit is 0)
//                            byte = there + (257 * a * (source - there) + 32768) / 65536
// Byte 3 becomes 0. Where a is 0 nothing is written. With OPAQUE, BACK is what's "there".
//
// Source and destination may overlap (a window scrolled, or dragged): a row is always read before
// it's written, and she never reads more behind than she writes: go through the rows from the
// top if it moves up, from the bottom if it moves down (the last row's address, negative strides).
//
// The CPU's data cache is the driver's business: what the CPU wrote must be out of it before GO,
// and nothing of the rectangle may be in it (the CPU would go on seeing the old pixels).
//
// How she works. Two machines and a pipeline, with memories between them:
//   the PLANNER takes a job, works out each row (which 16-byte BEATS it touches, how far the
//      source and the mask are shifted against them), asks for the source's and the mask's
//      beats, and passes the row on to
//   the WRITER, which sends a beat a clock down
//   the PIPELINE: the source shifted into place, a bit of the mask for each byte, the colours,
//      which bytes to write. Then to the memory, with the request for them after them. To MIX, what's
//      there is read too (as the source is, a row ahead), and the pipeline is five steps longer.
// Everything goes to the memory in one queue, in order; so a read asked for after the job's last
// write comes back only when all of them are done: the FENCE. Its answer makes the job DONE.
//
// At 148.75 MHz there's time for about three small steps of logic between two flip-flops. So "is there
// room", "is there one more", "is it the last" are worked out a clock early and kept, and the queues
// have room to spare for what's decided meanwhile.
//
// The PLUG, her way to main memory (board: boards/tang_console/l2cache.v; lab: sim/common/machine.h):
//   b_req, b_we, b_at, b_n   n + 1 beats of 16 bytes from address bits 27:4, all in one block of 512
//                            bytes; taken where b_ready is 1
//   b_wvalid, b_wdata, b_wbe a write's beats, before its request, which bytes; b_wready: there's
//                            room for 16 more (she stops a few beats after it goes to 0)
//   b_rvalid, b_rdata        the reads' beats, in order; nobody can make them wait
// ============================================================================

`default_nettype none

module bella (
    input  wire         clk,
    input  wire         reset,
    // the register bus
    input  wire         req,
    input  wire [4:0]   reg_sel,
    input  wire         we,
    input  wire [31:0]  wdata,
    input  wire [3:0]   wstrb,
    output reg          ready,
    output reg  [31:0]  rdata,
    output reg          irq,
    input  wire [10:0]  y,                      // the line the beam is on (0..1124)
    // the plug
    output reg          b_req,
    output reg          b_we,
    output reg  [23:0]  b_at,
    output reg  [4:0]   b_n,
    input  wire         b_ready,
    output reg          b_wvalid,
    output reg  [127:0] b_wdata,
    output reg  [15:0]  b_wbe,
    input  wire         b_wready,
    input  wire         b_rvalid,
    input  wire [127:0] b_rdata
);
    localparam [31:0] ID = 32'h42454C4C;        // "BELL"

    // ========================================================================
    // The registers and the job queue: 8 places of 16 words; one of them is being written
    // ========================================================================
    reg  [31:0] jobs [0:127] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [3:0]  q_in, q_out;                    // places filled, and taken (they wrap)
    reg         q_some;                         // one is waiting (a flip-flop)
    wire [3:0]  q_n = q_in - q_out;
    reg  [15:0] done;
    reg         busy, irq_on, irq_set;

    // (a write waits a clock in flip-flops: the CPU's bus comes from far away)
    reg         w_on;
    reg  [4:0]  w_sel;
    reg  [31:0] w_d;
    always @(posedge clk) begin
        w_on  <= req && we && wstrb == 4'hF && !reset;
        w_sel <= reg_sel;
        w_d   <= wdata;
        if (w_on && w_sel[4]) jobs[{q_in[2:0], w_sel[3:0]}] <= w_d;
    end
    wire        go = w_on && w_sel == 5'h1D && q_n != 4'd7;

    // (a read waits a clock too)
    reg         r_on;
    reg  [1:0]  r_sel;
    reg         r_reg;                          // one of the first four
    always @(posedge clk) begin
        r_on  <= req && !reset;
        r_sel <= reg_sel[1:0];
        r_reg <= reg_sel[4:2] == 3'd0;
        ready <= r_on && !reset;
        case (r_sel)
            2'd0:    rdata <= {done, 8'd0, 4'd7 - q_n, 3'd0, busy};
            2'd1:    rdata <= {23'd0, irq_on, 7'd0, irq_set};
            2'd2:    rdata <= 32'd1;
            default: rdata <= ID;
        endcase
        if (!r_reg) rdata <= 32'd0;
        irq <= irq_on && irq_set;
    end

    // ========================================================================
    // The planner
    // ========================================================================
    localparam [3:0] P_IDLE = 4'd0, P_LOAD = 4'd1, P_BEAM = 4'd2, P_ROW0 = 4'd3, P_ROW1 = 4'd4, P_ROW2 = 4'd5,
                     P_MASK = 4'd6, P_SRC = 4'd7, P_PASS = 4'd8, P_DRAIN = 4'd9, P_FENCE = 4'd10, P_SKIP = 4'd11,
                     P_DST = 4'd12;
    reg  [3:0]  p;
    reg  [4:0]  l_n;                            // words asked of the queue
    reg         l_v0, l_v;                      // jq is word l_w
    reg  [3:0]  l_w0, l_w;
    reg  [31:0] jq0, jq;
    always @(posedge clk) begin jq0 <= jobs[{q_out[2:0], l_n[3:0]}]; jq <= jq0; end

    // the job
    reg  [27:0] dst, src;
    reg  [30:0] mba;                            // the mask's address, in bits
    reg  [15:0] dstr, sstr, mstr;
    reg  [11:0] width;
    reg  [11:0] rows;                           // still to plan
    reg  [31:0] color, back;
    reg  [15:0] pat [0:7];
    reg  [3:0]  pat_x;
    reg  [2:0]  pat_y, pat_h;                   // the row in the pattern, and its height - 1
    reg  [10:0] beam0, beam1;
    reg         from_mem, opaque, invert, wait_beam, irq_wanted;
    reg  [1:0]  masking;                        // 0 none, 1 memory, 2 pattern, 3 memory, a byte a pixel
    wire        mask_pat = masking == 2'd2, mask_mem = masking[0], mask_8 = masking == 2'd3;
    reg         mix, reorder, src_alpha;
    reg  [7:0]  opacity, order_in, order;       // order: which of the source's bytes, for each of a pixel's
    reg         there;                          // she reads what's there
    reg  [1:0]  px;                             // log2 of a pixel's bytes
    reg  [13:0] wbytes;
    reg  [5:0]  mstep;                          // the mask's bits for a beat
    reg         beam_off;                       // no need to wait for the beam (any more)
    always @(posedge clk) begin
        mstep    <= mask_8 ? 6'd32 : 6'd16 >> px;
        order    <= reorder ? order_in : 8'hE4;
        there    <= mix && !opaque;
        beam_off <= !wait_beam || y < beam0 || y > beam1;
    end

    // a row
    reg         s_odd;                          // the source lies differently in its beats
    reg  [13:0] endb;                           // the first byte's place in its beat + the row's bytes
    reg  [27:0] s_at;                           // the source byte that goes to the first beat's byte 0
    reg  [30:0] m_at;                           // ... and the mask's bit for it
    reg  [9:0]  nb;                             // beats to write
    reg  [10:0] ns;                             // ... of the source to read
    reg  [13:0] m_end;                          // bits of the mask, from its first beat's start
    reg  [6:0]  nm;                             // beats of the mask
    reg  [23:0] a_at;                           // asking: where, and beats left
    reg  [10:0] a_left;
    wire [4:0]  to_block = ~a_at[4:0];          // beats to the end of this block of 512 bytes, - 1
    wire        a_fits = a_left <= {6'd0, to_block} + 11'd1;
    // ... a clock later: the next request's length, whether it's the last
    reg         a_new, a_last;                  // a_new: a_at and a_left have just changed
    reg  [4:0]  a_n;                            // beats - 1
    reg  [5:0]  a_len;                          // beats
    always @(posedge clk) begin
        a_last <= a_fits;
        a_n    <= a_fits ? a_left[4:0] - 5'd1 : to_block;
        a_len  <= a_fits ? a_left[5:0] : {1'b0, to_block} + 6'd1;
    end

    // what's asked for, on its way to the plug
    localparam [1:0] K_SRC = 2'd0, K_MASK = 2'd1, K_FENCE = 2'd2, K_DST = 2'd3;
    reg         ask, ask_irq;
    reg  [1:0]  ask_k;
    reg  [23:0] ask_at;
    reg  [4:0]  ask_n;
    wire        ask_taken;
    // room for the answers
    reg  [10:0] s_free;                         // of the source memory's 1024 beats
    reg  [8:0]  m_free;                         // of the mask memory's 256
    reg  [9:0]  d_free;                         // of the 512 for what's there (a row: 481 at most, so the last
                                                //  request, 32 at most, always finds its room)
    reg         s_room, m_room, d_room, tags_room;  // for 32 more (two requests are at least two clocks apart)
    reg         ask_mask, ask_src, ask_dst;     // now: everything for it was there a clock ago
    always @(posedge clk) begin
        ask_mask <= p == P_MASK && !a_new && !ask && !ask_mask && m_room && tags_room && !reset;
        ask_src  <= p == P_SRC  && !a_new && !ask && !ask_src  && s_room && tags_room && !reset;
        ask_dst  <= p == P_DST  && !a_new && !ask && !ask_dst  && d_room && tags_room && !reset;
    end

    // the rows for the writer
    localparam D_W = 24 + 10 + 4 + 4 + 4 + 7 + 7 + 16;
    reg  [D_W-1:0] rowq [0:7] /* synthesis syn_ramstyle = "registers" */;
    reg  [3:0]  r_in, r_out;
    wire [3:0]  r_n = r_in - r_out;
    reg         r_room;                         // (a row takes the planner several clocks: a clock late is fine)
    // Everything the row reads must be on its way (!ask), so that its writes come after
    wire        pass = p == P_PASS && r_room && !ask;
    wire [15:0] pat_row = pat[pat_y];
    reg         rq_on;                          // the row, on its way into the queue
    reg  [D_W-1:0] rq_d;
    always @(posedge clk) begin
        r_room <= !r_n[3];
        rq_on  <= pass && !reset;
        if (rq_on) rowq[r_in[2:0]] <= rq_d;
        rq_d   <= {dst[27:4], nb, dst[3:0], endb[3:0], s_at[3:0],
                            mask_pat ? {3'd0, m_at[3:0]} : m_at[6:0], mask_mem ? nm : 7'd0, pat_row};
    end
    reg         writer_idle;                    // nothing on its way to the memory any more
    reg  [1:0]  settle;

    wire        row_done = pass;
    reg  [4:0]  skip_px;                        // the mask's bits for the first beat's pixels before the row's first
    always @(posedge clk) begin
        q_some <= q_n != 4'd0;
        l_v0 <= p == P_LOAD && !l_n[4];
        l_w0 <= l_n[3:0];
        l_v  <= l_v0;
        l_w  <= l_w0;
        a_new <= 1'b0;
        if (ask_taken) ask <= 1'b0;
        case (p)
            P_IDLE: begin
                l_n <= 5'd0;
                if (q_some) p <= P_LOAD;
            end
            P_LOAD: begin
                if (!l_n[4]) l_n <= l_n + 5'd1;
                if (l_v && l_w == 4'd15) begin
                    q_out <= q_out + 4'd1;
                    wbytes <= {2'd0, width} << px;
                    p <= rows == 12'd0 || width == 12'd0 ? P_DRAIN : P_BEAM;
                end
            end
            P_BEAM: if (beam_off) p <= P_SKIP;
            P_SKIP: begin skip_px <= mask_8 ? {dst[3:2], 3'd0} : {1'b0, dst[3:0] >> px}; p <= P_ROW0; end
            P_ROW0: begin
                endb <= {10'd0, dst[3:0]} + wbytes;
                s_at <= src - {24'd0, dst[3:0]};
                m_at <= (mask_pat ? {27'd0, pat_x} : mba) - {26'd0, skip_px};
                p    <= P_ROW1;
            end
            P_ROW1: begin
                nb    <= endb[13:4] + {9'd0, endb[3:0] != 4'd0};
                s_odd <= s_at[3:0] != 4'd0;
                p     <= P_ROW2;
            end
            P_ROW2: begin
                ns    <= {1'b0, nb} + {10'd0, s_odd};
                m_end <= {7'd0, m_at[6:0]} + ({4'd0, nb} << (mask_8 ? 3'd5 : 3'd4 - {1'b0, px}));
                a_at  <= m_at[30:7];
                a_left <= 11'd0;                // (not known yet: P_MASK takes it from m_end)
                a_new  <= 1'b1;
                p     <= mask_mem ? P_MASK : from_mem ? P_SRC : there ? P_DST : P_PASS;
                if (!mask_mem) begin
                    a_at   <= from_mem ? s_at[27:4] : dst[27:4];
                    a_left <= {1'b0, nb} + {10'd0, from_mem && s_odd};
                end
            end
            P_MASK:
                if (a_left == 11'd0) begin
                    a_left <= {4'd0, m_end[13:7]} + {10'd0, m_end[6:0] != 7'd0};
                    nm     <= m_end[13:7] + {6'd0, m_end[6:0] != 7'd0};
                    a_new  <= 1'b1;
                end else if (ask_mask) begin
                    ask <= 1'b1; ask_k <= K_MASK; ask_at <= a_at; ask_n <= a_n;
                    a_at   <= {a_at[23:5] + 19'd1, 5'd0};
                    a_left <= a_left - {5'd0, a_len};
                    a_new  <= 1'b1;
                    if (a_last) begin
                        a_at   <= from_mem ? s_at[27:4] : dst[27:4];
                        a_left <= from_mem ? ns : {1'b0, nb};
                        p      <= from_mem ? P_SRC : there ? P_DST : P_PASS;
                    end
                end
            P_SRC: if (ask_src) begin
                ask <= 1'b1; ask_k <= K_SRC; ask_at <= a_at; ask_n <= a_n;
                a_at   <= {a_at[23:5] + 19'd1, 5'd0};
                a_left <= a_left - {5'd0, a_len};
                a_new  <= 1'b1;
                if (a_last) begin
                    a_at   <= dst[27:4];
                    a_left <= {1'b0, nb};
                    p      <= there ? P_DST : P_PASS;
                end
            end
            P_DST: if (ask_dst) begin
                ask <= 1'b1; ask_k <= K_DST; ask_at <= a_at; ask_n <= a_n;
                a_at   <= {a_at[23:5] + 19'd1, 5'd0};
                a_left <= a_left - {5'd0, a_len};
                a_new  <= 1'b1;
                if (a_last) p <= P_PASS;
            end
            // Passed on only now: everything it reads has been asked for, so its writes come after
            P_PASS: if (row_done) begin
                rows  <= rows - 12'd1;
                dst   <= dst + {{12{dstr[15]}}, dstr};
                src   <= src + {{12{sstr[15]}}, sstr};
                mba   <= mba + {{12{mstr[15]}}, mstr, 3'd0};
                pat_y <= (pat_y + 3'd1) & pat_h;
                p     <= rows == 12'd1 ? P_DRAIN : P_SKIP;
                settle <= 2'd0;
            end
            P_DRAIN: begin                      // the writer is done with all of it?
                settle <= writer_idle && !ask ? settle + 2'd1 : 2'd0;
                if (settle == 2'd3) p <= P_FENCE;
            end
            P_FENCE: if (tags_room && !ask) begin
                ask <= 1'b1; ask_irq <= irq_wanted; ask_k <= K_FENCE; ask_at <= dst[27:4]; ask_n <= 5'd0;
                p   <= P_IDLE;
            end
            default: p <= P_IDLE;
        endcase
        if (l_v) case (l_w)
            4'h0: dst <= jq[27:0];
            4'h1: {sstr, dstr} <= jq;
            4'h2: begin width <= jq[11:0]; rows <= jq[27:16]; end
            4'h3: src <= jq[27:0];
            4'h4: color <= jq;
            4'h5: back <= jq;
            4'h6: mba <= {jq[27:0], 3'd0};
            4'h7: begin
                mstr  <= jq[15:0];
                mba[2:0] <= jq[18:16];
                pat_x <= jq[19:16];
                pat_h <= {jq[25:24] == 2'd3, jq[25], jq[25:24] != 2'd0};
                pat_y <= jq[22:20] & {jq[25:24] == 2'd3, jq[25], jq[25:24] != 2'd0};
            end
            4'h8: {pat[1], pat[0]} <= jq;
            4'h9: {pat[3], pat[2]} <= jq;
            4'hA: {pat[5], pat[4]} <= jq;
            4'hB: {pat[7], pat[6]} <= jq;
            4'hC: begin beam0 <= jq[10:0]; beam1 <= jq[26:16]; end
            4'hD: begin
                from_mem <= jq[0]; masking <= jq[2:1]; opaque <= jq[3]; invert <= jq[4];
                px <= jq[6:5]; wait_beam <= jq[7]; irq_wanted <= jq[8];
                mix <= jq[9]; reorder <= jq[10];
            end
            4'hE: begin opacity <= jq[7:0]; src_alpha <= jq[8]; order_in <= jq[23:16]; end
            default: ;
        endcase
        if (reset) begin p <= P_IDLE; q_some <= 1'b0; q_out <= 4'd0; ask <= 1'b0; l_v0 <= 1'b0; l_v <= 1'b0; settle <= 2'd0; end
    end

    // ========================================================================
    // To the plug: the writes' requests first, then what the planner asks for
    // ========================================================================
    reg  [28:0] wrq [0:15] /* synthesis syn_ramstyle = "registers" */;        // {n, at}
    reg  [4:0]  wq_in, wq_out;
    wire [4:0]  wq_n = wq_in - wq_out;
    reg         wq_some;
    reg         h_ok;                           // the first one, in flip-flops
    reg  [28:0] h;
    wire        port_free = !b_req || b_ready;
    wire        send_w = port_free && h_ok;
    assign      ask_taken = port_free && !h_ok && ask;
    always @(posedge clk) begin
        if (port_free) begin
            b_req <= send_w || ask_taken;
            b_we  <= send_w;
            {b_n, b_at} <= h_ok ? h : {ask_n, ask_at};
        end
        if (send_w) h_ok <= 1'b0;
        wq_some <= wq_n != 5'd0;               // (true again by the time h is free again)
        if (!h_ok && wq_some) begin h_ok <= 1'b1; h <= wrq[wq_out[3:0]]; wq_out <= wq_out + 5'd1; end
        if (reset) begin b_req <= 1'b0; h_ok <= 1'b0; wq_some <= 1'b0; wq_out <= 5'd0; end
    end

    // What the answers are, in order
    reg  [8:0]  tags [0:31] /* synthesis syn_ramstyle = "registers" */;       // {n = 0, irq, kind, n}
    reg  [5:0]  t_in, t_out;
    wire [5:0]  t_n = t_in - t_out;
    reg         tw_on;                          // (written a clock later)
    reg  [4:0]  tw_at;
    reg  [8:0]  tw_d;
    reg  [8:0]  tag;                            // the first one: n counts down, bit 8: this beat is its last
    reg         tag_new;                        // none of its beats have come yet (nor, perhaps, the tag itself)
    reg  [5:0]  t_next;                         // t_out + 1
    reg         rv;                             // (the answers through flip-flops)
    reg  [127:0] rd0, rd;
    wire        t_end = rv && tag[8];
    reg         rv_src, rv_mask, rv_dst, rv_fence, rv_irq;
    always @(posedge clk) begin
        rv  <= b_rvalid && !reset;
        rd0 <= b_rdata;
        rd  <= rd0;
        rv_src   <= rv && tag[6:5] == K_SRC;
        rv_mask  <= rv && tag[6:5] == K_MASK;
        rv_dst   <= rv && tag[6:5] == K_DST;
        rv_fence <= rv && tag[6:5] == K_FENCE;
        rv_irq   <= tag[7];
        tags_room <= t_n < 6'd27;
        tw_on <= ask_taken;
        tw_at <= t_in[4:0];
        tw_d  <= {ask_n == 5'd0, ask_irq, ask_k, ask_n};
        if (tw_on) tags[tw_at] <= tw_d;
        if (ask_taken) t_in <= t_in + 6'd1;
        if (t_end)        begin tag <= tags[t_next[4:0]]; tag_new <= 1'b1; end
        else if (rv)      begin tag[4:0] <= tag[4:0] - 5'd1; tag[8] <= tag[4:0] == 5'd1; tag_new <= 1'b0; end
        else if (tag_new) tag <= tags[t_out[4:0]];
        if (t_end) begin t_out <= t_next; t_next <= t_next + 6'd1; end
        // a job done
        if (rv_fence) done <= done + 16'd1;
        if (w_on && w_sel == 5'h01) begin irq_on <= w_d[8]; if (w_d[0]) irq_set <= 1'b0; end
        if (rv_fence && rv_irq) irq_set <= 1'b1;
        if (go) q_in <= q_in + 4'd1;
        busy <= go || q_n != 4'd0 || p != P_IDLE || ask || t_n != 6'd0;
        if (reset) begin
            t_in <= 6'd0; t_out <= 6'd0; t_next <= 6'd1; tw_on <= 1'b0; rv_src <= 1'b0; rv_mask <= 1'b0; rv_dst <= 1'b0; rv_fence <= 1'b0; tag_new <= 1'b1; done <= 16'd0; q_in <= 4'd0;
            irq_on <= 1'b0; irq_set <= 1'b0; busy <= 1'b0;
        end
    end

    // ========================================================================
    // The source's and the mask's memories
    // ========================================================================
    reg  [127:0] smem [0:1023] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [127:0] sq;
    reg  [9:0]   s_wa, s_ra;
    reg  [10:0]  s_have;                        // beats that came and aren't taken yet
    reg          s_some;                        // ... there are some; or none are needed
    wire         take_s, launch;
    always @(posedge clk) begin
        if (rv_src) smem[s_wa] <= rd;
        sq <= smem[s_ra];
        if (rv_src) s_wa <= s_wa + 10'd1;
        if (take_s) s_ra <= s_ra + 10'd1;
        s_have <= s_have + {10'd0, rv_src} - {10'd0, take_s};
        s_some <= !from_mem || s_have > 11'd1 || rv_src || (s_have[0] && !take_s);
        s_free <= s_free + {10'd0, take_s} - (ask_src ? {5'd0, a_len} : 11'd0);
        s_room <= s_free[10:5] != 6'd0;
        if (reset) begin s_some <= 1'b0; s_wa <= 10'd0; s_ra <= 10'd0; s_have <= 11'd0; s_free <= 11'd1024; end
    end
    // What's there, for MIX (three bytes of each pixel): a beat is counted as taken when the writer starts it,
    // and read four steps later
    reg  [95:0]  dmem [0:511] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [95:0]  dq;
    reg  [8:0]   d_wa, d_ra;
    reg  [9:0]   d_have;
    reg          d_some;
    wire         take_d, read_d;
    always @(posedge clk) begin
        if (rv_dst) dmem[d_wa] <= {rd[119:96], rd[87:64], rd[55:32], rd[23:0]};
        dq <= dmem[d_ra];
        if (rv_dst) d_wa <= d_wa + 9'd1;
        if (read_d) d_ra <= d_ra + 9'd1;
        d_have <= d_have + {9'd0, rv_dst} - {9'd0, take_d};
        d_some <= !there || d_have > 10'd1 || rv_dst || (d_have[0] && !take_d);
        d_free <= d_free + {9'd0, take_d} - (ask_dst ? {4'd0, a_len} : 10'd0);
        d_room <= d_free[9:5] != 5'd0;
        if (reset) begin d_some <= 1'b0; d_wa <= 9'd0; d_ra <= 9'd0; d_have <= 10'd0; d_free <= 10'd512; end
    end
    // The mask: four memories of 32 bits, so that two neighbouring words can be read at once,
    // wherever they are. The pixels' order made simple: the leftmost one is a word's bit 31.
    reg  [7:0]   m_wa, m_ra;                    // m_ra: the writer's row starts here
    reg  [8:0]   m_have;
    reg  [6:0]   m_drop;                        // beats the writer gives back
    reg  [13:0]  mpos;                          // the next beat's first pixel, in bits from there
    wire [7:0]   mbeat = m_ra + {1'b0, mpos[13:7]};
    wire [31:0]  mq [0:3];
    genvar g;
    generate
        for (g = 0; g < 4; g = g + 1) begin : mbank
            reg [31:0] mem [0:255] /* synthesis syn_ramstyle = "block_ram" */;
            reg [31:0] q;
            /* verilator lint_off CMPCONST */
            wire [7:0] ra = mbeat + {7'd0, g[1:0] < mpos[6:5]};      // (the words before it: of the next beat)
            /* verilator lint_on CMPCONST */
            always @(posedge clk) begin
                if (rv_mask) mem[m_wa] <= {rd[32*g +: 8], rd[32*g + 8 +: 8], rd[32*g + 16 +: 8], rd[32*g + 24 +: 8]};
                q <= mem[ra];
            end
            assign mq[g] = q;
        end
    endgenerate
    always @(posedge clk) begin
        if (rv_mask) m_wa <= m_wa + 8'd1;
        m_ra   <= m_ra + {1'b0, m_drop};
        m_have <= m_have + {8'd0, rv_mask} - {2'd0, m_drop};
        m_free <= m_free + {2'd0, m_drop} - (ask_mask ? {3'd0, a_len} : 9'd0);
        m_room <= m_free[8:5] != 4'd0;
        if (reset) begin m_wa <= 8'd0; m_ra <= 8'd0; m_have <= 9'd0; m_free <= 9'd256; end
    end

    // ========================================================================
    // The writer
    // ========================================================================
    reg          w;                             // a row is being written
    reg          w_wait;                        // (its mask isn't here yet; or the row before still gives its beats back)
    reg  [23:0]  d_at;
    reg  [9:0]   d_n;                           // beats left
    reg  [3:0]   d_first, d_last, d_sh;
    reg  [6:0]   d_nm;
    reg  [15:0]  d_pat;
    reg          head, pre;                     // the row's first beat; a source beat to read before it
    reg  [4:0]   seg;                           // beats since the last request
    reg          d_one;                         // d_n is 1
    reg          w_room;                        // for this beat, and all those in the pipeline
    wire         row_end = d_one && !pre;
    assign       launch = w && !w_wait && w_room && s_some && d_some;
    assign       take_s = launch && from_mem;
    assign       take_d = launch && !pre && there;
    wire         block_end = row_end || d_at[4:0] == 5'd31;

    reg          v1, v2, v3, v4, v5;            // the pipeline's steps: something in it
    reg          v_mix;                         // ... or in the five more of MIX
    reg          row_ok;                        // the next row, out of the queue
    reg          r_some;                        // (one is in there: a flip-flop)
    reg  [D_W-1:0] row;
    always @(posedge clk) begin
        writer_idle <= !w && !rq_on && !row_ok && r_n == 4'd0 && !v1 && !v2 && !v3 && !v4 && !v5 && !v_mix && !b_wvalid &&
                       wq_n == 5'd0 && !h_ok;
        w_room <= b_wready && !wq_n[3] && !wq_n[4] && !(mix && wq_n[2]);     // (the longer pipeline needs more room)
        m_drop <= 7'd0;
        if (w_wait && m_drop == 7'd0) w_wait <= m_have < {2'd0, d_nm};
        if (launch) begin
            pre <= 1'b0;
            if (!pre) begin
                head <= 1'b0;
                d_n  <= d_n - 10'd1;
                d_one <= d_n == 10'd2;
                d_at <= d_at + 24'd1;
                seg  <= block_end ? 5'd0 : seg + 5'd1;
                mpos <= mpos + {8'd0, mstep};
            end
            if (row_end) begin w <= 1'b0; m_drop <= d_nm; end
        end
        if ((!w || (launch && row_end)) && row_ok) begin
            {d_at, d_n, d_first, d_last, d_sh} <= row[D_W-1 -: 46];
            mpos   <= {7'd0, row[29:23]};
            d_nm   <= row[22:16];
            d_pat  <= row[15:0];
            pre    <= from_mem && row[33:30] != 4'd0;
            head   <= 1'b1;
            seg    <= 5'd0;
            w      <= 1'b1;
            w_wait <= mask_mem;
            d_one  <= row[51:42] == 10'd1;
            row_ok <= 1'b0;
        end
        r_some <= r_n != 4'd0;                 // (true again by the time `row` is free again)
        if (!row_ok) row <= rowq[r_out[2:0]];
        if (!row_ok && r_some) begin
            row_ok <= 1'b1;
            r_out  <= r_out + 4'd1;
        end
        if (rq_on) r_in <= r_in + 4'd1;
        if (reset) begin row_ok <= 1'b0; r_some <= 1'b0; w <= 1'b0; w_wait <= 1'b0; m_drop <= 7'd0; r_in <= 4'd0; r_out <= 4'd0; end
    end

    // ========================================================================
    // The pipeline
    // ========================================================================
    // 1: the memories read. 2: their words in flip-flops, two of the mask's chosen. 3, 4: the
    // source and the mask shifted into place, in two steps each. 5: a bit of the mask for each
    // byte. 6: the bytes.
    reg          e1, e2, e3, e4, e5;            // a beat to write (else only a source beat to remember)
    reg  [15:0]  be1, be2, be3, be4, be5;       // the row's edges: the bytes that belong to it
    reg          r1, r2, r3, r4, r5;            // the last beat of a request
    reg  [28:0]  rq1, rq2, rq3, rq4, rq5;
    reg  [3:0]   sh1, sh2;
    reg  [1:0]   sh3;
    reg  [6:0]   mp1;
    reg  [4:0]   mp2;
    reg  [15:0]  pt1;
    reg  [127:0] s2, s2_old, s4, s5;
    reg  [151:0] s3;
    reg  [63:0]  m2;
    reg  [22:0]  m3;
    reg  [2:0]   mp3;
    reg  [15:0]  m4, m5;
    reg  [31:0]  a3, a4, a5;                    // a mask of bytes: the alphas of 4 pixels, the first in 31:24
    reg          v6, v7, v8, v9, v10;          // (steps 6 to 10: MIX, further down)
    reg          r6, r7, r8, r9, r10;
    reg  [15:0]  be6, be7, be8, be9, be10;
    reg  [28:0]  rq6, rq7, rq8, rq9, rq10;
    wire [127:0] x10;
    wire [15:0]  from_first = 16'hFFFF << d_first;
    wire [15:0]  to_last    = d_last == 4'd0 ? 16'hFFFF : ~(16'hFFFF << d_last);
    wire [31:0]  word0 = mq[mp1[6:5]], word1 = mq[mp1[6:5] + 2'd1];
    /* verilator lint_off UNUSEDSIGNAL */
    wire [255:0] pair = sh2 == 4'd0 ? {128'd0, s2} : {s2, s2_old};
    wire [255:0] pair_by_words = pair >> {sh2[3:2], 5'd0};
    wire [63:0]  mask_by_bytes = m2 << {mp2[4:3], 3'd0};
    wire [22:0]  mask_by_bits = m3 << mp3;
    wire [151:0] by_bytes = s3 >> {sh3, 3'd0};
    /* verilator lint_on UNUSEDSIGNAL */
    integer i;
    always @(posedge clk) begin
        v1  <= launch;
        e1  <= launch && !pre;
        be1 <= (head ? from_first : 16'hFFFF) & (row_end ? to_last : 16'hFFFF);
        r1  <= block_end;
        rq1 <= {seg, d_at - {19'd0, seg}};
        sh1 <= d_sh; mp1 <= mpos[6:0]; pt1 <= d_pat;

        v2 <= v1; e2 <= e1; be2 <= be1; r2 <= r1; rq2 <= rq1; sh2 <= sh1; mp2 <= mp1[4:0];
        if (v1) begin s2 <= sq; s2_old <= s2; end
        m2 <= mask_pat ? {4{pt1}} : {word0, word1};

        v3 <= v2; e3 <= e2; be3 <= be2; r3 <= r2; rq3 <= rq2; sh3 <= sh2[1:0]; mp3 <= mp2[2:0];
        s3 <= pair_by_words[151:0];
        m3 <= mask_by_bytes[63:41];
        a3 <= mask_by_bytes[63:32];

        v4 <= v3; e4 <= e3; be4 <= be3; r4 <= r3; rq4 <= rq3;
        s4 <= from_mem ? by_bytes[127:0] : {4{color}};
        m4 <= mask_by_bits[22:7];
        a4 <= a3;

        v5 <= v4; e5 <= e4; be5 <= be4; r5 <= r4; rq5 <= rq4;
        for (i = 0; i < 16; i = i + 1) s5[8*i +: 8] <= s4[32*(i / 4) + 8*order[2*(i % 4) +: 2] +: 8];
        a5 <= a4 ^ {32{invert}};
        for (i = 0; i < 16; i = i + 1)
            m5[i] <= masking == 2'd0 || mask_8 || (invert ^ (px == 2'd0 ? m4[15 - i] : px == 2'd1 ? m4[15 - i / 2] : m4[15 - i / 4]));

        b_wvalid <= mix ? v10 : v5 && e5;
        for (i = 0; i < 16; i = i + 1) b_wdata[8*i +: 8] <= mix ? x10[8*i +: 8] : m5[i] ? s5[8*i +: 8] : back[8*(i % 4) +: 8];
        b_wbe <= mix ? be10 : be5 & (m5 | {16{opaque}});
        if (mix ? v10 && r10 : v5 && e5 && r5) begin
            wrq[wq_in[3:0]] <= mix ? rq10 : rq5;
            wq_in <= wq_in + 5'd1;
        end
        if (reset) begin
            v1 <= 1'b0; v2 <= 1'b0; v3 <= 1'b0; v4 <= 1'b0; v5 <= 1'b0; b_wvalid <= 1'b0; wq_in <= 5'd0;
        end
    end

    // MIX: five steps more, 4 pixels side by side. 6: the source, what's there, the alpha. 7: alpha x OPACITY;
    // source - there. 8: the alpha rounded. 9: alpha x difference. 10: added to what was there.
    // (257 x a byte is the byte twice, side by side: nothing to multiply.)
    wire [3:0]   seen;                          // the pixels whose alpha isn't 0
    assign       read_d = v4 && e4 && there;
    always @(posedge clk) begin
        v_mix <= v5 || v6 || v7 || v8 || v9;    // (one of v6..v10 is 1)
        v6 <= mix && v5 && e5; v7 <= v6; v8 <= v7; v9 <= v8; v10 <= v9;
        r6 <= r5; r7 <= r6; r8 <= r7; r9 <= r8; r10 <= r9;
        rq6 <= rq5; rq7 <= rq6; rq8 <= rq7; rq9 <= rq8; rq10 <= rq9;
        be6 <= be5; be7 <= be6; be8 <= be7; be9 <= be8;
        be10 <= be9 & {{4{seen[3] || opaque}}, {4{seen[2] || opaque}}, {4{seen[1] || opaque}}, {4{seen[0] || opaque}}};
        if (reset) begin v_mix <= 1'b0; v6 <= 1'b0; v7 <= 1'b0; v8 <= 1'b0; v9 <= 1'b0; v10 <= 1'b0; end
    end
    generate
        for (g = 0; g < 4; g = g + 1) begin : pixel
            reg  [7:0]  al6, al8;
            reg  [23:0] al7;
            /* verilator lint_off UNUSEDSIGNAL */
            wire [23:0] al7r = al7 + 24'd32639;
            /* verilator lint_on UNUSEDSIGNAL */
            reg         seen9;
            always @(posedge clk) begin
                al6   <= !m5[4*g] ? 8'd0 : mask_8 ? a5[31 - 8*g -: 8] : src_alpha ? s5[32*g + 24 +: 8] : 8'hFF;
                al7   <= {al6, al6} * opacity;
                al8   <= al7r[23:16];
                seen9 <= al8 != 8'd0;
            end
            assign seen[g] = seen9;
            genvar c;
            for (c = 0; c < 3; c = c + 1) begin : channel
                reg  [7:0]         s6, d6, d7, d8, d9, x;
                reg  signed [16:0] df7, df8;    // 257 x (source - there)
                reg  signed [25:0] t9;
                /* verilator lint_off UNUSEDSIGNAL */
                wire signed [25:0] sum = t9 + $signed({2'b00, d9, 16'h8000});
                /* verilator lint_on UNUSEDSIGNAL */
                always @(posedge clk) begin
                    s6  <= s5[32*g + 8*c +: 8];
                    d6  <= opaque ? back[8*c +: 8] : dq[24*g + 8*c +: 8];
                    df7 <= $signed({1'b0, s6, s6}) - $signed({1'b0, d6, d6});
                    d7  <= d6; d8 <= d7; d9 <= d8;
                    df8 <= df7;
                    t9  <= df8 * $signed({1'b0, al8});
                    x   <= sum[23:16];
                end
                assign x10[32*g + 8*c +: 8] = x;
            end
            assign x10[32*g + 24 +: 8] = 8'd0;
        end
    endgenerate
endmodule

`default_nettype wire
