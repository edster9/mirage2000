// ============================================================================
// Mirage 2000 — video_timing.v  ("the beam position counter")
// ============================================================================
// Generates the timing of 1920 x 1080 at 60 Hz ("1080p", CEA-861 video mode 16)
// from a 148.5 MHz pixel clock. Everything else in the video system reads the
// beam position (x, y) and answers "what color belongs at this spot?".
//
// One LINE = 2200 pixel clocks:
//
//   x:  0 ........... 1919 | 1920 .. 2007 | 2008 .. 2051 | 2052 ...... 2199 |
//       visible pixels       front porch    HSYNC pulse    back porch
//       (1920)               (88)           (44, HIGH)     (148)
//
// One FRAME = 1125 lines:
//
//   y:  0 ........... 1079 | 1080 .. 1083 | 1084 .. 1088 | 1089 ...... 1124 |
//       visible lines        front porch    VSYNC (HIGH)   back porch
//       (1080)               (4)            (5)            (36)
//
// 148,500,000 / 2200 = 67,500 lines per second
// 67,500 / 1125      = 60 frames per second (exactly)
//
// The porches are a legacy of CRTs (time for the beam to fly back); HDMI keeps
// them, and every monitor and TV expects these exact numbers for 1080p. Unlike
// VGA's 640 x 480, the sync pulses of the HD modes are "positive": normally LOW,
// HIGH during the pulse. (The Mirage 64 used 640 x 480 with negative pulses.)
//
// Why 1080p: it is the NATIVE resolution of the LCDs we use (and most others).
// Anything else goes through the monitor's own scaler, by fractions (720p is
// x1.5 on a 1080p panel): soft, uneven pixels. At 1080p every pixel is the
// panel's own, and the display chip scales our modes by WHOLE numbers.
// The fallback, if the board's HDMI pins can't carry 1080p60 (1.485 Gbit/s per
// wire): 720p, 74.25 MHz, with H 1280/110/40/220 and V 720/5/5/20.
// ============================================================================

`default_nettype none

module video_timing #(
    parameter integer H_VISIBLE = 1920,
    parameter integer H_FRONT   = 88,
    parameter integer H_SYNC    = 44,
    parameter integer H_BACK    = 148,
    parameter integer V_VISIBLE = 1080,
    parameter integer V_FRONT   = 4,
    parameter integer V_SYNC    = 5,
    parameter integer V_BACK    = 36,
    parameter         SYNC_POS  = 1      // 1: sync pulses are HIGH (HD modes); 0: LOW (VGA)
) (
    input  wire        clk,              // pixel clock, 148.5 MHz
    input  wire        reset,
    output reg  [11:0] x,                // beam column: 0 .. 2199
    output reg  [10:0] y,                // beam line:   0 .. 1124
    output wire        active,           // 1 = (x, y) is a visible pixel
    output wire        hsync,            // horizontal sync (polarity: SYNC_POS)
    output wire        vsync,            // vertical sync
    output wire        vblank_start      // 1 for one clock when the visible picture has just ended
                                         // (x = 0, y = 1080): the moment to change whatever shapes the
                                         // next picture, so no frame shows half old, half new
);

    // Boundaries, worked out as 32-bit integers, then cut to the counters'
    // widths *explicitly* (Verilator -Wall rejects silent truncation).
    localparam integer H_LAST_I = H_VISIBLE + H_FRONT + H_SYNC + H_BACK - 1;   // 2199
    localparam integer V_LAST_I = V_VISIBLE + V_FRONT + V_SYNC + V_BACK - 1;   // 1124
    localparam integer H_SS_I   = H_VISIBLE + H_FRONT;                         // 2008
    localparam integer H_SE_I   = H_VISIBLE + H_FRONT + H_SYNC;                // 2052
    localparam integer V_SS_I   = V_VISIBLE + V_FRONT;                         // 1084
    localparam integer V_SE_I   = V_VISIBLE + V_FRONT + V_SYNC;                // 1089

    localparam [11:0] H_LAST       = H_LAST_I[11:0];
    localparam [10:0] V_LAST       = V_LAST_I[10:0];
    localparam [11:0] H_VIS        = H_VISIBLE[11:0];
    localparam [10:0] V_VIS        = V_VISIBLE[10:0];
    localparam [11:0] H_SYNC_START = H_SS_I[11:0];
    localparam [11:0] H_SYNC_END   = H_SE_I[11:0];
    localparam [10:0] V_SYNC_START = V_SS_I[10:0];
    localparam [10:0] V_SYNC_END   = V_SE_I[10:0];

    // The counter: x counts across a line; when x wraps, y moves down a line.
    always @(posedge clk) begin
        if (reset) begin
            x <= 12'd0;
            y <= 11'd0;
        end else if (x == H_LAST) begin
            x <= 12'd0;
            y <= (y == V_LAST) ? 11'd0 : y + 11'd1;
        end else begin
            x <= x + 12'd1;
        end
    end

    // Everything else is a comparison on (x, y).
    wire in_hsync = (x >= H_SYNC_START) && (x < H_SYNC_END);
    wire in_vsync = (y >= V_SYNC_START) && (y < V_SYNC_END);
    assign active      = (x < H_VIS) && (y < V_VIS);
    assign hsync       = SYNC_POS ? in_hsync : ~in_hsync;
    assign vsync       = SYNC_POS ? in_vsync : ~in_vsync;
    assign vblank_start = (x == 12'd0) && (y == V_VIS);

endmodule

`default_nettype wire
