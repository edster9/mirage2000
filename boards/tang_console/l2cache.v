// ============================================================================
// Mirage 2000 — a big cache between the CPU and the DDR3
// (boards/tang_console/l2cache.v)
// ============================================================================
// The A25 has 32 KB of cache for code and 32 KB for data. Everything else is in
// the DDR3, and through Gowin's own bridge each miss cost 1.8 us: ~1,400 of the
// CPU's clocks (measured: sw/drawbench, board day 2). This takes the bridge's
// place: a second-level cache of 256 KB in the FPGA's block RAM.
//
//   the CPU's data memory port (AHB, 64 bits)  ->  this  ->  Gowin's DDR3
//   controller (16 bytes a command), all on the controller's clock, 100 MHz
//
// The cache: lines of 64 bytes, 1,024 sets of 4 ways. An address:
//     27 ........ 16 | 15 ...... 6 |  5   |  4 3  | 2 1 0
//          tag       |     set     | half | word  | byte
// A HALF line, 32 bytes, is what the CPU's own caches ask for at a time, and what
// our data memory gives in one clock (32 byte lanes).
//
// Two machines:
//   F, the FRONT, speaks AHB. The half line being read sits in a read buffer
//      (rb): its 4 words go out one per clock. Written words gather in a write
//      buffer (wb): the CPU goes on, the cache takes them when the burst is over.
//   E, the ENGINE, does one half line at a time: look up the tags; there (a HIT):
//      read or write it. Not there (a MISS): choose a way to give up (the one not
//      used for longest, nearly: "pseudo-LRU"), fetch the new line, the wanted
//      half first, which goes to the CPU at once while the rest still comes; then,
//      if the old line was changed ("dirty"), write that back.
//
// Iris reads her picture through here too (the SCAN port), 512 bytes at a time (8 lines). What
// the CPU wrote may still be only in this cache, so the engine first looks the 8 lines up and
// writes the changed ones back to the DDR3 (they stay here, no longer "dirty"); then it asks
// the DDR3 for all 512 bytes in one go: 32 commands, a clock each. It doesn't wait for the
// answers: while they come, the CPU's accesses go on. (A picture never goes through the cache's
// own memory: it would push everything else out.) A true-colour desktop, 124 MB/s, takes the
// engine about 45 clocks for each 512 bytes: 11 % of its time.
//
// Bella, the blitter, has a port too: up to 512 bytes at a time, read or written, in the order she
// asks. Her pixels don't go through the cache either. For a read the lines the CPU changed are
// written back first, as for Iris; for a write they are too (she may write only some bytes of a
// line), and then the lines are thrown out: the DDR3 has the newer ones. Iris goes first, then
// what the CPU wrote, then the CPU's reads and Bella take turns.
//
// FETCHING AHEAD: who reads two half lines in a row will want the next ones too. Four STREAMS are
// remembered (where the next read of each would be); a read that comes just there asks for the line
// after the one that the next read is in: so the cache is up to two lines ahead. That line goes into one of four AHEAD buffers, from the DDR3 in the background (the
// engine only gives the commands), or from the cache if it's there. The front serves the CPU
// straight from these buffers. A line from the DDR3 moves into the cache when the engine has
// nothing better to do; until then a write to it waits.
// Tested by make test-l2 (sim/test/l2cache_test.cpp).
// ============================================================================

