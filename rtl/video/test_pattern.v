// ============================================================================
// Mirage 2000 — test_pattern.v
// ============================================================================
// A "color picker" for the 1920 x 1080 picture: given the beam position (x, y),
// it answers "what color is this pixel?" one clock later. No memory, just logic
// and one register stage. The patterns are chosen to check a real monitor:
//
//   0  Color bars      white, yellow, cyan, green, magenta, red, blue, black
//                      (8 bars of 240 pixels)
//   1  Ramps           red, green, blue and gray bands (270 lines each), each a
//                      ramp of 256 steps of 4 pixels across the middle 1024:
//                      smooth = the monitor shows all 8 bits of each color
//   2  Geometry        a 1-pixel white frame on the very edge (any pixel cut off
//                      by the monitor shows here), a center cross, a 120-pixel
//                      grid (exactly 16 x 9 squares on a 16:9 picture) and a
//                      circle: round only if the monitor keeps the shape
//   3  Fine detail     1-pixel checkerboard (left), 1-pixel vertical lines (top
//                      right), 1-pixel horizontal lines (bottom right): crisp
//                      only if the monitor shows each pixel as exactly one of its
//                      own (on a 1080p panel: only when we send it 1080p)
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
    input  wire [11:0] x,           // beam column (only 0..1919 matter here)
    input  wire [10:0] y,           // beam line   (only 0..1079 matter here)
    input  wire [7:0]  frame,       // frame counter, for the animation
    input  wire [2:0]  sel,         // which pattern
    output reg  [7:0]  r,           // (registered: the color of (x, y), one clock later)
    output reg  [7:0]  g,
    output reg  [7:0]  b
);

    // ---- 0. Color bars: which of the 8 bars (240 pixels each) ---------------
    // Seven comparisons and a sum: x >= 240 adds 1, x >= 480 adds 1, ...
    // (Dividing by 240 would need a divider; comparing is cheap.)
    wire [2:0] bar = {2'd0, x >= 12'd240}  + {2'd0, x >= 12'd480}  + {2'd0, x >= 12'd720} +
                     {2'd0, x >= 12'd960}  + {2'd0, x >= 12'd1200} + {2'd0, x >= 12'd1440} +
                     {2'd0, x >= 12'd1680};
    // TV test bars go white, yellow, cyan, green, magenta, red, blue, black.
    // Write the bar number in binary (b2 b1 b0) and it turns out:
    //   red = NOT b1,  green = NOT b2,  blue = NOT b0
    wire bar_r = ~bar[1], bar_g = ~bar[2], bar_b = ~bar[0];

    // ---- 1. Ramps: 256 levels across the middle 1024 pixels -------------------
    // Left of x = 448: 0; right of x = 1471: 255; between: (x - 448) / 4,
    // and dividing by 4 is free: it's just taking the wires from bit 2 up.
    /* verilator lint_off UNUSEDSIGNAL */
    wire [11:0] xr    = x - 12'd448;                 // (the bits we drop ARE the divide by 4)
    /* verilator lint_on UNUSEDSIGNAL */
    wire [7:0]  level = (x < 12'd448) ? 8'd0 : (x >= 12'd1472) ? 8'd255 : xr[9:2];
    wire [1:0]  band  = (y < 11'd270) ? 2'd0 : (y < 11'd540) ? 2'd1 : (y < 11'd810) ? 2'd2 : 2'd3;

    // ---- 2. Geometry -------------------------------------------------------
    // Grid lines every 120 pixels. 120 = 8 x 15, so x is a multiple of 120 when
    // its low 3 bits are 0 (a multiple of 8) and x / 8 (the wires from bit 3
    // up) is a multiple of 15. "% 15" of a 9-bit number is a small piece of logic.
    wire on_grid = (x[2:0] == 3'd0 && x[11:3] % 9'd15 == 9'd0) ||
                   (y[2:0] == 3'd0 && y[10:3] % 8'd15 == 8'd0);
    wire on_edge = (x == 12'd0) || (x == 12'd1919) || (y == 11'd0) || (y == 11'd1079);
    wire on_cross = (x == 12'd959) || (x == 12'd960) || (y == 11'd539) || (y == 11'd540);
    // The circle: centre (960, 540), radius 480. A point is on it when
    // dx*dx + dy*dy is close to 480*480 = 230,400 (within +-960: a ring about
    // 2 pixels wide). Two multipliers: the FPGA has DSP blocks for exactly this.
    wire signed [12:0] dx  = $signed({1'b0, x}) - 13'sd960;
    wire signed [12:0] dy  = $signed({2'b0, y}) - 13'sd540;
    wire signed [25:0] dx2 = dx * dx;                   // (13 x 13 bits -> 26: never negative)
    wire signed [25:0] dy2 = dy * dy;
    wire signed [25:0] d2  = dx2 + dy2;                 // at most 1239^2 + 584^2: fits easily
    wire on_circle = (d2 >= 26'sd229440) && (d2 <= 26'sd231360);

    // ---- 3. Fine detail: 1-pixel patterns ------------------------------------
    wire fine = (x < 12'd960) ? (x[0] ^ y[0])          // checkerboard
              : (y < 11'd540) ? x[0]                    // vertical lines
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
