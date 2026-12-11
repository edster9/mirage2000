// ============================================================================
// Mirage 2000 — video_timing.v  ("the beam position counter")
// ============================================================================
// Generates the timing of 1280 x 720 at 60 Hz ("720p", CEA-861 video mode 4)
// from a 74.25 MHz pixel clock. Everything else in the video system reads the
// beam position (x, y) and answers "what color belongs at this spot?".
//
// One LINE = 1650 pixel clocks:
//
//   x:  0 ........... 1279 | 1280 .. 1389 | 1390 .. 1429 | 1430 ...... 1649 |
//       visible pixels       front porch    HSYNC pulse    back porch
//       (1280)               (110)          (40, HIGH)     (220)
//
// One FRAME = 750 lines:
//
//   y:  0 ............ 719 | 720 .. 724 | 725 .. 729 | 730 ....... 749 |
//       visible lines        front porch  VSYNC (HIGH)  back porch
//       (720)                (5)          (5)           (20)
//
// 74,250,000 / 1650 = 45,000 lines per second
// 45,000 / 750      = 60 frames per second (exactly)
//
// The porches are a legacy of CRTs (time for the beam to fly back); HDMI keeps
// them, and every monitor and TV expects these exact numbers for 720p. Unlike
// VGA's 640 x 480, the sync pulses of the HD modes are "positive": normally LOW,
// HIGH during the pulse. (The Mirage 64 used 640 x 480 with negative pulses.)
// ============================================================================

`default_nettype none

module video_timing #(
    parameter integer H_VISIBLE = 1280,
    parameter integer H_FRONT   = 110,
    parameter integer H_SYNC    = 40,
    parameter integer H_BACK    = 220,
    parameter integer V_VISIBLE = 720,
    parameter integer V_FRONT   = 5,
    parameter integer V_SYNC    = 5,
    parameter integer V_BACK    = 20,
    parameter         SYNC_POS  = 1      // 1: sync pulses are HIGH (HD modes); 0: LOW (VGA)
) (
    input  wire        clk,              // pixel clock, 74.25 MHz
    input  wire        reset,
    output reg  [10:0] x,                // beam column: 0 .. 1649
    output reg  [9:0]  y,                // beam line:   0 .. 749
    output wire        active,           // 1 = (x, y) is a visible pixel
    output wire        hsync,            // horizontal sync (polarity: SYNC_POS)
    output wire        vsync,            // vertical sync
    output wire        vblank_start      // 1 for one clock when the visible picture has just ended
                                         // (x = 0, y = 720): the moment to change whatever shapes the
                                         // next picture, so no frame shows half old, half new
);

    // Boundaries, worked out as 32-bit integers, then cut to the counters'
    // widths *explicitly* (Verilator -Wall rejects silent truncation).
    localparam integer H_LAST_I = H_VISIBLE + H_FRONT + H_SYNC + H_BACK - 1;   // 1649
    localparam integer V_LAST_I = V_VISIBLE + V_FRONT + V_SYNC + V_BACK - 1;   // 749
    localparam integer H_SS_I   = H_VISIBLE + H_FRONT;                         // 1390
    localparam integer H_SE_I   = H_VISIBLE + H_FRONT + H_SYNC;                // 1430
    localparam integer V_SS_I   = V_VISIBLE + V_FRONT;                         // 725
    localparam integer V_SE_I   = V_VISIBLE + V_FRONT + V_SYNC;                // 730

    localparam [10:0] H_LAST       = H_LAST_I[10:0];
    localparam [9:0]  V_LAST       = V_LAST_I[9:0];
    localparam [10:0] H_VIS        = H_VISIBLE[10:0];
    localparam [9:0]  V_VIS        = V_VISIBLE[9:0];
    localparam [10:0] H_SYNC_START = H_SS_I[10:0];
    localparam [10:0] H_SYNC_END   = H_SE_I[10:0];
    localparam [9:0]  V_SYNC_START = V_SS_I[9:0];
    localparam [9:0]  V_SYNC_END   = V_SE_I[9:0];

    // The counter: x counts across a line; when x wraps, y moves down a line.
    always @(posedge clk) begin
        if (reset) begin
            x <= 11'd0;
            y <= 10'd0;
        end else if (x == H_LAST) begin
            x <= 11'd0;
            y <= (y == V_LAST) ? 10'd0 : y + 10'd1;
        end else begin
            x <= x + 11'd1;
        end
    end

    // Everything else is a comparison on (x, y).
    wire in_hsync = (x >= H_SYNC_START) && (x < H_SYNC_END);
    wire in_vsync = (y >= V_SYNC_START) && (y < V_SYNC_END);
    assign active      = (x < H_VIS) && (y < V_VIS);
    assign hsync       = SYNC_POS ? in_hsync : ~in_hsync;
    assign vsync       = SYNC_POS ? in_vsync : ~in_vsync;
    assign vblank_start = (x == 11'd0) && (y == V_VIS);

endmodule

`default_nettype wire