`default_nettype none

module l2cache (
    input  wire         clk,
    input  wire         rst,
    // the CPU (AHB; its other signals don't matter to us)
    /* verilator lint_off UNUSEDSIGNAL */
    input  wire [31:0]  haddr,                  // (256 MB: bits 27:0)
    /* verilator lint_on UNUSEDSIGNAL */
    input  wire [1:0]   htrans,                 // 0 IDLE, 1 BUSY, 2 NONSEQ, 3 SEQ
    input  wire         hwrite,
    input  wire [2:0]   hsize,                  // 0..3: 1, 2, 4, 8 bytes
    input  wire [2:0]   hburst,                 // 2: WRAP4
    input  wire [63:0]  hwdata,
    output reg          hreadyout,
    output wire [63:0]  hrdata,
    // the DDR3 controller: a command (and a write's data) is taken when m_en is 1
    input  wire         m_ready,                // it can take one now
    output wire         m_en,
    output wire         m_we,
    output wire [23:0]  m_addr,                 // in 16 bytes
    output wire [127:0] m_wdata,
    output wire [15:0]  m_wmask,                // 1: this byte stays as it is
    input  wire         m_rvalid,               // the reads' answers, in order
    input  wire [127:0] m_rdata,
    // the scan port: 512 bytes from s_at (address bits 27:9); held until s_take is 1; the 32
    // answers come in order, whenever the DDR3 gives them (the asker has room for them)
    input  wire         s_req,
    input  wire [18:0]  s_at,
    output reg          s_take,
    output wire         s_valid,
    output wire [127:0] s_data,                 // (Bella's answers too: b_valid says so)
    // Bella's port: b_n + 1 pieces of 16 bytes from b_at (address bits 27:4), all in one block of
    // 512 bytes; held until b_take is 1. A write's pieces come from a queue: b_have, taken by b_wtake
    input  wire         b_req,
    input  wire         b_we,
    input  wire [23:0]  b_at,
    input  wire [4:0]   b_n,
    output reg          b_take,
    input  wire         b_have,
    input  wire [127:0] b_wdata,
    input  wire [15:0]  b_wbe,
    output wire         b_wtake,
    output wire         b_valid
);
    // ---- The data: 32 byte lanes of 8 KB, {way, set, half} ------------------------------
    // (128 block RAMs, all over the chip: nearly all of a clock goes by on the way to them. So everything
    //  for them stops halfway, in flip-flops of each lane's own; the set and the way come in eight copies,
    //  each for four of the lanes. What's read is there two clocks after its address.)
    wire         d_half;
    reg  [9:0]   set_c [0:7] /* synthesis syn_preserve = 1 */;
    reg  [1:0]   way_c [0:7] /* synthesis syn_preserve = 1 */;
    reg  [31:0]  d_we;
    reg  [255:0] d_d;
    wire [255:0] d_q;
    genvar l;
    generate
        for (l = 0; l < 32; l = l + 1) begin : lane
            reg [7:0] mem [0:8191] /* synthesis syn_ramstyle = "block_ram" */;
            reg [7:0] q;
            reg [12:0] d_a /* synthesis syn_preserve = 1 */;
            reg        d_w /* synthesis syn_preserve = 1 */;
            reg [7:0]  d_i;
            always @(posedge clk) begin d_a <= {way_c[l / 4], set_c[l / 4], d_half}; d_w <= d_we[l]; d_i <= d_d[8*l +: 8]; end
            always @(posedge clk) if (d_w) mem[d_a] <= d_i; else q <= mem[d_a];
            assign d_q[8*l +: 8] = q;
        end
    endgenerate

    // ---- The tags: 4 x {valid, dirty, tag} for each set, and which way to give up next -----
    reg  [13:0]  tags0 [0:1023] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [13:0]  tags1 [0:1023] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [13:0]  tags2 [0:1023] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [13:0]  tags3 [0:1023] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [2:0]   lru   [0:1023] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [13:0]  tq0, tq1, tq2, tq3;
    reg  [2:0]   lq;
    wire [9:0]   t_ra;
    reg  [3:0]   t_we;
    reg          l_we;
    reg  [9:0]   t_wa;
    reg  [13:0]  t_d;
    reg  [2:0]   l_d;
    always @(posedge clk) begin
        tq0 <= tags0[t_ra]; tq1 <= tags1[t_ra]; tq2 <= tags2[t_ra]; tq3 <= tags3[t_ra]; lq <= lru[t_ra];
        if (t_we[0]) tags0[t_wa] <= t_d;
        if (t_we[1]) tags1[t_wa] <= t_d;
        if (t_we[2]) tags2[t_wa] <= t_d;
        if (t_we[3]) tags3[t_wa] <= t_d;
        if (l_we)    lru[t_wa]   <= l_d;
    end

    // ---- F: the front ------------------------------------------------------------------------
    localparam [1:0] F_RUN = 2'd0, F_CHECK = 2'd1, F_WAIT = 2'd2, F_AHEAD = 2'd3;
    reg  [1:0]   f;
    reg          dv, dw;                        // a data phase is on; a write
    reg  [27:0]  da;                            // its address ...
    reg  [1:0]   ds;                            // ... and size
    reg          rb_ok;
    reg  [22:0]  rb_at;                         // which half line (address bits 27:5)
    reg  [255:0] rb;
    reg          wb_ok;
    reg  [22:0]  wb_at;
    reg  [255:0] wb;
    reg  [31:0]  wb_be;
    wire         taking = f == F_RUN && dv && dw;                   // a written word arrives in this clock

    assign hrdata = rb[64 * da[4:3] +: 64];

    // The next word of a burst in the same half line: no need to look, no waiting
    // (everything but HTRANS, which comes late, is known from the word before: a burst can't change it)
    reg          dr;                            // the word after this one is in the same half line, if the burst goes on
    wire         same = dv && dr && htrans == 2'd3;

    // The bytes a transfer covers
    function [7:0] lanes(input [1:0] size, input [2:0] a);
        case (size)
            2'd0:    lanes = 8'h01 << a;
            2'd1:    lanes = 8'h03 << {a[2:1], 1'b0};
            2'd2:    lanes = 8'h0F << {a[2], 2'b00};
            default: lanes = 8'hFF;
        endcase
    endfunction

    wire [7:0]   ln = lanes(ds, da[2:0]);

    // ---- The ahead buffers: 4 lines, in block RAM, twice (the front and the engine each read one) ----
    reg  [3:0]   a_on;                          // the line in it (or on its way) is right
    reg  [3:0]   a_new;                         // ... and not in the cache yet
    reg  [3:0]   a_fly;                         // answers are still to come
    reg  [1:0]   a_got [0:3];                   // which halves are there
    reg  [21:0]  a_at  [0:3];                   // which line (address bits 27:6)
    reg  [127:0] af_lo [0:7] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [127:0] af_hi [0:7] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [127:0] ae_lo [0:7] /* synthesis syn_ramstyle = "block_ram" */;
    reg  [127:0] ae_hi [0:7] /* synthesis syn_ramstyle = "block_ram" */;
    wire         aw_lo, aw_hi;
    wire [2:0]   aw_a;
    wire [127:0] aw_dlo, aw_dhi;
    wire [1:0]   r_k;                           // the front's buffer
    wire [2:0]   ae_a;                          // the engine's buffer and half
    reg  [255:0] af_q, ae_q;
    always @(posedge clk) begin
        if (aw_lo) begin af_lo[aw_a] <= aw_dlo; ae_lo[aw_a] <= aw_dlo; end
        if (aw_hi) begin af_hi[aw_a] <= aw_dhi; ae_hi[aw_a] <= aw_dhi; end
        af_q <= {af_hi[{r_k, da[5]}], af_lo[{r_k, da[5]}]};
        ae_q <= {ae_hi[ae_a], ae_lo[ae_a]};
    end
    // the front's half line in there?
    wire [3:0]   r_m = {a_on[3] && a_at[3] == da[27:6], a_on[2] && a_at[2] == da[27:6],
                        a_on[1] && a_at[1] == da[27:6], a_on[0] && a_at[0] == da[27:6]};
    assign       r_k = {r_m[3] | r_m[2], r_m[3] | r_m[1]};
    wire         r_here = |(r_m & {a_got[3][da[5]], a_got[2][da[5]], a_got[1][da[5]], a_got[0][da[5]]});
    reg  [3:0]   w_m;                           // the write buffer's line in there? (a clock late: it has the time)
    wire         w_hold = |(w_m & a_new);       // ... and it has to go into the cache first

    // The streams
    reg          ev, ev2;                       // the CPU reads a new half line ...
    reg  [22:0]  ev_at;                         // ... this one
    reg  [3:0]   st_ok, st_m, st_want;
    /* verilator lint_off UNUSEDSIGNAL */
    reg  [22:0]  st_at [0:3];                   // where the next read would be
    /* verilator lint_on UNUSEDSIGNAL */
    reg  [1:0]   st_n;                          // the one to forget next
    reg          p_v, p_chk, p_have;            // a line to fetch ahead; looked for in the buffers; it's there
    reg  [21:0]  p_at;
    reg  [1:0]   a_n;                           // the buffer for it

    // ---- E: the engine -------------------------------------------------------------------------
    localparam [4:0] E_CLEAR = 5'd0, E_IDLE = 5'd1, E_TAG = 5'd2, E_READ = 5'd3, E_GIVE = 5'd4, E_WRITE = 5'd5,
                     E_MISS = 5'd6, E_FILL = 5'd7, E_BACK = 5'd8,
                     E_LOOK = 5'd9, E_NEXT = 5'd10, E_CTAG = 5'd11, E_CREAD = 5'd12, E_BURST = 5'd13, E_PICK = 5'd14,
                     E_AASK = 5'd15, E_ACOPY = 5'd16, E_APUT = 5'd17, E_ATAG = 5'd18,
                     E_THEN = 5'd19, E_CTHEN = 5'd20, E_SPARE = 5'd21;
    reg  [4:0]   e;
    reg          e_x;                           // a read the buffers answer: nothing to do
    reg          e_a, e_i;                      // it fetches ahead; it puts a line fetched ahead into the cache
    reg  [1:0]   e_k;                           // ... this buffer's
    reg  [3:0]   b_m;                           // Bella writes to these buffers' lines
    reg          e_w;                           // a write (of wb); else a read (to rb)
    reg  [22:0]  e_at;                          // the half line
    reg  [1:0]   way;                           // the way it's in, or will be
    reg          v_dirty;                       // the line given up has to be written back
    reg  [11:0]  v_tag;
    reg  [511:0] v;                             // ... and is kept here
    reg  [2:0]   n;                             // counts: victim halves read, or lines written back
    reg          half_at, v_ask, v_got;         // the half asked for; v_got: the data memory's answer is there
    reg          v_half, v_half0;               // (three clocks for each, one after the other)
    reg          v_two;                         // it's the second one
    reg  [2:0]   asked, came;                   // of the 4 pieces of the new line
    reg          given;                         // the front has its half
    reg          was_dirty;
    reg          was_hit;                       // (the tags' answer, kept: what follows from it waits for the next clock)
    reg          port;                          // the engine works for the scan port, or for Bella:
    reg          bella, p_we;                   //  for Bella; and she writes
    reg  [2:0]   look_to, look_at;              // the last of its lines; the one whose tags are here
    reg          look_end, look_v;
    reg  [7:0]   todo8;                         // which of them have to be written back, or thrown out, first
    reg  [4:0]   beat, b_left;                  // the piece's place in the block; pieces left - 1
    // Whose the DDR3's answers are, in order: {the ahead buffer, fetched ahead, Bella's, pieces - 1}.
    // After all of these: the front's.
    reg  [8:0]   ord [0:15] /* synthesis syn_ramstyle = "registers" */;
    reg  [3:0]   o_in, o_out;
    reg          o_w;                           // a new one, written a clock later
    reg  [8:0]   o_d;
    reg  [4:0]   o_at;                          // pieces of the first one that have come
    reg          o_some;                        // (there's one: a flip-flop)
    wire [8:0]   o_head = ord[o_out];
    wire         o_last = o_at == o_head[4:0];
    wire [3:0]   o_n = o_in - o_out;
    reg          o_room;
    wire         f_rvalid = m_rvalid && !o_some;                    // an answer for a new line
    assign       s_valid  = m_rvalid && o_some && !o_head[5] && !o_head[6];
    assign       b_valid  = m_rvalid && o_some && o_head[5];
    assign       s_data   = m_rdata;
    reg          a_valid;                       // (a clock late: which buffer takes a while to find out)
    reg  [1:0]   a_vk, a_vp;                    // the buffer; the piece
    reg  [127:0] a_vd;
    always @(posedge clk) begin
        a_valid <= m_rvalid && o_some && o_head[6] && !rst;
        a_vk <= o_head[8:7]; a_vp <= o_at[1:0]; a_vd <= m_rdata;
    end
    // into the ahead buffers: 16 bytes from the DDR3, or 32 from the cache (it waits if both come)
    wire         a_copy   = e == E_ACOPY && v_got && !a_valid;
    assign       aw_lo    = a_valid ? !a_vp[0] : a_copy;
    assign       aw_hi    = a_valid ?  a_vp[0] : a_copy;
    assign       aw_a     = a_valid ? {a_vk, a_vp[1]} : {e_k, half_at};
    assign       aw_dlo   = a_valid ? a_vd : d_q[127:0];
    assign       aw_dhi   = a_valid ? a_vd : d_q[255:128];
    assign       ae_a     = {e_k, came[0]};
    wire [3:0]   a_ready  = a_new & {&a_got[3], &a_got[2], &a_got[1], &a_got[0]};     // can go into the cache
    wire [9:0]   e_set = e_at[10:1];
    wire [11:0]  e_tag = e_at[22:11];

    // What to do next: the write buffer first, once it's complete, then the front's read
    // (a clock later if a tag is being written just now: the look-up would still see the old one)
    wire         idle = e == E_IDLE && t_we == 4'd0;
    // Iris before the CPU: a picture can't wait. But after each of her turns the CPU gets one, if
    // it's waiting (without that, a busy Iris stopped it for good: make test-l2).
    reg          s_last, b_last;                // the last turn was hers; the last but Iris's was Bella's
    wire         want_w = wb_ok && !taking;
    wire         rb_hit = rb_ok && rb_at == da[27:5];
    wire         want_r = !wb_ok && f == F_CHECK && !dw;
    wire         want_b = !wb_ok && b_req && !b_take && o_room;     // (after all the CPU wrote before)
    wire         go_s = idle && s_req && !s_take && o_room && !(s_last && (want_w || want_r || want_b));
    wire         go_w = idle && !go_s && want_w && !w_hold;
    wire         go_b = idle && !go_s && want_b && !(b_last && want_r);
    wire         go_r = idle && !go_s && !go_b && want_r;
    // With nothing else to do (or when a write waits for it): a line from the ahead buffers into the cache,
    // or the next line ahead. Which of them, E_SPARE decides, a clock later.
    wire         a_free = !a_new[a_n] && !a_fly[a_n];
    wire         want_i = a_ready != 4'd0;
    wire         want_a = p_v && p_chk && !p_have && a_free && o_room;
    wire         go_x = idle && !go_s && !go_b && !go_r && !go_w && (want_i || (want_a && !want_w));
    wire         go_i = e == E_SPARE && a_ready != 4'd0;
    wire         go_a = e == E_SPARE && a_ready == 4'd0 && p_v && p_chk && !p_have && a_free && o_room;
    wire [1:0]   i_k = a_ready[0] ? 2'd0 : a_ready[1] ? 2'd1 : a_ready[2] ? 2'd2 : 2'd3;
    /* verilator lint_off UNUSEDSIGNAL */
    wire [4:0]   b_end = b_at[4:0] + b_n;       // her last piece (its line: bits 4:2)
    /* verilator lint_on UNUSEDSIGNAL */
    assign       t_ra = e != E_IDLE ? e_set : wb_ok ? wb_at[10:1] : da[15:6];

    wire [3:0]   hit = {tq3[13] && tq3[11:0] == e_tag, tq2[13] && tq2[11:0] == e_tag,
                        tq1[13] && tq1[11:0] == e_tag, tq0[13] && tq0[11:0] == e_tag};
    wire [1:0]   hit_way = {hit[3] | hit[2], hit[3] | hit[1]};
    wire [1:0]   old_way = lq[0] ? {1'b1, lq[2]} : {1'b0, lq[1]};
    wire [13:0]  old_tag = old_way == 2'd0 ? tq0 : old_way == 2'd1 ? tq1 : old_way == 2'd2 ? tq2 : tq3;
    wire         hit_dirty = |(hit & {tq3[12], tq2[12], tq1[12], tq0[12]});
    // way w was used: point the "give up next" bits away from it
    function [2:0] used(input [2:1] b, input [1:0] w);
        used = w[1] ? {~w[0], b[1], 1'b0} : {b[2], ~w[0], 1'b1};
    endfunction

    // The data memory's address and what's written
    wire [1:0]   piece = {e_at[0] ^ came[1], came[0]};              // which 16 bytes of the line come now
    // (what's written waits a clock in flip-flops: 256 bits from two places. A look-up takes longer than that
    //  to come to its own read, so nothing overtakes it)
    reg          w_half;
    reg          w_on;
    always @(posedge clk) begin
        d_we   <= 32'd0;
        w_on   <= 1'b0;
        w_half <= e_at[0];
        d_d    <= wb;
        if (e == E_WRITE) begin d_we <= wb_be; w_on <= 1'b1; end
        else if (e == E_FILL) begin
            w_half <= piece[1];
            w_on   <= f_rvalid;
            d_d    <= {m_rdata, m_rdata};
            d_we   <= !f_rvalid ? 32'd0 : piece[0] ? 32'hFFFF0000 : 32'h0000FFFF;
        end else if (e == E_APUT) begin
            w_half <= came[1];                                      // (ae_q: the half asked for a clock ago)
            w_on   <= came != 3'd0;
            d_d    <= ae_q;
            d_we   <= {32{came != 3'd0}};
        end
    end
    assign       d_half = w_on ? w_half : half_at;

    // To the DDR3: the 4 reads of a new line, the wanted half first; or the 4 writes of the old one
    wire         reading = ((e == E_MISS && !e_i) || e == E_FILL || e == E_AASK) && !asked[2];
    wire         writing = e == E_BACK;
    wire         bursting = e == E_BURST;
    assign       m_en    = (reading || writing || (bursting && (!p_we || b_have))) && m_ready;
    assign       m_we    = writing || (bursting && p_we);
    assign       m_addr  = bursting ? {e_at[22:4], beat} : writing ? {v_tag, e_set, n[1:0]} : {e_at[22:1], e_at[0] ^ asked[1], asked[0]};
    assign       m_wdata = writing ? v[128 * n[1:0] +: 128] : b_wdata;
    assign       m_wmask = writing ? 16'd0 : ~b_wbe;
    assign       b_wtake = bursting && p_we && b_have && m_ready;

    // the lowest line of todo8
    reg [2:0] next_todo;
    always @(*) casez (todo8)
        8'b???????1: next_todo = 3'd0;
        8'b??????10: next_todo = 3'd1;
        8'b?????100: next_todo = 3'd2;
        8'b????1000: next_todo = 3'd3;
        8'b???10000: next_todo = 3'd4;
        8'b??100000: next_todo = 3'd5;
        8'b?1000000: next_todo = 3'd6;
        default:     next_todo = 3'd7;
    endcase

    integer i;
    always @(posedge clk) begin
        t_we <= 4'd0;
        l_we <= 1'b0;
        s_take <= 1'b0;
        b_take <= 1'b0;
        // the ports' answers: the first of `ord` is done with its last piece
        if (m_rvalid && o_some) begin
            o_at <= o_last ? 5'd0 : o_at + 5'd1;
            if (o_last) o_out <= o_out + 4'd1;
        end
        o_w <= 1'b0;
        if (o_w) begin ord[o_in] <= o_d; o_in <= o_in + 4'd1; end
        o_some <= o_n > {3'd0, m_rvalid && o_some && o_last};
        o_room <= o_n < 4'd12;
        if (a_valid && a_vp[0]) begin a_got[a_vk][a_vp[1]] <= 1'b1; if (a_vp[1]) a_fly[a_vk] <= 1'b0; end

        // ================ the streams ================
        ev <= 1'b0; ev2 <= ev;
        for (i = 0; i < 4; i = i + 1) st_m[i] <= st_ok[i] && st_at[i] == ev_at;
        if (ev2) begin
            for (i = 0; i < 4; i = i + 1) if (st_m[i] || (st_m == 4'd0 && st_n == i[1:0])) begin
                st_ok[i] <= 1'b1; st_at[i] <= ev_at + 23'd1; st_want[i] <= st_m[i];
            end
            if (st_m == 4'd0) st_n <= st_n + 2'd1;
        end
        // the next line ahead: is it in the buffers already?
        p_have <= |{a_on[3] && a_at[3] == p_at, a_on[2] && a_at[2] == p_at, a_on[1] && a_at[1] == p_at, a_on[0] && a_at[0] == p_at};
        p_chk  <= p_v;
        if (p_v) begin if (p_chk && p_have) p_v <= 1'b0; end
        else if (!ev2 && !p_chk) for (i = 0; i < 4; i = i + 1) if (st_want[i] && (st_want & ((4'd1 << i) - 4'd1)) == 4'd0) begin
            p_v <= 1'b1; p_at <= st_at[i][22:1] + 22'd1; st_want[i] <= 1'b0;
        end
        if (!a_free) a_n <= a_n + 2'd1;
        w_m <= a_on & {a_at[3] == wb_at[22:1], a_at[2] == wb_at[22:1], a_at[1] == wb_at[22:1], a_at[0] == wb_at[22:1]};

        // ================ the front ================
        case (f)
            F_RUN: begin                                            // hreadyout is 1: a data phase ends here,
                if (taking) begin                                   //  and an address phase is taken
                    for (i = 0; i < 4; i = i + 1) if (da[4:3] == i[1:0]) begin
                        wb[64 * i +: 64]  <= (wb[64 * i +: 64] & ~{{8{ln[7]}}, {8{ln[6]}}, {8{ln[5]}}, {8{ln[4]}},
                                                                   {8{ln[3]}}, {8{ln[2]}}, {8{ln[1]}}, {8{ln[0]}}})
                                             | (hwdata & {{8{ln[7]}}, {8{ln[6]}}, {8{ln[5]}}, {8{ln[4]}},
                                                          {8{ln[3]}}, {8{ln[2]}}, {8{ln[1]}}, {8{ln[0]}}});
                        wb_be[8 * i +: 8] <= wb_be[8 * i +: 8] | ln;
                    end
                    wb_ok <= 1'b1;
                end
                dv <= htrans[1];
                dw <= hwrite;                                       // (copied, transfer or not: only `dv` says
                da <= haddr[27:0];                                  //  that they mean something, and HTRANS comes late)
                ds <= hsize[1:0];
                dr <= hsize == 3'd3 && (hburst == 3'd2 || haddr[4:3] != 2'd3);
                if (htrans[1] && !same) begin f <= F_CHECK; hreadyout <= 1'b0; end
            end
            F_CHECK:
                if (dw) begin
                    if (!wb_ok) begin                               // the write buffer is free
                        wb_at <= da[27:5]; wb_be <= 32'd0;
                        rb_ok <= 1'b0;
                        f <= F_RUN; hreadyout <= 1'b1;
                    end
                end else if (!wb_ok) begin                          // (after all that was written before it)
                    if (rb_hit) begin f <= F_RUN; hreadyout <= 1'b1; end
                    else if (r_here) begin                          // from the ahead buffers
                        rb_ok <= 1'b1; rb_at <= da[27:5];   // (rb_ok now, not with the data:
                                                                    //  Bella may take it back in either clock)
                        f <= F_AHEAD;
                        ev <= 1'b1; ev_at <= da[27:5];
                    end else if (go_r && r_m == 4'd0) begin
                        rb_ok <= 1'b0; rb_at <= da[27:5]; f <= F_WAIT;
                        ev <= 1'b1; ev_at <= da[27:5];
                    end
                end
            F_AHEAD: begin rb <= af_q; f <= F_RUN; hreadyout <= 1'b1; end
            default: ;                                              // F_WAIT: the engine wakes us
        endcase

        // ================ the engine ================
        case (e)
            E_CLEAR: begin                                          // after a reset: every set empty
                t_we <= 4'hF; l_we <= 1'b1; t_d <= 14'd0; l_d <= 3'd0;
                t_wa <= t_wa + 10'd1;
                if (t_we[0] && t_wa == 10'h3FE) begin e <= E_IDLE; f <= F_RUN; hreadyout <= 1'b1; end
            end
            E_IDLE: begin                                           // (the tags are being read already)
                e_w <= wb_ok;
                e_at <= wb_ok ? wb_at : da[27:5];
                for (i = 0; i < 8; i = i + 1) set_c[i] <= wb_ok ? wb_at[10:1] : da[15:6];
                asked <= 3'd0; came <= 3'd0; given <= 1'b0;
                n <= 3'd0; half_at <= 1'b0; v_ask <= 1'b0; v_got <= 1'b0;
                todo8 <= 8'd0; look_v <= 1'b0; look_end <= 1'b0;
                look_to <= go_s ? 3'd7 : b_end[4:2];
                beat    <= go_s ? 5'd0 : b_at[4:0];
                b_left  <= go_s ? 5'd31 : b_n;
                port <= go_s || go_b; bella <= go_b; p_we <= go_b && b_we;
                if (go_s) s_last <= 1'b1; else if (go_w || go_b || go_r) s_last <= 1'b0;
                if (go_b) b_last <= 1'b1; else if (go_w || go_r) b_last <= 1'b0;
                if (go_s) begin
                    e_at   <= {s_at, 4'd0};
                    s_take <= 1'b1;
                    e      <= E_LOOK;
                end else if (go_b) begin
                    e_at   <= b_at[23:1];
                    b_take <= 1'b1;
                    if (b_we) rb_ok <= 1'b0;                        // (the read buffer is a copy as well)
                    e      <= E_LOOK;
                end else if (go_w || go_r) e <= E_TAG;
                e_x <= go_r && (r_m != 4'd0 || rb_hit);             // (for nothing: the front has it)
                e_a <= 1'b0; e_i <= 1'b0;
                if (go_w) a_on <= a_on & ~w_m;                      // (the buffer is a copy: old now)
                if (go_x) e <= E_SPARE;
            end
            E_SPARE: begin
                e_w  <= 1'b0;
                e_a  <= go_a;
                e_i  <= go_i;
                e_k  <= go_i ? i_k : a_n;
                e_at <= {go_i ? a_at[i_k] : p_at, 1'b0};
                e    <= go_i || go_a ? E_ATAG : E_IDLE;
                if (go_a) begin p_v <= 1'b0; a_n <= a_n + 2'd1; end
            end
            E_TAG: begin
                half_at   <= e_at[0];                               // (the half to read first)
                v_two     <= 1'b0;
                t_wa      <= e_set;
                l_we      <= 1'b1;
                l_d       <= used(lq[2:1], |hit ? hit_way : old_way);
                way       <= |hit ? hit_way : old_way;
                for (i = 0; i < 8; i = i + 1) way_c[i] <= |hit ? hit_way : old_way;
                was_dirty <= hit_dirty;
                v_dirty   <= old_tag[13] && old_tag[12];
                v_tag     <= old_tag[11:0];
                was_hit   <= |hit;
                e         <= E_THEN;
                if (e_x) begin l_we <= 1'b0; e <= E_IDLE; end
                if (e_a) begin
                    l_we       <= 1'b0;
                    a_on[e_k]  <= 1'b1;  a_at[e_k]  <= e_at[22:1];  a_got[e_k] <= 2'b00;
                end
            end
            E_THEN:                                                 // (a read: the address gets to the lanes meanwhile)
                if (e_a) e <= was_hit ? E_ACOPY : E_AASK;
                else     e <= !was_hit ? E_MISS : e_w ? E_WRITE : E_READ;
            // ---- fetching ahead ----
            E_ATAG: begin                                           // (its tags are being read)
                for (i = 0; i < 8; i = i + 1) set_c[i] <= e_set;
                e <= E_TAG;
            end
            E_AASK: begin                                           // the answers come when they come
                v_got <= 1'b1;
                if (!v_got) begin
                    o_w <= 1'b1; o_d <= {e_k, 1'b1, 1'b0, 5'd3};
                    a_new[e_k] <= 1'b1; a_fly[e_k] <= 1'b1;
                end
                if (m_ready && asked == 3'd3) e <= E_IDLE;
            end
            E_ACOPY: begin                                          // it's in the cache: copied, two halves
                v_ask <= 1'b1;
                v_got <= v_ask;
                if (a_copy) begin
                    a_got[e_k][half_at] <= 1'b1;
                    half_at <= 1'b1; v_ask <= 1'b0; v_got <= 1'b0;
                    if (half_at) e <= E_IDLE;
                end
            end
            E_APUT: begin                                           // into the cache: read, write, write
                came <= came + 3'd1;
                if (came[1]) begin
                    t_we[way]  <= 1'b1;
                    t_wa       <= e_set;
                    t_d        <= {2'b10, e_tag};
                    a_new[e_k] <= 1'b0;
                    e          <= v_dirty ? E_BACK : E_IDLE;
                end
            end
            E_READ: e <= E_GIVE;                                    // (the data comes out of them)
            E_GIVE: begin
                rb <= d_q; rb_ok <= 1'b1;
                f <= F_RUN; hreadyout <= 1'b1;
                e <= E_IDLE;
            end
            E_WRITE: begin                                          // wb goes in; the line is dirty now
                t_we[way] <= !was_dirty;
                t_wa      <= e_set;
                t_d       <= {2'b11, e_tag};
                wb_ok     <= 1'b0;
                e         <= v_dirty && given ? E_BACK : E_IDLE;    // ("given": this was a miss)
            end
            E_MISS: begin                                           // the old line out of the data memory, two halves
                half_at <= ~e_at[0];
                v_ask   <= 1'b1;
                v_got   <= v_ask;
                v_two   <= v_got;
                v_half0 <= half_at;
                v_half  <= v_half0;
                if (v_got) begin
                    if (v_half) v[511:256] <= d_q; else v[255:0] <= d_q;
                    if (v_two) e <= e_i ? E_APUT : E_FILL;
                end
                if (e_i && !v_dirty) e <= E_APUT;
            end
            E_FILL: if (f_rvalid) begin                             // the new line, 16 bytes at a time
                came <= came + 3'd1;
                if (!e_w && !came[1]) begin
                    if (came[0]) rb[255:128] <= m_rdata; else rb[127:0] <= m_rdata;
                    if (came[0]) begin rb_ok <= 1'b1; f <= F_RUN; hreadyout <= 1'b1; end
                end
                if (came == 3'd3) begin
                    t_we[way] <= 1'b1;
                    t_wa      <= e_set;
                    t_d       <= {2'b10, e_tag};
                    was_dirty <= 1'b0;
                    given     <= 1'b1;
                    e         <= e_w ? E_WRITE : v_dirty ? E_BACK : E_IDLE;
                end
            end
            E_BACK: if (m_en) begin                                 // the old line back to the DDR3
                n <= n + 3'd1;
                if (n == 3'd3) begin
                    if (port) begin                                 // the line stays, clean; or is thrown out
                        t_we[way] <= 1'b1;
                        t_wa      <= e_set;
                        t_d       <= {!p_we, 1'b0, e_tag};
                    end
                    e <= port ? E_PICK : E_IDLE;
                end
            end
            // ---- the ports' work ----
            E_LOOK: begin                                           // a line a clock; its tags come a clock later
                look_at <= e_at[3:1];
                look_v  <= !look_end;
                if (!look_end) e_at[3:1] <= e_at[3:1] + 3'd1;
                if (e_at[3:1] == look_to) look_end <= 1'b1;
                if (look_v) todo8[look_at] <= p_we ? |hit : hit_dirty;
                for (i = 0; i < 4; i = i + 1) b_m[i] <= p_we && a_at[i][21:3] == e_at[22:4];
                if (look_end && !look_v) e <= E_PICK;
            end
            E_PICK: begin                                           // the next one that needs something, or the pieces
                if (p_we) begin a_on <= a_on & ~b_m; a_new <= a_new & ~b_m; rb_ok <= 1'b0; end   // (old now)
                e_at[3:1] <= next_todo;
                half_at <= 1'b0; v_ask <= 1'b0; v_got <= 1'b0;
                todo8[next_todo] <= 1'b0;
                e <= todo8 == 8'd0 ? E_BURST : E_NEXT;
                if (todo8 == 8'd0 && !p_we) begin
                    o_w <= 1'b1;
                    o_d <= {3'b000, bella, b_left};
                end
            end
            E_NEXT: begin                                           // its tags are being read again
                for (i = 0; i < 8; i = i + 1) set_c[i] <= e_set;
                n <= 3'd0;
                e <= E_CTAG;
            end
            E_CTAG: begin                                           // the way it's in
                way   <= hit_way;
                for (i = 0; i < 8; i = i + 1) way_c[i] <= hit_way;
                v_tag <= e_tag;
                was_dirty <= hit_dirty;
                e     <= E_CTHEN;
            end
            E_CTHEN: begin
                e     <= was_dirty ? E_CREAD : E_PICK;
                if (!was_dirty) begin                               // not changed: only to be thrown out
                    t_we[way] <= 1'b1;
                    t_wa <= e_set;
                    t_d  <= 14'd0;
                end
            end
            E_CREAD: begin                                          // out of the data memory, as in E_MISS
                half_at <= 1'b1;
                v_ask   <= 1'b1;
                v_got   <= v_ask;
                v_half0 <= half_at;
                v_half  <= v_half0;
                if (v_got) begin
                    if (v_half) v[511:256] <= d_q; else v[255:0] <= d_q;
                    if (v_half) e <= E_BACK;
                end
            end
            E_BURST: if (m_en) begin
                beat   <= beat + 5'd1;
                b_left <= b_left - 5'd1;
                if (b_left == 5'd0) e <= E_IDLE;
            end
            default: e <= E_CLEAR;
        endcase
        if (reading && m_ready) asked <= asked + 3'd1;

        if (rst) begin
            f <= F_WAIT; e <= E_CLEAR; hreadyout <= 1'b0;
            t_wa <= 10'h3FF; t_we <= 4'd0; l_we <= 1'b0;
            s_take <= 1'b0; b_take <= 1'b0; port <= 1'b0; e_x <= 1'b0; s_last <= 1'b0; b_last <= 1'b0;
            o_in <= 4'd0; o_out <= 4'd0; o_at <= 5'd0; o_some <= 1'b0; o_room <= 1'b0;
            dv <= 1'b0; dr <= 1'b0; rb_ok <= 1'b0; wb_ok <= 1'b0; asked <= 3'd0;
            a_on <= 4'd0; a_new <= 4'd0; a_fly <= 4'd0; a_n <= 2'd0; w_m <= 4'd0;
            ev <= 1'b0; ev2 <= 1'b0; st_ok <= 4'd0; st_want <= 4'd0; st_n <= 2'd0; p_v <= 1'b0; p_chk <= 1'b0;
        end
    end
endmodule

`default_nettype wire
