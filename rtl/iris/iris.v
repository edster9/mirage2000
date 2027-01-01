// ============================================================================
// Mirage 2000 — iris.v: Iris, the display chip (version 1)
// ============================================================================
// Iris ("Image Raster and Integer Scaler") is Denise's successor: it turns a
// picture in memory into the 1920 x 1080 signal, pixel by pixel, in step
// with the beam. Version 1 shows ONE screen (more screens stacked, sprites,
// the copper come later), surrounded by a border color:
//
//   - any size (WIDTH x HEIGHT source pixels), at any place (POS) on the
//     1080p picture, scaled up by WHOLE numbers, x1 to x8 across and down
//     separately: 640 x 360 x3 fills the screen (the main game mode),
//     960 x 540 x2 (the desktop), 320 x 180 x6 ...
//   - chunky pixels: 1, 2, 4 or 8 bits each, looked up in a palette of 256
//     colors (24-bit), or 16 bits each, the color itself (RGB 5:6:5), or 32
//     bits each, the color itself (0x00RRGGBB: 16.7 million colors; Day 5)
//   - while it's switched off, whatever comes in on bg_* (the test pattern)
//     goes out
//
// Pixel order in memory: left to right = rising addresses; inside a byte, the
// leftmost pixel is in the HIGH bits (like the Amiga, VGA and BMP files); a
// 16-bit pixel is a little-endian halfword.
//
// Registers (0xEF04_0000; all readable, the Day 1 rule):
// CONTROL, BASE, STRIDE, SIZE, POS and SCALE take effect together, when the picture being
// drawn is finished (at VBLANK); at once while the screen is off. They read back what was written.
//   +0x00 CONTROL  bit 0 ENABLE; bits 6:4 DEPTH: 0 = 1 bit, 1 = 2, 2 = 4, 3 = 8
//                  (palette), 4 = 16 (RGB 5:6:5), 5 = 32 (0x00RRGGBB; at most
//                  1024 pixels a line: a line buffer)
//   +0x04 BASE     the screen's first byte (x4). Bit 31 = 0: in chip RAM, bits 24:2 its
//                  offset there. Bit 31 = 1: in the CPU's MAIN memory, bits 27:2 its
//                  address (board day 2: the desktop shown straight from where the CPU
//                  draws it. The CPU's data cache must be written back first!)
//   +0x08 STRIDE   bytes from one line to the next (x4; may be more than the
//                  line needs: a screen can be a window into a wider picture)
//   +0x0C SIZE     bits 11:0 WIDTH, bits 26:16 HEIGHT (source pixels)
//   +0x10 POS      bits 11:0 X, bits 26:16 Y: where the top-left pixel goes
//   +0x14 SCALE    bits 3:0 across, bits 19:16 down (0 counts as 1)
//   +0x18 BORDER   0x00RRGGBB: the color around the screen
//   +0x1C BEAM     read: bits 11:0 x, bits 26:16 y (where the beam is now)
//   +0x20 FRAME    read: frames shown since reset
//   +0x24 STATUS   bit 0 VBLANK: set when the picture's last line has been
//                  drawn; bit 1 LINE: set when the beam gets to the line in
//                  LINE; write 1s to clear
//   +0x28 IRQEN    bit 0: VBLANK raises the interrupt line, bit 1: LINE does (`irq` =
//                  STATUS & IRQEN; Day 3: through the AE350's PLIC to the CPU)
//   +0x30 LINE     bits 10:0: a line of the picture, 0 to 1124 (from 1080 on in the
//                  gap), or 2047: never. The Amiga's copper could wait for a line; so can a program here
//                  (a window is moved when the beam has just passed it)
//   +0x2C UNDERRUNS  read: lines that began before all their words had come
//                  from chip RAM (they show some old pixels); write: clear.
//                  Chip RAM too busy for the screen shows up here (Day 5)
//   +0x40 CURSOR_POS   bits 11:0 X, bits 26:16 Y: the cursor's top-left corner
//                      on the 1920 x 1080 picture (Day 3: the mouse pointer)
//   +0x44 CURSOR_CTRL  bit 0 VISIBLE; bits 11:8 SCALE (x1 to x8; 0 counts as 1)
//   +0x48 .. +0x50     CURSOR_COLOR1 .. 3: 0x00RRGGBB (color 0 is transparent)
//   +0x100 .. +0x1FC   CURSOR_SHAPE: 32 rows of 32 pixels, 2 bits each; row r is
//                      the words at +0x100 + 8r (pixels 0-15) and +0x104 + 8r
//                      (16-31); the leftmost pixel in the highest bits
//   +0x400 .. +0x7FC  PALETTE: 256 x 0x00RRGGBB
//
// The cursor is a hardware sprite, the kind AROS calls "3 plus 1" (three colors
// and transparent: the Amiga's own mouse pointer), drawn over everything else,
// so moving the pointer never touches the screen's memory.
//
// How a line gets drawn: a source line is fetched from chip RAM into a LINE
// BUFFER while the other line buffer is being shown: "double buffering". A
// source line shown on several output lines (scale 2 and up) is fetched only
// once, and the fetch of the NEXT source line starts as soon as a buffer is
// free: when the current source line begins to show. So a fetch has as many
// line times as the scale (x1: one, 2200 clocks; x2: two ...). (Until Day 5 it
// had one line time at any scale: enough for block RAM, not for the SDRAM.) The fetch asks chip RAM for words
// and takes the answers whenever they come: the memory stream. Mira (the chip
// RAM's arbiter) takes each request when it can (m_ready); if a line's fetch
// isn't done when the line must be shown, it counts as an UNDERRUN, and the
// answers still to come for it are thrown away when the next fetch begins.
// A line in main memory is asked for in one go (l_req: rtl/mira/scan.v does the rest); its
// words come with the line's TAG, so those of a fetch given up on are known by it.
// ============================================================================

