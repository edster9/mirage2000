// ============================================================================
// Mirage 2000 — mira.v: Mira, the system controller, version 1: chip RAM
// ============================================================================
// Mira ("Memory Interface and Request Arbiter") owns the chip RAM: the memory
// the custom chips can reach (screens now; copper lists, blitter work, sound
// and textures later). The chips and the CPU don't touch it themselves: each
// is a CUSTOMER of Mira, and Mira decides whose turn it is.
//
// Version 1 has two customers:
//   the CPU   through the register bus (0xE800_0000 .. 0xE9FF_FFFF: 32 MB):
//             one access at a time; `ready` when it's done
//   Iris      a read STREAM: Iris asks for words (s_req + s_word, taken on a
//             clock where s_ready is 1), the answers come back in order,
//             whenever the memory gives them
//
// and one way out: the CHIP RAM PLUG (cr_*), Mira's edge of the computer.
// What's on the other side isn't Mira's business:
//   on the board  an SDRAM controller in the board's wrapper, driving the
//                 SDRAM module's pins (Sipeed's Tang SDRAM: Winbond W9825G6KH)
//   in the lab    the lab bench's model of the same memory (sim/common/sdram.h)
//
// The plug, clock by clock:
//   cr_req   Mira has a request (cr_we, cr_addr, cr_wdata, cr_wstrb): held
//            until it's taken, at a clock edge where cr_ready is 1
//   cr_ready the memory can take a request at this edge
//   cr_rvalid / cr_rdata   a read's answer, at one edge; answers come in the
//            ORDER the reads were taken, any number of clocks later
//   cr_addr is a WORD address (32 bits a word): 23 bits, 32 MB.
//
// Whose turn: Iris first, because a picture can't wait: a line not fetched in
// time shows garbage. But a busy screen can ask for words most of a line, so
// the CPU gets every CPU_EVERY-th turn when it's waiting (the CPU isn't shut out
// for a whole line). Writes are POSTED: the CPU goes on as soon as the plug has
// taken its write; the memory keeps the order, so a read after it sees it.
// Which customer each outstanding read belongs to waits in a small queue
// (TAGS reads at most in flight).
// ============================================================================

