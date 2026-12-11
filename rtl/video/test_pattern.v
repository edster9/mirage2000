// ============================================================================
// Mirage 2000 — test_pattern.v
// ============================================================================
// A "color picker" for the 1280 x 720 picture: given the beam position (x, y),
// it answers "what color is this pixel?" one clock later. No memory, just logic
// and one register stage. The patterns are chosen to check a real monitor:
//
//   0  Color bars      white, yellow, cyan, green, magenta, red, blue, black
//                      (8 bars of 160 pixels)
//   1  Ramps           red, green, blue and gray, each in 256 steps of 4 pixels:
//                      smooth = the monitor shows all 8 bits of each color
//   2  Geometry        a 1-pixel white frame on the very edge (any pixel cut off
//                      by the monitor shows here), a center cross, an 80-pixel
//                      grid (exactly 16 x 9 squares on a 16:9 picture) and a
//                      circle: round only if the monitor keeps the shape
//   3  Fine detail     1-pixel checkerboard (left), 1-pixel vertical lines (top
//                      right), 1-pixel horizontal lines (bottom right): crisp
//                      only if the monitor shows each pixel as exactly one of its own
//   4  Animated        moving colors: proves that frames keep coming
//   5/6/7 Solid red / green / blue (dead or stuck pixels)
//
// Colors are 8 bits per channel (0 = off, 255 = full): 16.7 million colors, as
// HDMI carries them. (The Mirage 64 had 4 bits per channel: 4,096 colors.)
// ============================================================================

`default_nettype none

module test_pattern (
    input  wire        clk,
    input  wire        en,          // only while the test pattern is shown
    input  wire [10:0] x,           // beam column (only 0..1279 matter here)
    input  wire [9:0]  y,           // beam line   (only 0..719 matter here)
    input  wire [7:0]  frame,       // frame counter, for the animation
    input  wire [2:0]  sel,         // which pattern
    output reg  [7:0]  r,           // (registered: the color of (x, y), one clock later)
    output reg  [7:0]  g,
    output reg  [7:0]  b
);

    // ---- 0. Color bars: which of the 8 bars (160 pixels each) ---------------
    // Eight comparisons and a sum: x >= 160 adds 1, x >= 320 adds 1, ...
    // (Dividing by 160 would need a divider; comparing is cheap.)
    wire [2:0] bar = {2'd0, x >= 11'd160} + {2'd0, x >= 11'd320} + {2'd0, x >= 11'd480} +
                     {2'd0, x >= 11'd640} + {2'd0, x >= 11'd800} + {2'd0, x >= 11'd960} +
                     {2'd0, x >= 11'd1120};
    // TV test bars go white, yellow, cyan, green, magenta, red, blue, black.
    // Write the bar number in binary (b2 b1 b0) and it turns out:
    //   red = NOT b1,  green = NOT b2,  blue = NOT b0
    wire bar_r = ~bar[1], bar_g = ~bar[2], bar_b = ~bar[0];

    // ---- 1. Ramps: 256 levels across the middle 1024 pixels -------------------
    // Left of x = 128: 0; right of x = 1151: 255; between: (x - 128) / 4,
    // and dividing by 4 is free: it's just taking the wires from bit 2 up.
    /* verilator lint_off UNUSEDSIGNAL */
    wire [10:0] xr    = x - 11'd128;                 // (the bits we drop ARE the divide by 4)
    /* verilator lint_on UNUSEDSIGNAL */
    wire [7:0]  level = (x < 11'd128) ? 8'd0 : (x >= 11'd1152) ? 8'd255 : xr[9:2];
    wire [1:0]  band  = (y < 10'd180) ? 2'd0 : (y < 10'd360) ? 2'd1 : (y < 10'd540) ? 2'd2 : 2'd3;

    // ---- 2. Geometry -------------------------------------------------------
    // Grid lines every 80 pixels. 80 = 16 x 5, so x is a multiple of 80 when
    // its low 4 bits are 0 (a multiple of 16) and x / 16 (the wires from bit 4
    // up) is a multiple of 5. "% 5" of a 7-bit number is a small piece of logic.
    wire on_grid = (x[3:0] == 4'd0 && x[10:4] % 7'd5 == 7'd0) ||
                   (y[3:0] == 4'd0 && y[9:4] % 6'd5 == 6'd0);
    wire on_edge = (x == 11'd0) || (x == 11'd1279) || (y == 10'd0) || (y == 10'd719);
    wire on_cross = (x == 11'd639) || (x == 11'd640) || (y == 10'd359) || (y == 10'd360);
    // The circle: centre (640, 360), radius 320. A point is on it when
    // dx*dx + dy*dy is close to 320*320 = 102,400 (within +-640: a ring about
    // 2 pixels wide). Two multipliers: the FPGA has DSP blocks for exactly this.
    wire signed [11:0] dx  = $signed({1'b0, x}) - 12'sd640;
    wire signed [11:0] dy  = $signed({2'b0, y}) - 12'sd360;
    wire signed [23:0] dx2 = dx * dx;                   // (12 x 12 bits -> 24: never negative)
    wire signed [23:0] dy2 = dy * dy;
    wire signed [23:0] d2  = dx2 + dy2;                 // at most 1009^2 + 749^2: fits easily
    wire on_circle = (d2 >= 24'sd101760) && (d2 <= 24'sd103040);

    // ---- 3. Fine detail: 1-pixel patterns ------------------------------------
    wire fine = (x < 11'd640) ? (x[0] ^ y[0])          // checkerboard
              : (y < 10'd360) ? x[0]                    // vertical lines
                              : y[0];                   // horizontal lines

    // ---- 4. Animation: the colors slide with the frame number ----------------
    wire [7:0] anim_r = x[8:1] + {frame[6:0], 1'b0};    // moves right 2 steps a frame
    wire [7:0] anim_g = y[8:1] - frame;                 // moves up
    wire [7:0] anim_b = anim_r ^ anim_g;

    always @(posedge clk) if (en) begin
        case (sel)
            3'd0: begin                                  // color bars
                r <= {8{bar_r}};  g <= {8{bar_g}};  b <= {8{bar_b}};
            end
            3'd1: begin                                  // ramps: red, green, blue, gray
                r <= (band == 2'd0 || band == 2'd3) ? level : 8'd0;
                g <= (band == 2'd1 || band == 2'd3) ? level : 8'd0;
                b <= (band == 2'd2 || band == 2'd3) ? level : 8'd0;
            end
            3'd2: begin                                  // geometry on dark blue
                if (on_edge || on_cross || on_circle) begin
                    r <= 8'd255;  g <= 8'd255;  b <= 8'd255;
                end else if (on_grid) begin
                    r <= 8'd96;   g <= 8'd112;  b <= 8'd160;
                end else begin
                    r <= 8'd0;    g <= 8'd16;   b <= 8'd64;
                end
            end
            3'd3: begin                                  // fine detail
                r <= {8{fine}};  g <= {8{fine}};  b <= {8{fine}};
            end
            3'd4: begin                                  // animated
                r <= anim_r;  g <= anim_g;  b <= anim_b;
            end
            3'd5:    begin r <= 8'd255; g <= 8'd0;   b <= 8'd0;   end
            3'd6:    begin r <= 8'd0;   g <= 8'd255; b <= 8'd0;   end
            default: begin r <= 8'd0;   g <= 8'd0;   b <= 8'd255; end
        endcase
    end

endmodule

`default_nettype wire