`default_nettype none

module iris #(
    parameter integer H_TOTAL = 2200,           // the beam's line and frame (video_timing.v)
    parameter integer V_TOTAL = 1125,
    parameter integer AW = 23                   // chip RAM word address bits (32 MB)
) (
    input  wire          clk,
    input  wire          reset,
    // register bus
    input  wire          req,
    input  wire [10:2]   reg_sel,
    input  wire          we,
    input  wire [31:0]   wdata,
    input  wire [3:0]    wstrb,
    output reg           ready,
    output reg  [31:0]   rdata,
    // the beam
    input  wire [11:0]   x,
    input  wire [10:0]   y,
    input  wire          vblank_start,
    // the chip RAM stream
    output reg           m_req,
    output reg  [AW-1:0] m_word,
    input  wire          m_ready,               // the request is taken at this edge
    input  wire          m_valid,
    input  wire [31:0]   m_data,
    // the main memory lines (rtl/mira/scan.v)
    output reg           l_req,                 // held until it's taken, where l_ready is 1
    output reg  [27:2]   l_start,
    output reg  [10:0]   l_words,
    output reg  [2:0]    l_tag,
    input  wire          l_ready,
    input  wire          l_valid,
    input  wire [31:0]   l_data,
    input  wire [2:0]    l_rtag,
    // what to show while Iris is off (one clock after the beam: the test pattern)
    input  wire [7:0]    bg_r,
    input  wire [7:0]    bg_g,
    input  wire [7:0]    bg_b,
    // the picture, four clocks after the beam
    output reg  [7:0]    r,
    output reg  [7:0]    g,
    output reg  [7:0]    b,
    // interrupt request (STATUS & IRQEN)
    output wire          irq
);

    localparam [11:0] H_LAST = H_TOTAL[11:0] - 12'd1;
    localparam [10:0] V_LAST = V_TOTAL[10:0] - 11'd1;
    localparam [10:0] V_SHOWN = 11'd1080;       // the picture's lines; then the gap

    // ======================================================================
    // The registers
    // ======================================================================
    reg        enable;
    reg [2:0]  depth;
    reg [27:2] base;
    reg        base_main;         // BASE's bit 31: in main memory
    reg [15:2] stride;
    reg [11:0] width;
    reg [10:0] height;
    reg [11:0] pos_x;
    reg [10:0] pos_y;
    reg [3:0]  scale_x, scale_y;
    // What the bus wrote, until the next picture: the screen's registers change together, between two
    // pictures. (On the spot, a screen pulled down quickly began a second time below the
    // beam: for one picture, a second piece of its title bar.)
    reg        w_enable;
    reg [2:0]  w_depth;
    reg [27:2] w_base;
    reg        w_main;
    reg [15:2] w_stride;
    reg [11:0] w_width;
    reg [10:0] w_height;
    reg [11:0] w_pos_x;
    reg [10:0] w_pos_y;
    reg [3:0]  w_scale_x, w_scale_y;
    reg        take;              // ... now (a flip-flop: it feeds a hundred others)
    reg [23:0] border;
    reg [31:0] frame;
    reg        vblank;
    reg        irqen;
    reg        lineirq, lineen;     // the beam has got to line_at
    reg [10:0] line_at;
    reg [10:0] y_kept;              // (y has much to do already: 148.75 MHz)
    reg        on_line, was_on_line;
    reg [15:0] underruns;         // lines shown before their fetch was done (UNDERRUNS)
    reg        late;              // ... this line was one (counted a clock later)
    reg        ready1;            // a register request, a clock on (the answer is a flip-flop)
    assign irq = (vblank & irqen) | (lineirq & lineen);

    // The cursor
    reg [11:0] cur_x;
    reg [10:0] cur_y;
    reg        cvis;
    reg [3:0]  cscale;
    reg [23:0] ccolor1, ccolor2, ccolor3;
    // The shape, twice: one copy for the drawing, one for the CPU's reads (a block RAM has
    // two ports: a write and two reads don't fit one; board prep, Day 5). Both written alike.
    reg [31:0] cshape   [0:63];        // row r: words 2r (pixels 0-15) and 2r+1 (16-31)
    reg [31:0] cshape_b [0:63];        // (the CPU's copy)
    reg  [3:0] cs_last;
    always @(posedge clk) cs_last <= (cscale == 4'd0) ? 4'd0 : cscale - 4'd1;
    wire is_shape = (reg_sel[10:8] == 3'b001);           // +0x100 .. +0x1FC

    // The palette: 256 colors. One port for the bus (read/write), one for the pixels.
    reg [23:0] palette [0:255];
    reg [23:0] pal_bus_q;

    // A scale of 0 counts as 1; the counters count 0 .. scale-1.
    wire [3:0] sx_last = (scale_x == 4'd0) ? 4'd0 : scale_x - 4'd1;
    wire [3:0] sy_last = (scale_y == 4'd0) ? 4'd0 : scale_y - 4'd1;

    /* verilator lint_off UNUSEDSIGNAL */
    wire [3:0] unused_strb = wstrb;             // (registers are written whole)
    wire [2:0] unused_hi   = wdata[30:28];      // (no register field uses these)
    /* verilator lint_on UNUSEDSIGNAL */

    wire is_pal = reg_sel[10];
    // Which register a write is for: picked a clock early (reg_sel is valid a clock before the
    // request), one flip-flop per register (board prep, Day 5)
    reg [20:0] wsel;
    integer w;
    always @(posedge clk)
        for (w = 0; w <= 20; w = w + 1) wsel[w] <= !is_pal && reg_sel[9:2] == w[7:0];
    /* verilator lint_off UNUSEDSIGNAL */
    wire [4:0] wsel_ro = {wsel[15:13], wsel[11], wsel[8] | wsel[7]};    // (read-only registers: no write)
    /* verilator lint_on UNUSEDSIGNAL */
    always @(posedge clk) begin
        ready1 <= req;                     // (the answer takes a clock more: rdata is a flip-flop)
        ready  <= ready1;
        if (reset) begin
            enable    <= 1'b0;                  // (off: the others follow the w_* at once)
            w_enable  <= 1'b0;
            w_depth   <= 3'd3;                  // 8 bits a pixel
            w_base    <= 26'd0;
            w_main    <= 1'b0;
            w_stride  <= 14'd160;               // 640 bytes
            w_width   <= 12'd640;               // the main game mode: 640 x 360, x3
            w_height  <= 11'd360;
            w_pos_x   <= 12'd0;
            w_pos_y   <= 11'd0;
            w_scale_x <= 4'd3;
            w_scale_y <= 4'd3;
            border  <= 24'd0;
            vblank  <= 1'b0;
            irqen   <= 1'b0;
            lineirq <= 1'b0;
            lineen  <= 1'b0;
            line_at <= 11'd2047;                // (no such line: never)
            on_line <= 1'b0;
            was_on_line <= 1'b0;
            cvis    <= 1'b0;
            cscale  <= 4'd2;
        end else begin
            if (vblank_start) vblank <= 1'b1;
            if (take) enable <= w_enable;
            y_kept <= y;
            on_line <= y_kept == line_at;
            was_on_line <= on_line;
            if (on_line && !was_on_line) lineirq <= 1'b1;
            if (req && we) begin
                if (wsel[0]) begin w_enable <= wdata[0]; w_depth <= wdata[6:4]; end
                if (wsel[1]) begin w_base <= wdata[27:2]; w_main <= wdata[31]; end
                if (wsel[2]) w_stride <= wdata[15:2];
                if (wsel[3]) begin w_width <= wdata[11:0]; w_height <= wdata[26:16]; end
                if (wsel[4]) begin w_pos_x <= wdata[11:0]; w_pos_y <= wdata[26:16]; end
                if (wsel[5]) begin w_scale_x <= wdata[3:0]; w_scale_y <= wdata[19:16]; end
                if (wsel[6]) border <= wdata[23:0];
                if (wsel[9]) begin if (wdata[0]) vblank <= 1'b0; if (wdata[1]) lineirq <= 1'b0; end
                if (wsel[10]) begin irqen <= wdata[0]; lineen <= wdata[1]; end
                if (wsel[12]) line_at <= wdata[10:0];
                if (wsel[16]) begin cur_x <= wdata[11:0]; cur_y <= wdata[26:16]; end
                if (wsel[17]) begin cvis <= wdata[0]; cscale <= wdata[11:8]; end
                if (wsel[18]) ccolor1 <= wdata[23:0];
                if (wsel[19]) ccolor2 <= wdata[23:0];
                if (wsel[20]) ccolor3 <= wdata[23:0];
            end
        end
    end

    // A new picture takes what was written; with the screen off, at once.
    always @(posedge clk) take <= vblank_start || !enable;
    always @(posedge clk) if (take) begin
        depth   <= w_depth;
        base    <= w_base;
        base_main <= w_main;
        stride  <= w_stride;
        width   <= w_width;
        height  <= w_height;
        pos_x   <= w_pos_x;
        pos_y   <= w_pos_y;
        scale_x <= w_scale_x;
        scale_y <= w_scale_y;
    end

    // The cursor's shape: written word by word.
    always @(posedge clk) if (req && we && is_shape) cshape[reg_sel[7:2]] <= wdata;
    // (the copy: a clock writes OR reads it, like the palette below)
    reg [31:0] rd_shape;
    always @(posedge clk)
        if (req && we && is_shape) cshape_b[reg_sel[7:2]] <= wdata;
        else                       rd_shape <= cshape_b[reg_sel[7:2]];

    // The palette's bus port (a block RAM: one clock to read). A clock writes OR reads it,
    // never both: the GW5A's dual-port block RAMs can't read the old value while writing
    // ("read before write": found by Gowin's placer on board prep, Day 5).
    always @(posedge clk) begin
        if (req && we && is_pal) palette[reg_sel[9:2]] <= wdata[23:0];
        else                     pal_bus_q <= palette[reg_sel[9:2]];
    end

    always @(posedge clk) begin
        if (reset)             frame <= 32'd0;
        else if (vblank_start) frame <= frame + 32'd1;
    end

    // Reads: the registers' values one clock after the request (the palette
    // arrives from its block RAM in that clock: chosen at the output).
    // (In stages, for 148.5 MHz on the board (board prep, Day 5): reg_sel is valid a clock
    // before the request, so which register is picked early (rsel), the value chosen in the
    // next clock (rd_pick, rd_pick_c), and joined with the palette's in `rdata`, a flip-flop;
    // `ready` comes a clock later to match.)
    reg        rd_pal;
    reg [31:0] rd_pick, rd_pick_c;                // the screen's registers, the cursor's
    reg        rd_hi, rd_is_shape;
    reg [12:0] rsel;              // which of the screen's registers: picked a clock early, one flip-flop each
    integer ri;
    always @(posedge clk)
        for (ri = 0; ri <= 12; ri = ri + 1) rsel[ri] <= reg_sel[9:2] == ri[7:0];
    always @(posedge clk) begin
        rd_pal <= is_pal;
        rd_hi <= reg_sel[9:2] >= 8'h10;                  // which half (the cursor's: 0x40 and up)
        rd_pick <= ({32{rsel[0]}} & {25'd0, w_depth, 3'd0, w_enable})
                 | ({32{rsel[1]}} & {w_main, 3'd0, w_base, 2'd0})
                 | ({32{rsel[2]}} & {16'd0, w_stride, 2'd0})
                 | ({32{rsel[3]}} & {5'd0, w_height, 4'd0, w_width})
                 | ({32{rsel[4]}} & {5'd0, w_pos_y, 4'd0, w_pos_x})
                 | ({32{rsel[5]}} & {12'd0, w_scale_y, 12'd0, w_scale_x})
                 | ({32{rsel[6]}} & {8'd0, border})
                 | ({32{rsel[7]}} & {5'd0, y, 4'd0, x})
                 | ({32{rsel[8]}} & frame)
                 | ({32{rsel[9]}} & {30'd0, lineirq, vblank})
                 | ({32{rsel[10]}} & {30'd0, lineen, irqen})
                 | ({32{rsel[11]}} & {16'd0, underruns})
                 | ({32{rsel[12]}} & {21'd0, line_at});
        case (reg_sel[9:2])
            8'h10:   rd_pick_c <= {5'd0, cur_y, 4'd0, cur_x};
            8'h11:   rd_pick_c <= {20'd0, cscale, 7'd0, cvis};
            8'h12:   rd_pick_c <= {8'd0, ccolor1};
            8'h13:   rd_pick_c <= {8'd0, ccolor2};
            8'h14:   rd_pick_c <= {8'd0, ccolor3};
            default: rd_pick_c <= 32'd0;
        endcase
        rd_is_shape <= is_shape;
    end
    // (a flip-flop: the palette's RAM output and the choice no longer run into system_top's
    //  answer in the same clock; board prep, Day 5)
    always @(posedge clk) rdata <= rd_pal ? {8'd0, pal_bus_q} : rd_is_shape ? rd_shape : rd_hi ? rd_pick_c : rd_pick;

    // ======================================================================
    // Lines: which source line each output line shows, and fetching it
    // ======================================================================
    // At the last clock of a line (x = H_LAST) the next line, n, is about to
    // begin. Its line buffer was filled during the line now ending. Then we
    // look one line further, m = n + 1: if it needs a new source line, the
    // fetch starts now, into the buffer that line n won't be showing.
    // The line's last clock: a flip-flop, set a column early (board prep, Day 5: it feeds dozens
    // of registers, and the 12-bit compare in front of them was too slow at 148.5 MHz)
    reg  line_end;
    always @(posedge clk) line_end <= (x == H_LAST - 12'd1);
    // The next lines' numbers: flip-flops, a clock behind the beam's line (it holds still for
    // the whole line: they're right long before its end). (Board prep, Day 5: worked out at
    // the line's end, in a chain, they were on the slowest path at 148.5 MHz.)
    reg  [10:0] y1, y2, y3;                                      // n, m, the line after m
    always @(posedge clk) begin
        y1 <= (y == V_LAST) ? 11'd0 : y + 11'd1;
        y2 <= (y == V_LAST - 11'd1) ? 11'd0 : (y == V_LAST) ? 11'd1 : y + 11'd2;
        y3 <= (y == V_LAST - 11'd2) ? 11'd0 : (y == V_LAST - 11'd1) ? 11'd1 : (y == V_LAST) ? 11'd2 : y + 11'd3;
    end

    // Line m is in the gap below the picture: no screen goes on there. (One that ran past the bottom
    // edge by more than the gap went on in the top lines of the next picture: a flash of its last
    // rows when a screen was pulled up quickly.) A flip-flop, like y2.
    reg         m_gap;
    always @(posedge clk) m_gap <= y2 >= V_SHOWN;

    reg        disp;              // the line buffer being shown (0 or 1)
    reg        cur_in;            // is the current output line inside the screen?
    reg        n_in, n_new;       // line n: inside? a freshly fetched source line?
    reg [10:0] n_sy;              // line n's source line
    reg [3:0]  n_sub;             // ... and how many times it has been shown before
    reg [27:2] line_addr;         // where the last fetch started (words)
    reg        line_main;         // ... and in which memory: 1 = main

    // line m, worked out from line n
    reg        m_in, m_new;
    reg [10:0] m_sy;
    reg [3:0]  m_sub;
    always @(*) begin
        m_in = 1'b0; m_new = 1'b0; m_sy = n_sy; m_sub = n_sub;
        if (y2 == pos_y && height != 11'd0) begin
            m_in = 1'b1; m_new = 1'b1; m_sy = 11'd0; m_sub = 4'd0;      // the screen's first line
        end else if (n_in && !m_gap) begin
            if (n_sub < sy_last) begin
                m_in = 1'b1; m_sub = n_sub + 4'd1;                       // the same source line again
            end else if (n_sy + 11'd1 < height) begin
                m_in = 1'b1; m_new = 1'b1; m_sy = n_sy + 11'd1; m_sub = 4'd0;   // the next one
            end
            // (Compared with <, not "== the last line": the registers may change in the
            // middle of a picture, say from 1080 lines to 50 while line 600 is showing.
            // "Equal" would never come, and the screen would never end. Found by
            // make test-iris. The same goes for the line counters below.)
        end
    end

    // The fetch engine
    reg        f_busy;
    reg        f_buf;             // which line buffer it fills
    reg [10:0] f_issued, f_got;   // words asked for / words arrived
    // The next request's address, and the one after, kept ready; and whether each is past the
    // line's end. A request taken by Mira then only picks between them. (Board prep, Day 5:
    // an adder and a compare after "taken" were too slow at 148.5 MHz.)
    reg [AW-1:0] a_cur, a_next;
    reg          last_cur, last_next;
    reg [10:0] f_words;           // words in a line (1 .. 1024)
    reg [11:0] f_pend;            // words taken by Mira whose answers haven't come yet
    reg [11:0] f_drop;            // answers still to come for a fetch given up on: thrown away
    reg        clr_under;         // (a flip-flop: the decision and 16 clears in one clock, too slow)
    always @(posedge clk) clr_under <= req && we && !is_pal && reg_sel[9:2] == 8'h0B;
    reg        f_start;           // a fetch began a clock ago: f_drop is set now
    // Words a line needs: WIDTH pixels << DEPTH bits each, rounded up to words.
    /* verilator lint_off UNUSEDSIGNAL */
    wire [16:0] line_bits = {5'd0, width} << depth;
    reg  [16:0] line_q;           // (in three steps: a shift, an add and a limit in one clock, too slow)
    /* verilator lint_on UNUSEDSIGNAL */
    wire [11:0] need_words = line_q[16:5] + {11'd0, line_q[4:0] != 5'd0};
    reg  [11:0] need_q;
    always @(posedge clk) begin line_q <= line_bits; need_q <= need_words; end
    wire [10:0] words = (need_q > 12'd1024) ? 11'd1024 : need_q[10:0];           // (at most a line buffer)

    // The two line buffers: 2 x 1024 words.
    reg [31:0] lbuf [0:2047];

    wire       disp_next = n_new ? ~disp : disp;              // what line n shows
    // The screen's first line: fetched two lines ahead (the lines above the screen show
    // neither buffer), so it too has two line times; its buffer is the one line n won't show.
    // If those lines weren't clear (the registers changed in the middle of a picture, and the
    // old screen ran on), it's fetched one line ahead instead, as it always was: the screen
    // restarts at its first line whatever came before.
    reg        first_early;                                   // the early fetch happened
    // ("line m is the screen's first" is only this compare: the other way to a new source line is
    //  n_sy + 1, never 0. Asked as "m_sy == 0", it waited for the whole chain above; board day)
    wire       m_first     = y2 == pos_y && height != 11'd0;
    wire       early_first = y3 == pos_y && height != 11'd0 && !n_in && !m_first;
    wire       late_first  = m_first && !first_early;
    wire       fetch_next  = n_new && n_in && !m_gap && n_sy + 11'd1 < height;

    // The line's plan, worked out every clock into flip-flops and used at the line's end
    // (a clock later). Everything it depends on holds still for the whole line, so the
    // plan made a clock before the end is the plan at the end; and the line's end itself
    // starts from flip-flops. (Board prep, Day 5: worked out at the end, this was one of
    // the slowest paths at 148.5 MHz.)
    reg        p_m_in, p_m_new, p_early_first, p_first_line, p_fetch;
    reg [10:0] p_m_sy, p_words;
    reg [3:0]  p_m_sub;
    reg        p_first;                       // the fetch starts at BASE (the screen's first line) ...
    reg        p_main, p_main1;               // in main memory? (as p_from; as p_start)
    reg [27:2] p_sum;                         // ... or here (the last fetch's line + STRIDE)
    reg [27:2] p_from, p_start;
    reg [24:2] p_start1;                      // the one it is; and, a clock later, it and the word after
    reg        q_early_first;                 // (that one through a second stage: its compares are
    always @(posedge clk) q_early_first <= early_first;   //  the longest, and the line is long)
    always @(posedge clk) begin
        p_m_in        <= m_in;
        p_m_new       <= m_new;
        p_m_sy        <= m_sy;
        p_m_sub       <= m_sub;
        p_early_first <= q_early_first;
        p_first_line  <= m_first;
        p_fetch       <= q_early_first || late_first || fetch_next;
        p_first       <= q_early_first || late_first;
        p_sum         <= line_addr + {12'd0, stride};
        p_words       <= words;
        p_from        <= p_first ? base : p_sum;
        p_main        <= p_first ? base_main : line_main;
        p_start       <= p_from;
        p_main1       <= p_main;
        p_start1      <= p_from[24:2] + 1'b1;
    end

    wire        taken    = m_req && m_ready;                 // a word asked for, taken by Mira
    // An answer is judged in one clock (this fetch's, or an old one's: `mine`) and stored in the
    // next (`keep`): both in one was too slow. One judged as the line ended (f_start: a clock
    // ago) was the old fetch's.
    wire        arrive   = m_valid;
    reg         mine;
    reg  [31:0] a_data;
    always @(posedge clk) begin
        mine   <= !reset && (line_main ? l_valid && l_rtag == l_tag : arrive && f_drop == 12'd0 && !f_start);
        a_data <= line_main ? l_data : m_data;
    end
    wire        keep     = mine && f_busy && !f_start;
    wire [10:0] issued_n = f_issued + {10'd0, taken};
    wire [11:0] pend_n   = f_pend + {11'd0, taken} - {11'd0, arrive};

    always @(posedge clk) begin
        if (reset) begin
            disp <= 1'b0; cur_in <= 1'b0; n_in <= 1'b0; n_new <= 1'b0; n_sy <= 11'd0; n_sub <= 4'd0;
            f_busy <= 1'b0; m_req <= 1'b0; line_addr <= 26'd0; line_main <= 1'b0; l_req <= 1'b0; l_tag <= 3'd0;
            f_pend <= 12'd0; f_drop <= 12'd0; underruns <= 16'd0; first_early <= 1'b0; late <= 1'b0; f_start <= 1'b0;
        end else begin
            f_pend   <= pend_n;
            f_issued <= issued_n;
            // ---- asking: a word whenever Mira takes the last one ----
            m_req  <= f_busy && (taken ? !last_next : !last_cur);
            m_word <= taken ? a_next : a_cur;
            if (taken) begin
                a_cur     <= a_next;
                a_next    <= a_next + 1'b1;
                last_cur  <= last_next;
                last_next <= f_issued + 11'd2 >= f_words;
            end
            if (l_ready) l_req <= 1'b0;                                  // (a line in main memory: one request)
            // ---- the answers, in order, whenever they come ----
            if (arrive && f_drop != 12'd0) f_drop <= f_drop - 12'd1;     // a given-up fetch's: away
            // A clock after a fetch begins (nothing new is asked for yet): every answer still on
            // its way is the old fetch's. (At the start itself, too slow: board day 2.)
            f_start <= 1'b0;
            if (f_start) f_drop <= f_pend - {11'd0, arrive};
            if (keep) begin
                lbuf[{f_buf, f_got[9:0]}] <= a_data;
                f_got <= f_got + 11'd1;
                if (f_got + 11'd1 == f_words) f_busy <= 1'b0;
            end
            if (late && underruns != 16'hFFFF) underruns <= underruns + 16'd1;
            late <= 1'b0;
            if (clr_under) underruns <= 16'd0;
            // ---- the line boundary (last: a new fetch replaces the above) ----
            if (line_end) begin
                disp   <= disp_next;
                cur_in <= n_in;
                n_in   <= p_m_in;
                n_new  <= p_m_new;
                n_sy   <= p_m_sy;
                n_sub  <= p_m_sub;
                // Line n begins now: if it shows a new source line, is that line all here?
                late <= n_new && f_busy && !(keep && f_got + 11'd1 == f_words);   // counted next clock
                // A fetch starts (into the buffer line n won't show): for the screen's first
                // line, two lines ahead; and as soon as line n begins a source line, for the
                // next source line (the other buffer is free from now on).
                if (p_early_first)                  first_early <= 1'b1;
                else if (p_first_line)              first_early <= 1'b0;
                if (p_fetch) begin
                    line_addr <= p_start;
                    line_main <= p_main1;
                    l_req     <= p_main1 && p_words != 11'd0;
                    l_start   <= p_start;
                    l_words   <= p_words;
                    l_tag     <= l_tag + 3'd1;
                    f_buf     <= ~disp_next;
                    f_words   <= p_words;
                    f_issued  <= 11'd0;
                    a_cur     <= p_start[24:2];
                    a_next    <= p_start1;
                    last_cur  <= p_main1 || p_words == 11'd0;     // (main memory: no words from Mira)
                    last_next <= p_main1 || p_words <= 11'd1;
                    f_got     <= 11'd0;
                    f_busy    <= p_words != 11'd0;
                    f_start   <= 1'b1;                        // (f_drop: a clock later, above)
                    m_req     <= 1'b0;
                end
            end
        end
    end

    // ======================================================================
    // Pixels: four stages after the beam
    // ======================================================================
    // Across the line: the source pixel under the beam. The counters are kept
    // for the beam's NEXT column, so they're right when it gets there.
    // "The screen (the cursor) starts in the next column": prepared a clock early from the
    // column after that (board prep, Day 5: compared on the spot, too slow at 148.5 MHz).
    // (x3 is the column three ahead, a flip-flop: a clock later it's two ahead, what the compare
    //  wants)
    reg  [11:0] x3;
    reg         h_start, c_start;
    always @(posedge clk) begin
        x3      <= (x == H_LAST - 12'd2) ? 12'd0 : (x == H_LAST - 12'd1) ? 12'd1 : (x == H_LAST) ? 12'd2 : x + 12'd3;
        h_start <= (x3 == pos_x) && (width != 12'd0);
        c_start <= (x3 == cur_x);
    end
    reg        h_in;
    reg [11:0] sx;                // source pixel
    reg [3:0]  hsub;              // output pixels shown of it so far
    // (The line's end: the pixels left, counted down, "none left" in a flip-flop. Compared with
    //  WIDTH on the spot, it was too slow at 148.75 MHz; board day.)
    reg [11:0] h_left, width_1;
    reg        h_last, width_is1;
    always @(posedge clk) begin width_1 <= width - 12'd1; width_is1 <= (width == 12'd1); end
    always @(posedge clk) begin
        if (h_start) begin
            h_in <= 1'b1; sx <= 12'd0; hsub <= 4'd0;
            h_left <= width_1; h_last <= width_is1;
        end else if (line_end) begin
            h_in <= 1'b0;                 // (wider than the picture's line: it ends with it)
        end else if (h_in) begin
            if (hsub < sx_last) hsub <= hsub + 4'd1;
            else begin
                hsub <= 4'd0;
                if (h_last) h_in <= 1'b0;
                else begin
                    sx     <= sx + 12'd1;
                    h_left <= h_left - 12'd1;
                    h_last <= (h_left == 12'd1);
                end
            end
        end
        if (reset) h_in <= 1'b0;              // (only this: the reset comes from far away)
    end

    // The cursor: which of its rows this line shows (decided as the line begins),
    // and which of its columns is under the beam (counted like the screen's).
    reg        c_vin, c_hin;
    reg [4:0]  crow, ccol;
    reg        at_cur_y;                 // (known long before the line's end)
    always @(posedge clk) at_cur_y <= y1 == cur_y;
    reg [3:0]  cvsub, chsub;
    always @(posedge clk) begin
        if (line_end) begin
            if (at_cur_y) begin
                c_vin <= 1'b1; crow <= 5'd0; cvsub <= 4'd0;
            end else if (c_vin) begin
                if (cvsub < cs_last) cvsub <= cvsub + 4'd1;
                else begin
                    cvsub <= 4'd0;
                    if (crow == 5'd31) c_vin <= 1'b0;
                    else crow <= crow + 5'd1;
                end
            end
        end
        if (reset) c_vin <= 1'b0;
    end
    always @(posedge clk) begin
        if (c_start) begin
            c_hin <= 1'b1; ccol <= 5'd0; chsub <= 4'd0;
        end else if (c_hin) begin
            if (chsub < cs_last) chsub <= chsub + 4'd1;
            else begin
                chsub <= 4'd0;
                if (ccol == 5'd31) c_hin <= 1'b0;
                else ccol <= ccol + 5'd1;
            end
        end
        if (reset) c_hin <= 1'b0;
    end
    wire [31:0] crow_word = cshape[{crow, ccol[4]}];
    /* verilator lint_off UNUSEDSIGNAL */
    wire [31:0] crow_shift = crow_word << {ccol[3:0], 1'b0};   // this pixel's 2 bits to the top
    /* verilator lint_on UNUSEDSIGNAL */

    // Stage 1: read the word holding the pixel from the line buffer.
    /* verilator lint_off UNUSEDSIGNAL */
    wire [15:0] bit_at = {4'd0, sx} << depth;               // the pixel's first bit in the line
    /* verilator lint_on UNUSEDSIGNAL */
    reg [31:0] s1_word;
    reg [4:0]  s1_bit;
    reg        s1_in;
    reg [1:0]  s1_cp;                                      // the cursor's pixel here (0 = none)
    always @(posedge clk) begin
        s1_word <= lbuf[{disp, bit_at[14:5]}];
        s1_bit  <= bit_at[4:0];
        s1_in   <= h_in & cur_in & enable;
        s1_cp   <= (c_vin & c_hin & cvis & enable) ? crow_shift[31:30] : 2'd0;
    end

    // Stage 2: take the pixel out of the word; look it up in the palette.
    /* verilator lint_off UNUSEDSIGNAL */
    wire [31:0] s1_shift = s1_word >> {s1_bit[4:3], 3'd0};
    wire [7:0]  s1_byte  = s1_shift[7:0];                      // the byte holding the pixel
    wire [7:0]  s1_two   = s1_byte >> (3'd6 - {s1_bit[2:1], 1'b0});
    /* verilator lint_on UNUSEDSIGNAL */
    wire [15:0] s1_half  = s1_bit[4] ? s1_word[31:16] : s1_word[15:0];
    reg  [7:0]  index;
    always @(*) begin
        case (depth)                                         // leftmost pixel = high bits
            3'd0:    index = {7'd0, s1_byte[3'd7 - s1_bit[2:0]]};
            3'd1:    index = {6'd0, s1_two[1:0]};
            3'd2:    index = s1_bit[2] ? {4'd0, s1_byte[3:0]} : {4'd0, s1_byte[7:4]};
            default: index = s1_byte;
        endcase
    end
    // ... in two clocks (board day: the line buffer's RAM, this choice and the palette's RAM in one
    // were too slow at 148.75 MHz): t_* are stage 1's values, the pixel chosen.
    reg  [7:0]  t_index;
    reg  [15:0] t_half;
    reg  [23:0] t_rgb32, t_bg;
    reg         t_in;
    reg  [1:0]  t_cp;
    always @(posedge clk) begin
        t_index <= index;
        t_half  <= s1_half;
        t_rgb32 <= s1_word[23:0];
        t_in    <= s1_in;
        t_cp    <= s1_cp;
        t_bg    <= {bg_r, bg_g, bg_b};       // (bg_* is already a clock behind the beam)
    end
    reg [23:0] s2_pal;
    reg [23:0] s2_rgb16, s2_rgb32;
    reg        s2_is16, s2_is32, s2_in, s2_on;
    reg [23:0] s2_bg;
    reg [1:0]  s2_cp;
    always @(posedge clk) begin
        s2_cp    <= t_cp;
        s2_pal   <= palette[t_index];
        // RGB 5:6:5 to 8:8:8: repeat the top bits in the new low bits (31 -> 255, not 248)
        s2_rgb16 <= {t_half[15:11], t_half[15:13], t_half[10:5], t_half[10:9], t_half[4:0], t_half[4:2]};
        s2_rgb32 <= t_rgb32;
        s2_is16  <= depth == 3'd4;
        s2_is32  <= depth == 3'd5;
        s2_in    <= t_in;
        s2_on    <= enable;
        s2_bg    <= t_bg;
    end

    // Stage 3: the color that leaves the chip.
    always @(posedge clk) begin
        if (!s2_on)             {r, g, b} <= s2_bg;
        else if (s2_cp == 2'd1) {r, g, b} <= ccolor1;     // the cursor, over everything
        else if (s2_cp == 2'd2) {r, g, b} <= ccolor2;
        else if (s2_cp == 2'd3) {r, g, b} <= ccolor3;
        else if (!s2_in)        {r, g, b} <= border;
        else if (s2_is16) {r, g, b} <= s2_rgb16;
        else if (s2_is32) {r, g, b} <= s2_rgb32;
        else              {r, g, b} <= s2_pal;
    end

endmodule

`default_nettype wire