`default_nettype none

module mira #(
    parameter integer AW        = 23,           // chip RAM word address bits: 2^23 words = 32 MB
    parameter integer CPU_EVERY = 5,            // the CPU's turn: at least every 5th, when it waits
    parameter integer TAGS      = 16            // reads in flight (a power of 2)
) (
    input  wire          clk,
    input  wire          reset,
    // the CPU, through the register bus
    input  wire          req,                   // one clock: a request
    input  wire [AW-1:0] a_word,
    input  wire          we,
    input  wire [31:0]   wdata,
    input  wire [3:0]    wstrb,
    output reg           ready,                 // one clock: done (a read's word in rdata)
    output reg  [31:0]   rdata,
    // Iris's read stream
    input  wire          s_req,
    input  wire [AW-1:0] s_word,
    output wire          s_ready,               // s_req is taken at this edge
    output reg           s_valid,
    output reg  [31:0]   s_data,
    // the chip RAM plug
    output wire          cr_req,
    output wire          cr_we,
    output wire [AW-1:0] cr_addr,
    output wire [31:0]   cr_wdata,
    output wire [3:0]    cr_wstrb,
    input  wire          cr_ready,
    input  wire          cr_rvalid,
    input  wire [31:0]   cr_rdata
);

    // ---- the CPU's request, kept until it's taken ----
    reg          c_wait;                        // a CPU request is waiting for its turn
    reg          c_we;
    reg [AW-1:0] c_word;
    reg [31:0]   c_wdata;
    reg [3:0]    c_wstrb;
    reg [2:0]    iris_run;                      // Iris's turns in a row while the CPU waited

    // ---- which customer each read in flight belongs to (1 = the CPU) ----
    localparam integer TB = $clog2(TAGS);
    localparam integer TAGS_I   = TAGS;
    localparam integer LAST_I   = CPU_EVERY - 1;
    localparam [TB:0]  TAGS_N   = TAGS_I[TB:0];
    localparam [2:0]   CPU_LAST = LAST_I[2:0];
    reg  [TAGS-1:0] tag;
    reg  [TB-1:0]   t_in, t_out;
    reg  [TB:0]     t_count;
    reg             t_full;                     // (a flip-flop: t_count == TAGS, made with it)

    // ---- Iris's requests: a queue of two in front of the turn ----
    // Iris hands its requests here (s_ready: room, a flip-flop) and the turn below serves the
    // front one: Iris's logic and the turn's don't meet in one clock. (Board prep, Day 5: Iris's
    // next address hung off the turn's decision, too slow at 148.5 MHz.)
    reg          iq0_v, iq1_v;
    reg [AW-1:0] iq0_w, iq1_w;
    assign s_ready = !iq1_v;

    // ---- the turn ----
    reg  cpu_turn;                              // Iris has had its CPU_EVERY-1 turns (a flip-flop)
    wire cpu_due  = c_wait && (!iq0_v || cpu_turn);
    wire pick_cpu = cpu_due && (c_we || !t_full);             // a read needs a free tag
    wire pick_iris = iq0_v && !pick_cpu && !t_full;
    assign cr_req   = pick_cpu || pick_iris;
    assign cr_we    = pick_cpu ? c_we : 1'b0;
    assign cr_addr  = pick_cpu ? c_word : iq0_w;
    assign cr_wdata = c_wdata;
    assign cr_wstrb = pick_cpu ? c_wstrb : 4'b1111;
    wire s_push = s_req && s_ready;
    wire s_pop  = pick_iris && cr_ready;

    wire taken      = cr_req && cr_ready;
    wire took_read  = taken && !cr_we;
    wire answer_cpu = tag[t_out];
    wire [TB:0] t_count_n = t_count + {{TB{1'b0}}, took_read} - {{TB{1'b0}}, cr_rvalid};

    always @(posedge clk) begin
        ready   <= 1'b0;
        s_valid <= 1'b0;
        // (outside the reset: c_wait says whether these count; board day)
        if (req) begin c_we <= we; c_word <= a_word; c_wdata <= wdata; c_wstrb <= wstrb; end
        if (reset) begin
            c_wait <= 1'b0; iris_run <= 3'd0; cpu_turn <= 1'b0;
            iq0_v <= 1'b0; iq1_v <= 1'b0;
            t_in <= {TB{1'b0}}; t_out <= {TB{1'b0}}; t_count <= {(TB+1){1'b0}}; t_full <= 1'b0;
        end else begin
            // Iris's queue: the front one served (pop), a new one in (push)
            if (s_pop) begin
                if (iq1_v) begin
                    iq0_w <= iq1_w;
                    if (s_push) iq1_w <= s_word; else iq1_v <= 1'b0;
                end else if (s_push) begin
                    iq0_w <= s_word;
                end else begin
                    iq0_v <= 1'b0;
                end
            end else if (s_push) begin
                if (!iq0_v) begin iq0_v <= 1'b1; iq0_w <= s_word; end
                else        begin iq1_v <= 1'b1; iq1_w <= s_word; end
            end
            // a new CPU request (the CPU waits for `ready`, so there's never a second one)
            if (req) begin
                c_wait <= 1'b1;
            end
            // a request taken by the plug
            if (taken) begin
                if (pick_cpu) begin
                    c_wait <= 1'b0;
                    if (c_we) ready <= 1'b1;            // a write: posted, the CPU goes on
                end
                if (took_read) begin
                    t_in <= t_in + 1'b1;
                end
            end
            // (who it was: written whether one was taken or not. The free place is free; only when all are in use there's none)
            if (!t_full) tag[t_in] <= pick_cpu;
            // Iris's turns in a row while the CPU waits
            if (taken) begin
                iris_run <= pick_iris && c_wait ? iris_run + 3'd1 : 3'd0;
                cpu_turn <= pick_iris && c_wait && iris_run + 3'd1 >= CPU_LAST;
            end
            // an answer: to whoever asked
            if (cr_rvalid) begin
                t_out <= t_out + 1'b1;
                if (answer_cpu) begin
                    rdata <= cr_rdata; ready <= 1'b1;
                end else begin
                    s_data <= cr_rdata; s_valid <= 1'b1;
                end
            end
            t_count <= t_count_n;
            // full next: one more read in flight and none answered, from one short of full;
            // or full and nothing changed. (From the count as it IS, beside the turn logic, not
            // after it: board prep, Day 5. Exact: the count moves by one at most.)
            t_full  <= (took_read && !cr_rvalid && t_count == TAGS_N - 1'b1) ||
                       (t_full && !(cr_rvalid && !took_read));
        end
    end

endmodule
