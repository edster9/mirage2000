// ============================================================================
// Mirage 2000 — scan.v: the scanner: Iris's lines out of MAIN memory
// ============================================================================
// A screen can be in chip RAM (Mira's, word by word) or in the CPU's own main
// memory, where the CPU draws ten times faster (board day 2). Main memory gives
// its best in long pieces, so Iris asks for a whole LINE here, and this chip
// asks the MAIN MEMORY PLUG (mm_*) for the 512-byte blocks the line touches,
// keeps what comes, and hands Iris exactly the words she asked for, in order.
//
// The plug, this computer's edge towards the CPU's memory:
//   on the board  the scan port of the CPU's cache (boards/tang_console/l2cache.v)
//   in the lab    the lab bench's model of it (sim/common/machine.h)
//   mm_req, mm_at     a block of 512 bytes, please (its address, bits 27:9): held
//                     until it's taken, at a clock edge where mm_ready is 1
//   mm_valid, mm_data its 32 beats of 16 bytes, in order, blocks in the order asked;
//                     whenever they come: nobody can make them wait (there's always
//                     room: a line is 9 blocks at most, the buffer holds 16)
//
// Iris's side: l_req with l_start (a word address), l_words (1 to 1024) and l_tag,
// taken where l_ready is 1; then l_valid with a word at a time, and the line's tag
// again (l_rtag): she may have given up on that line by then, and knows it by it.
// One line at a time: the next is taken when all of this one's blocks have come.
// ============================================================================

`default_nettype none

module scan (
    input  wire         clk,
    input  wire         reset,
    // Iris's line requests, and the words
    input  wire         l_req,
    input  wire [27:2]  l_start,
    input  wire [10:0]  l_words,
    input  wire [2:0]   l_tag,
    output wire         l_ready,
    output reg          l_valid,
    output reg  [31:0]  l_data,
    output reg  [2:0]   l_rtag,
    // the main memory plug
    output reg          mm_req,
    output reg  [18:0]  mm_at,
    input  wire         mm_ready,
    input  wire         mm_valid,
    input  wire [127:0] mm_data
);
    reg         idle;
    assign      l_ready = idle;
    reg         begun;                          // a line was taken a clock ago: its sums are made
    reg  [10:0] span;                           // words from the first block's start to the line's end
    /* verilator lint_off UNUSEDSIGNAL */
    wire [10:0] span_up = span + 11'd127;       // (rounded up to whole blocks)
    /* verilator lint_on UNUSEDSIGNAL */
    reg  [3:0]  blocks;                         // still to ask for
    reg  [8:0]  beats;                          // the line's beats, all in all

    // ---- the buffer: 512 beats; a line starts at its beginning ----
    reg [127:0] mem [0:511] /* synthesis syn_ramstyle = "block_ram" */;
    reg [127:0] q, w_d;
    reg         w_en;
    reg  [8:0]  wa, ra;                         // beats in, and the one being read
    reg         have;                           // q is a beat that has come
    always @(posedge clk) begin
        w_en <= mm_valid && !reset;
        w_d  <= mm_data;
        if (w_en) mem[wa] <= w_d;
        q    <= mem[ra];
        have <= (ra < wa) && !idle && !begun;   // (as q: for the `ra` of a clock ago)
    end

    // ---- out: a beat is four words ----
    reg  [127:0] sh;
    reg  [2:0]   sh_n;                          // words left in it
    reg  [1:0]   skip;                          // words before the line's start, in the first beat
    reg  [10:0]  left;                          // words still to hand out
    reg          none_left, all_in, fresh;
    wire         load = have && !fresh && !none_left && sh_n[2:1] == 2'd0;    // (at most one word left)

    always @(posedge clk) begin
        l_valid   <= sh_n != 3'd0 && !none_left;
        l_data    <= sh[31:0];
        none_left <= left == 11'd0 || (left == 11'd1 && sh_n != 3'd0 && !none_left);
        if (sh_n != 3'd0) begin
            sh   <= {32'd0, sh[127:32]};
            sh_n <= sh_n - 3'd1;
            if (!none_left) left <= left - 11'd1;
        end
        fresh <= load;                          // (q and `have` are still the old beat's for a clock)
        if (load) begin
            sh   <= q >> {skip, 5'd0};
            sh_n <= 3'd4 - {1'b0, skip};
            skip <= 2'd0;
            ra   <= ra + 9'd1;
        end
        if (w_en) wa <= wa + 9'd1;

        // ---- asking for the blocks ----
        if (mm_req && mm_ready) begin
            mm_at  <= mm_at + 19'd1;
            blocks <= blocks - 4'd1;
            mm_req <= blocks != 4'd1;
        end
        begun <= 1'b0;
        if (begun) begin
            blocks <= span_up[10:7];
            beats  <= {span_up[10:7], 5'd0};
            mm_req <= 1'b1;
        end
        // ---- the line's end: every beat is here (also the ones after its last word) ----
        all_in <= !idle && !begun && wa == beats;
        if (all_in && none_left && !begun) idle <= 1'b1;
        if (idle && l_req) begin
            idle   <= 1'b0;
            begun  <= 1'b1;
            all_in <= 1'b0;
            mm_at  <= l_start[27:9];
            span   <= {4'd0, l_start[8:2]} + l_words;
            skip   <= l_start[3:2];
            ra     <= {4'd0, l_start[8:4]};
            wa     <= 9'd0;
            left   <= l_words;
            none_left <= 1'b0;
            sh_n   <= 3'd0;
            l_rtag <= l_tag;
        end
        if (reset) begin
            idle <= 1'b1; begun <= 1'b0; mm_req <= 1'b0; sh_n <= 3'd0; none_left <= 1'b1; all_in <= 1'b0;
            left <= 11'd0; fresh <= 1'b0; l_valid <= 1'b0; wa <= 9'd0; ra <= 9'd0; blocks <= 4'd0;
        end
    end
endmodule

`default_nettype wire
