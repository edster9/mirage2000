// ============================================================================
// Mirage 2000 — the first design on the board (boards/tang_console/bringup/bringup.v)
// ============================================================================
// Before the whole computer: the smallest design that answers board day's first
// questions, one at a time. `make bringup` builds it; `make bringup-load` puts it
// in the FPGA's SRAM (gone at power-off; the flash is never written).
//
//   the clocks    50 -> 148.75 / 743.75 MHz, the same PLL as the computer
//   the picture   1080p60 through the computer's own dvi_out.v: a white frame at the
//                 screen's very edge, eight colour bars, three ramps, a moving square
//   the LED       blinks once a second
//   the serial    115200 baud, a line a second: a count, the PLL's lock, the
//                 reset button and the microSD's card-detect as the pins read
// ============================================================================

`default_nettype none

module mirage2000_bringup (
    input  wire       clk50,
    input  wire       btn_reset_n,
    input  wire       sd_cd_n,
    output wire       uart_tx,
    output wire [2:0] tmds_d_p, tmds_d_n,
    output wire       tmds_clk_p, tmds_clk_n,
    output wire       led_heartbeat,
    output wire       led_ddr3              // (here: lit when the PLL is locked)
);
    wire clk, clk_5x, lock_v;
    Gowin_PLL_Video pll_v (.clkin(clk50), .clkout0(clk), .clkout1(clk_5x), .lock(lock_v), .enclk0(1'b1), .enclk1(1'b1));
    assign led_ddr3 = ~lock_v;              // (the LEDs light at 0)

    // ---- The picture: 1920x1080 at 60 Hz (2200 x 1125 clocks, both syncs positive) ----
    reg [11:0] x = 12'd0;
    reg [10:0] y = 11'd0;
    reg [10:0] sq = 11'd0;                  // the square's place: 4 pixels a frame
    wire x_last = (x == 12'd2199);
    wire y_last = (y == 11'd1124);
    always @(posedge clk) begin
        x <= x_last ? 12'd0 : x + 12'd1;
        if (x_last) begin
            y <= y_last ? 11'd0 : y + 11'd1;
            if (y_last) sq <= (sq >= 11'd1796) ? 11'd0 : sq + 11'd4;
        end
    end

    // (a clock for the comparisons, a clock for the colour)
    reg        de1 = 1'b0, hs1 = 1'b0, vs1 = 1'b0, frame1 = 1'b0, square1 = 1'b0;
    reg [1:0]  band1 = 2'd0;
    reg [2:0]  bar1 = 3'd0;
    reg [7:0]  ramp1 = 8'd0;
    reg [7:0]  bar_x = 8'd0;                // 0..239 inside a bar
    reg [2:0]  bar = 3'd0;
    always @(posedge clk) begin
        if (x_last)               begin bar_x <= 8'd0; bar <= 3'd0; end
        else if (bar_x == 8'd239) begin bar_x <= 8'd0; bar <= bar + 3'd1; end
        else                      bar_x <= bar_x + 8'd1;
        de1     <= (x < 12'd1920) && (y < 11'd1080);
        hs1     <= (x >= 12'd2008) && (x < 12'd2052);
        vs1     <= (y >= 11'd1084) && (y < 11'd1089);
        frame1  <= (x == 12'd0) || (x == 12'd1919) || (y == 11'd0) || (y == 11'd1079);
        square1 <= (x >= {1'b0, sq}) && (x < {1'b0, sq} + 12'd120) && (y >= 11'd880) && (y < 11'd1000);
        band1   <= (y < 11'd540) ? 2'd0 : (y < 11'd640) ? 2'd1 : (y < 11'd740) ? 2'd2 : 2'd3;
        bar1    <= bar;
        ramp1   <= x[10:3];                 // 0..239 across the screen
    end
    reg       de = 1'b0, hsync = 1'b0, vsync = 1'b0;
    reg [7:0] r = 8'd0, g = 8'd0, b = 8'd0;
    always @(posedge clk) begin
        de <= de1; hsync <= hs1; vsync <= vs1;
        if (frame1)       {r, g, b} <= 24'hFFFFFF;
        else if (square1) {r, g, b} <= 24'hFF8800;
        else case (band1)
            // white, yellow, cyan, green, magenta, red, blue, black
            2'd0:    {r, g, b} <= {{8{~bar1[1]}}, {8{~bar1[2]}}, {8{~bar1[0]}}};
            2'd1:    {r, g, b} <= {ramp1, 16'd0};
            2'd2:    {r, g, b} <= {8'd0, ramp1, 8'd0};
            default: {r, g, b} <= {16'd0, ramp1};
        endcase
    end
    dvi_out hdmi (
        .clk(clk), .clk_5x(clk_5x), .reset(1'b0), .r(r), .g(g), .b(b), .hsync(hsync), .vsync(vsync), .de(de),
        .tmds_d_p(tmds_d_p), .tmds_d_n(tmds_d_n), .tmds_clk_p(tmds_clk_p), .tmds_clk_n(tmds_clk_n)
    );

    // ---- The LED and the serial report: on the 50 MHz clock (they work without the PLL) ----
    reg [25:0] tick = 26'd0;
    reg [15:0] count = 16'd0;
    wire second = (tick == 26'd49_999_999);
    always @(posedge clk50) begin
        tick <= second ? 26'd0 : tick + 26'd1;
        if (second) count <= count + 16'd1;
    end
    assign led_heartbeat = (tick >= 26'd25_000_000);

    reg [2:0] in1 = 3'd0, in2 = 3'd0;       // the pins and the lock, brought to this clock
    always @(posedge clk50) {in2, in1} <= {in1, {lock_v, btn_reset_n, sd_cd_n}};

    // the pixel clock, measured against clk50: clk / 64, counted for 2^20 clocks of clk50
    // (~21 ms). 148.75 MHz -> 48,742 (hex BE66)
    reg [5:0]  div = 6'd0;
    always @(posedge clk) div <= div + 6'd1;
    reg [2:0]  ds = 3'd0;
    reg [15:0] n = 16'd0, mhz = 16'd0;
    always @(posedge clk50) begin
        ds <= {ds[1:0], div[5]};
        if (tick[19:0] == 20'd0)       begin mhz <= n; n <= 16'd0; end
        else if (ds[1] && !ds[2])      n <= n + 16'd1;
    end

    function [7:0] hex(input [3:0] v);
        hex = (v < 4'd10) ? 8'h30 + {4'd0, v} : 8'h37 + {4'd0, v};
    endfunction
    function [7:0] bit01(input v);
        bit01 = v ? "1" : "0";
    endfunction
    localparam N = 54;
    wire [8*N-1:0] line = {"Mirage 2000 bring-up ",
        hex(count[15:12]), hex(count[11:8]), hex(count[7:4]), hex(count[3:0]),
        " lock=", bit01(in2[2]), " btn=", bit01(in2[1]), " cd=", bit01(in2[0]),
        " clk=", hex(mhz[15:12]), hex(mhz[11:8]), hex(mhz[7:4]), hex(mhz[3:0]), 8'h0D, 8'h0A};

    reg [8*N-1:0] text = {8*N{1'b0}};
    reg [6:0]     left = 7'd0;              // characters still to send
    reg [9:0]     shift = 10'h3FF;          // start bit, 8 bits, stop bit
    reg [3:0]     bits = 4'd0;
    reg [8:0]     baud = 9'd0;              // 50 MHz / 434 = 115,207
    assign uart_tx = shift[0];
    always @(posedge clk50) begin
        if (second) begin
            text <= line; left <= N;
        end else if (bits != 4'd0) begin
            if (baud == 9'd433) begin
                baud <= 9'd0; shift <= {1'b1, shift[9:1]}; bits <= bits - 4'd1;
            end else baud <= baud + 9'd1;
        end else if (left != 7'd0) begin
            shift <= {1'b1, text[8*N-1 -: 8], 1'b0}; bits <= 4'd10; baud <= 9'd0;
            text  <= {text[8*N-9:0], 8'd0};
            left  <= left - 7'd1;
        end
    end
endmodule

`default_nettype wire
