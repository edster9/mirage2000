// ============================================================================
// Mirage 2000 — system_top.v  ("the motherboard")
// ============================================================================
// The top level of the *hardware*. Everything in rtl/ is synthesizable
// Verilog: it can be compiled onto an FPGA unchanged.
//
// The lab bench (sim/) may only talk to this module through its PORTS, the way
// lab equipment clips onto the pins of a real board: the "pin boundary" rule
// (ROADMAP.md, inherited from the Mirage 64). Read-only debug probes, if any,
// are declared in rtl/mirage2000.vlt (simulation only).
//
// Phase 0: the workbench. A heartbeat LED and the video output: 1280 x 720 at
//          60 Hz from the 74.25 MHz pixel clock, showing test patterns chosen
//          by three switches. No CPU yet.
//
// The video pins carry the picture as a monitor's cable would, before any
// encoding: 8 bits each of red, green and blue, the two sync pulses and DE
// ("data enable": 1 for a visible pixel). The board wrapper turns them into
// HDMI; the lab bench's virtual monitor reads them directly.
// ============================================================================

`default_nettype none

module system_top #(
    // The master clock's frequency: the 720p pixel clock. Everything timed in
    // seconds is computed from it (here: the heartbeat).
    parameter integer CLK_HZ = 74_250_000
) (
    input  wire       clk,        // master clock: CLK_HZ (74.25 MHz, the 720p pixel clock)
    input  wire       reset,      // active-high: while 1, the board is held in reset
    input  wire [2:0] sw,         // 3 board switches: the test pattern

    output reg        led,        // heartbeat LED: blinks once a second (the hardware is alive)

    // The video output (to the HDMI encoder on the board, or the virtual monitor)
    output reg        vid_hsync,  // horizontal sync (positive: HIGH during the pulse)
    output reg        vid_vsync,  // vertical sync   (positive)
    output reg        vid_de,     // 1 = a visible pixel
    output wire [7:0] vid_r,
    output wire [7:0] vid_g,
    output wire [7:0] vid_b
);

    // ---- Heartbeat: toggle the LED every half second ---------------------------
    localparam integer HALF_SECOND = CLK_HZ / 2;
    reg [26:0] beat;
    always @(posedge clk) begin
        if (reset) begin
            beat <= 27'd0;
            led  <= 1'b0;
        end else if (beat == HALF_SECOND[26:0] - 27'd1) begin
            beat <= 27'd0;
            led  <= ~led;
        end else begin
            beat <= beat + 27'd1;
        end
    end

    // ---- Video: the beam counter ----------------------------------------------
    wire [10:0] x;
    wire [9:0]  y;
    wire        active, hsync, vsync, vblank_start;
    video_timing timing (
        .clk(clk), .reset(reset),
        .x(x), .y(y), .active(active), .hsync(hsync), .vsync(vsync), .vblank_start(vblank_start)
    );

    // A frame counter, for the animated pattern. It counts when the visible picture
    // ends, so every pixel of a frame sees the same number.
    reg [7:0] frame;
    always @(posedge clk) begin
        if (reset)            frame <= 8'd0;
        else if (vblank_start) frame <= frame + 8'd1;
    end

    // ---- Video: what color is each pixel? -------------------------------------
    // The test pattern answers one clock after it sees (x, y). So the syncs and DE
    // go through one register too: all of them reach the pins on the same clock.
    test_pattern pattern (
        .clk(clk), .en(1'b1), .x(x), .y(y), .frame(frame), .sel(sw),
        .r(vid_r), .g(vid_g), .b(vid_b)
    );

    always @(posedge clk) begin
        vid_hsync <= hsync;
        vid_vsync <= vsync;
        vid_de    <= active;
    end

endmodule

`default_nettype wire
