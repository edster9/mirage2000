// ============================================================================
// Mirage 2000 — iris.v: Iris, the display chip (version 1)
// ============================================================================
// Iris ("Image Raster and Integer Scaler") is Denise's successor: it turns a
// picture in chip RAM into the 1920 x 1080 signal, pixel by pixel, in step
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
//   +0x00 CONTROL  bit 0 ENABLE; bits 6:4 DEPTH: 0 = 1 bit, 1 = 2, 2 = 4, 3 = 8
//                  (palette), 4 = 16 (RGB 5:6:5), 5 = 32 (0x00RRGGBB; at most
//                  1024 pixels a line: a line buffer)
//   +0x04 BASE     the screen's first byte, as an offset into chip RAM (x4;
//                  32 MB: bits 24:2)
//   +0x08 STRIDE   bytes from one line to the next (x4; may be more than the
//                  line needs: a screen can be a window into a wider picture)
//   +0x0C SIZE     bits 11:0 WIDTH, bits 26:16 HEIGHT (source pixels)
//   +0x10 POS      bits 11:0 X, bits 26:16 Y: where the top-left pixel goes
//   +0x14 SCALE    bits 3:0 across, bits 19:16 down (0 counts as 1)
//   +0x18 BORDER   0x00RRGGBB: the color around the screen
//   +0x1C BEAM     read: bits 11:0 x, bits 26:16 y (where the beam is now)
//   +0x20 FRAME    read: frames shown since reset
//   +0x24 STATUS   bit 0 VBLANK: set when the picture's last line has been
//                  drawn; write 1 to clear
//   +0x28 IRQEN    bit 0: VBLANK raises the interrupt line (`irq` = STATUS &
//                  IRQEN; Day 3: through the AE350's PLIC to the CPU)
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
    // what to show while Iris is off (one clock after the beam: the test pattern)
    input  wire [7:0]    bg_r,
    input  wire [7:0]    bg_g,
    input  wire [7:0]    bg_b,
    // the picture, three clocks after the beam
    output reg  [7:0]    r,
    output reg  [7:0]    g,
    output reg  [7:0]    b,
    // interrupt request (STATUS & IRQEN)
    output wire          irq
);

    localparam [11:0] H_LAST = H_TOTAL[11:0] - 12'd1;
    localparam [10:0] V_LAST = V_TOTAL[10:0] - 11'd1;

    // ======================================================================
    // The registers
    // ======================================================================
    reg        enable;
    reg [2:0]  depth;
    reg [24:2] base;
    reg [15:2] stride;
    reg [11:0] width;
    reg [10:0] height;
    reg [11:0] pos_x;
    reg [10:0] pos_y;
    reg [3:0]  scale_x, scale_y;
    reg [23:0] border;
    reg [31:0] frame;
    reg        vblank;
    reg        irqen;
    reg [15:0] underruns;         // lines shown before their fetch was done (UNDERRUNS)
    assign irq = vblank & irqen;

    // The cursor
    reg [11:0] cur_x;
    reg [10:0] cur_y;
    reg        cvis;
    reg [3:0]  cscale;
    reg [23:0] ccolor1, ccolor2, ccolor3;
    reg [31:0] cshape [0:63];          // row r: words 2r (pixels 0-15) and 2r+1 (16-31)
    wire [3:0] cs_last = (cscale == 4'd0) ? 4'd0 : cscale - 4'd1;
    wire is_shape = (reg_sel[10:8] == 3'b001);           // +0x100 .. +0x1FC

    // The palette: 256 colors. One port for the bus (read/write), one for the pixels.
    reg [23:0] palette [0:255];
    reg [23:0] pal_bus_q;

    // A scale of 0 counts as 1; the counters count 0 .. scale-1.
    wire [3:0] sx_last = (scale_x == 4'd0) ? 4'd0 : scale_x - 4'd1;
    wire [3:0] sy_last = (scale_y == 4'd0) ? 4'd0 : scale_y - 4'd1;

    /* verilator lint_off UNUSEDSIGNAL */
    wire [3:0] unused_strb = wstrb;             // (registers are written whole)
    wire [4:0] unused_hi   = wdata[31:27];      // (no register field reaches that high)
    /* verilator lint_on UNUSEDSIGNAL */

    wire is_pal = reg_sel[10];
    always @(posedge clk) begin
        ready <= req;
        if (reset) begin
            enable  <= 1'b0;
            depth   <= 3'd3;                    // 8 bits a pixel
            base    <= 23'd0;
            stride  <= 14'd160;                 // 640 bytes
            width   <= 12'd640;                 // the main game mode: 640 x 360, x3
            height  <= 11'd360;
            pos_x   <= 12'd0;
            pos_y   <= 11'd0;
            scale_x <= 4'd3;
            scale_y <= 4'd3;
            border  <= 24'd0;
            vblank  <= 1'b0;
            irqen   <= 1'b0;
            cvis    <= 1'b0;
            cscale  <= 4'd2;
        end else begin
            if (vblank_start) vblank <= 1'b1;
            if (req && we && !is_pal) begin
                case (reg_sel[9:2])
                    8'h00: begin enable <= wdata[0]; depth <= wdata[6:4]; end
                    8'h01: base   <= wdata[24:2];
                    8'h02: stride <= wdata[15:2];
                    8'h03: begin width <= wdata[11:0]; height <= wdata[26:16]; end
                    8'h04: begin pos_x <= wdata[11:0]; pos_y <= wdata[26:16]; end
                    8'h05: begin scale_x <= wdata[3:0]; scale_y <= wdata[19:16]; end
                    8'h06: border <= wdata[23:0];
                    8'h09: if (wdata[0]) vblank <= 1'b0;
                    8'h0A: irqen  <= wdata[0];
                    8'h10: begin cur_x <= wdata[11:0]; cur_y <= wdata[26:16]; end
                    8'h11: begin cvis <= wdata[0]; cscale <= wdata[11:8]; end
                    8'h12: ccolor1 <= wdata[23:0];
                    8'h13: ccolor2 <= wdata[23:0];
                    8'h14: ccolor3 <= wdata[23:0];
                    default: ;
                endcase
            end
        end
    end

    // The cursor's shape: written word by word.
    always @(posedge clk) if (req && we && is_shape) cshape[reg_sel[7:2]] <= wdata;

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
    reg        rd_pal;
    reg [31:0] rd_reg;
    always @(posedge clk) begin
        rd_pal <= is_pal;
        case (reg_sel[9:2])
            8'h00:   rd_reg <= {25'd0, depth, 3'd0, enable};
            8'h01:   rd_reg <= {7'd0, base, 2'd0};
            8'h02:   rd_reg <= {16'd0, stride, 2'd0};
            8'h03:   rd_reg <= {5'd0, height, 4'd0, width};
            8'h04:   rd_reg <= {5'd0, pos_y, 4'd0, pos_x};
            8'h05:   rd_reg <= {12'd0, scale_y, 12'd0, scale_x};
            8'h06:   rd_reg <= {8'd0, border};
            8'h07:   rd_reg <= {5'd0, y, 4'd0, x};
            8'h08:   rd_reg <= frame;
            8'h09:   rd_reg <= {31'd0, vblank};
            8'h0A:   rd_reg <= {31'd0, irqen};
            8'h0B:   rd_reg <= {16'd0, underruns};
            8'h10:   rd_reg <= {5'd0, cur_y, 4'd0, cur_x};
            8'h11:   rd_reg <= {20'd0, cscale, 7'd0, cvis};
            8'h12:   rd_reg <= {8'd0, ccolor1};
            8'h13:   rd_reg <= {8'd0, ccolor2};
            8'h14:   rd_reg <= {8'd0, ccolor3};
            default: rd_reg <= is_shape ? cshape[reg_sel[7:2]] : 32'd0;
        endcase
    end
    always @(*) rdata = rd_pal ? {8'd0, pal_bus_q} : rd_reg;

    // ======================================================================
    // Lines: which source line each output line shows, and fetching it
    // ======================================================================
    // At the last clock of a line (x = H_LAST) the next line, n, is about to
    // begin. Its line buffer was filled during the line now ending. Then we
    // look one line further, m = n + 1: if it needs a new source line, the
    // fetch starts now, into the buffer that line n won't be showing.
    wire line_end = (x == H_LAST);
    wire [10:0] y1 = (y == V_LAST) ? 11'd0 : y + 11'd1;          // n
    wire [10:0] y2 = (y1 == V_LAST) ? 11'd0 : y1 + 11'd1;        // m
    wire [10:0] y3 = (y2 == V_LAST) ? 11'd0 : y2 + 11'd1;        // the line after m

    reg        disp;              // the line buffer being shown (0 or 1)
    reg        cur_in;            // is the current output line inside the screen?
    reg        n_in, n_new;       // line n: inside? a freshly fetched source line?
    reg [10:0] n_sy;              // line n's source line
    reg [3:0]  n_sub;             // ... and how many times it has been shown before
    reg [24:2] line_addr;         // where the last fetch started in chip RAM (words)

    // line m, worked out from line n
    reg        m_in, m_new;
    reg [10:0] m_sy;
    reg [3:0]  m_sub;
    always @(*) begin
        m_in = 1'b0; m_new = 1'b0; m_sy = n_sy; m_sub = n_sub;
        if (y2 == pos_y && height != 11'd0) begin
            m_in = 1'b1; m_new = 1'b1; m_sy = 11'd0; m_sub = 4'd0;      // the screen's first line
        end else if (n_in) begin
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
    reg [10:0] f_words;           // words in a line (1 .. 1024)
    reg [24:2] f_addr;            // the line's first word in chip RAM
    reg [11:0] f_pend;            // words taken by Mira whose answers haven't come yet
    reg [11:0] f_drop;            // answers still to come for a fetch given up on: thrown away
    wire       clr_under = req && we && !is_pal && reg_sel[9:2] == 8'h0B;
    // Words a line needs: WIDTH pixels << DEPTH bits each, rounded up to words.
    /* verilator lint_off UNUSEDSIGNAL */
    wire [16:0] line_bits = {5'd0, width} << depth;
    /* verilator lint_on UNUSEDSIGNAL */
    wire [11:0] need_words = line_bits[16:5] + {11'd0, line_bits[4:0] != 5'd0};
    wire [10:0] words = (need_words > 12'd1024) ? 11'd1024 : need_words[10:0];   // (at most a line buffer)

    // The two line buffers: 2 x 1024 words.
    reg [31:0] lbuf [0:2047];

    wire       disp_next = n_new ? ~disp : disp;              // what line n shows
    // The screen's first line: fetched two lines ahead (the lines above the screen show
    // neither buffer), so it too has two line times; its buffer is the one line n won't show.
    // If those lines weren't clear (the registers changed in the middle of a picture, and the
    // old screen ran on), it's fetched one line ahead instead, as it always was: the screen
    // restarts at its first line whatever came before.
    reg        first_early;                                   // the early fetch happened
    wire       early_first = y3 == pos_y && height != 11'd0 && !n_in && !m_in;
    wire       late_first  = m_new && m_sy == 11'd0 && !first_early;
    wire       fetch_first = early_first || late_first;
    wire       fetch_next  = n_new && n_in && n_sy + 11'd1 < height;
    wire [24:2] f_next = fetch_first ? base : line_addr + {9'd0, stride};   // line_addr: the last fetch's

    wire        taken    = m_req && m_ready;                 // a word asked for, taken by Mira
    wire        arrive   = m_valid;
    wire        keep     = arrive && f_drop == 12'd0 && f_busy;
    wire [10:0] issued_n = f_issued + {10'd0, taken};
    wire [11:0] pend_n   = f_pend + {11'd0, taken} - {11'd0, arrive};

    always @(posedge clk) begin
        if (reset) begin
            disp <= 1'b0; cur_in <= 1'b0; n_in <= 1'b0; n_new <= 1'b0; n_sy <= 11'd0; n_sub <= 4'd0;
            f_busy <= 1'b0; m_req <= 1'b0; line_addr <= 23'd0;
            f_pend <= 12'd0; f_drop <= 12'd0; underruns <= 16'd0; first_early <= 1'b0;
        end else begin
            f_pend   <= pend_n;
            f_issued <= issued_n;
            // ---- asking: a word whenever Mira takes the last one ----
            m_req <= 1'b0;
            if (f_busy && issued_n != f_words) begin
                m_req  <= 1'b1;
                m_word <= f_addr[AW+1:2] + {{(AW-11){1'b0}}, issued_n};
            end
            // ---- the answers, in order, whenever they come ----
            if (arrive && f_drop != 12'd0) f_drop <= f_drop - 12'd1;     // a given-up fetch's: away
            if (keep) begin
                lbuf[{f_buf, f_got[9:0]}] <= m_data;
                f_got <= f_got + 11'd1;
                if (f_got + 11'd1 == f_words) f_busy <= 1'b0;
            end
            if (clr_under) underruns <= 16'd0;
            // ---- the line boundary (last: a new fetch replaces the above) ----
            if (line_end) begin
                disp   <= disp_next;
                cur_in <= n_in;
                n_in   <= m_in;
                n_new  <= m_new;
                n_sy   <= m_sy;
                n_sub  <= m_sub;
                // Line n begins now: if it shows a new source line, is that line all here?
                if (n_new && f_busy && !(keep && f_got + 11'd1 == f_words) && underruns != 16'hFFFF)
                    underruns <= underruns + 16'd1;
                // A fetch starts (into the buffer line n won't show): for the screen's first
                // line, two lines ahead; and as soon as line n begins a source line, for the
                // next source line (the other buffer is free from now on).
                if (early_first)                    first_early <= 1'b1;
                else if (m_new && m_sy == 11'd0)    first_early <= 1'b0;
                if (fetch_first || fetch_next) begin
                    line_addr <= f_next;
                    f_addr    <= f_next;
                    f_buf     <= ~disp_next;
                    f_words   <= words;
                    f_issued  <= 11'd0;
                    f_got     <= 11'd0;
                    f_busy    <= words != 11'd0;
                    f_drop    <= pend_n;                      // anything still on its way is old
                    m_req     <= 1'b0;
                end
            end
        end
    end

    // ======================================================================
    // Pixels: three stages after the beam
    // ======================================================================
    // Across the line: the source pixel under the beam. The counters are kept
    // for the beam's NEXT column, so they're right when it gets there.
    wire [11:0] xn = (x == H_LAST) ? 12'd0 : x + 12'd1;
    reg        h_in;
    reg [11:0] sx;                // source pixel
    reg [3:0]  hsub;              // output pixels shown of it so far
    always @(posedge clk) begin
        if (reset) begin
            h_in <= 1'b0;
        end else if (xn == pos_x && width != 12'd0) begin
            h_in <= 1'b1; sx <= 12'd0; hsub <= 4'd0;
        end else if (h_in) begin
            if (hsub < sx_last) hsub <= hsub + 4'd1;
            else begin
                hsub <= 4'd0;
                if (sx + 12'd1 >= width) h_in <= 1'b0;
                else sx <= sx + 12'd1;
            end
        end
    end

    // The cursor: which of its rows this line shows (decided as the line begins),
    // and which of its columns is under the beam (counted like the screen's).
    reg        c_vin, c_hin;
    reg [4:0]  crow, ccol;
    reg [3:0]  cvsub, chsub;
    always @(posedge clk) begin
        if (reset) begin
            c_vin <= 1'b0;
        end else if (line_end) begin
            if (y1 == cur_y) begin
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
    end
    always @(posedge clk) begin
        if (reset) begin
            c_hin <= 1'b0;
        end else if (xn == cur_x) begin
            c_hin <= 1'b1; ccol <= 5'd0; chsub <= 4'd0;
        end else if (c_hin) begin
            if (chsub < cs_last) chsub <= chsub + 4'd1;
            else begin
                chsub <= 4'd0;
                if (ccol == 5'd31) c_hin <= 1'b0;
                else ccol <= ccol + 5'd1;
            end
        end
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
    reg [23:0] s2_pal;
    reg [23:0] s2_rgb16, s2_rgb32;
    reg        s2_is16, s2_is32, s2_in, s2_on;
    reg [23:0] s2_bg;
    reg [1:0]  s2_cp;
    always @(posedge clk) begin
        s2_cp    <= s1_cp;
        s2_pal   <= palette[index];
        // RGB 5:6:5 to 8:8:8: repeat the top bits in the new low bits (31 -> 255, not 248)
        s2_rgb16 <= {s1_half[15:11], s1_half[15:13], s1_half[10:5], s1_half[10:9], s1_half[4:0], s1_half[4:2]};
        s2_rgb32 <= s1_word[23:0];
        s2_is16  <= depth == 3'd4;
        s2_is32  <= depth == 3'd5;
        s2_in    <= s1_in;
        s2_on    <= enable;
        s2_bg    <= {bg_r, bg_g, bg_b};      // (bg_* is already a clock behind the beam: it joins here)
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
