// ============================================================================
// Mirage 2000 — the keyboard and the mouse on the board: the Tang Console's two
// USB-A ports to Ida's pins (boards/tang_console/usb_input.v)
// ============================================================================
// Ida (rtl/ida/ida.v) takes the keyboard and the mouse as EVENTS on pins: "USB
// key N went down / up", "the mouse moved dx, dy with these buttons". On the lab
// bench your PC's keyboard and mouse make them; on the board, this: one USB host
// per USB-A port (nand2mario's usb_hid_host, third_party/usb_hid_host,
// Apache-2.0: a small USB 1.1 host that finds a low-speed keyboard, mouse or
// gamepad on two pins, at 12 MHz, and passes on its "report" every few ms).
//
// That one speaks low speed only. Many mice and all wireless receivers are full
// speed, so each port has a second host next to it, ours (usb_fs_host.v, at
// 48 MHz). A device shows its speed by the line it pulls high; when ours sees a
// full-speed one, it takes the pins and holds the other in reset (which lets go
// of them). Never both.
//
// A keyboard's report is the keys held NOW (the modifiers and up to 4 keys); Ida
// wants changes. So each report is compared with the one before (the Mirage 64's
// usb_keyboard.v, which ran on its board):
//   modifiers: each bit that changed  -> key 224 + bit, down or up
//   keys:      in the old report only -> up;  in the new one only -> down
// A mouse's report is already a change (dx, dy, the wheel's steps since the last
// one) and the buttons: one event on Ida's mouse pins. (The wheel: from the
// full-speed host only; usb_hid_host reads a report's first three bytes.)
//
// A report crosses from its host's clock to ours as a snapshot plus a flag that
// flips; the snapshot sits still for milliseconds, long after the flip is seen.
// Either port takes either device (a keyboard in one, a mouse in the other, the
// Mirage 2000's way). Two keyboards typing on the very same clock could lose
// one key event: not a case to design for.
// ============================================================================

`default_nettype none

module usb_input (
    input  wire        clk,             // ours: 148.5 MHz
    input  wire        reset,
    input  wire        clk_usb,         // 12 MHz
    input  wire        clk48,           // 48 MHz
    inout  wire        usb1_dp, usb1_dm,
    inout  wire        usb2_dp, usb2_dm,
    // Ida's pins (system_top)
    output wire        key_valid,
    output wire [7:0]  key_code,
    output wire        key_down,
    output wire        mouse_valid,
    output wire [7:0]  mouse_dx,
    output wire [7:0]  mouse_dy,
    output wire [2:0]  mouse_buttons,
    output wire [7:0]  mouse_wheel,
    output wire [63:0] spy2             // port 2's full-speed host, for the recorder (usb_spy.v)
);
    wire       kv1, kv2, kd1, kd2, mv1, mv2;
    wire [7:0] kc1, kc2, mx1, mx2, my1, my2, mw1, mw2;
    wire [2:0] mb1, mb2;
    usb_port port1 (.clk(clk), .reset(reset), .clk_usb(clk_usb), .clk48(clk48), .usb_dp(usb1_dp), .usb_dm(usb1_dm),
                    .key_valid(kv1), .key_code(kc1), .key_down(kd1),
                    .mouse_valid(mv1), .mouse_dx(mx1), .mouse_dy(my1), .mouse_buttons(mb1), .mouse_wheel(mw1), .spy());
    usb_port port2 (.clk(clk), .reset(reset), .clk_usb(clk_usb), .clk48(clk48), .usb_dp(usb2_dp), .usb_dm(usb2_dm),
                    .key_valid(kv2), .key_code(kc2), .key_down(kd2),
                    .mouse_valid(mv2), .mouse_dx(mx2), .mouse_dy(my2), .mouse_buttons(mb2), .mouse_wheel(mw2), .spy(spy2));
    assign key_valid     = kv1 | kv2;
    assign key_code      = kv1 ? kc1 : kc2;
    assign key_down      = kv1 ? kd1 : kd2;
    assign mouse_valid   = mv1 | mv2;
    assign mouse_dx      = mv1 ? mx1 : mx2;
    assign mouse_dy      = mv1 ? my1 : my2;
    assign mouse_buttons = mv1 ? mb1 : mb2;
    assign mouse_wheel   = mv1 ? mw1 : mw2;
endmodule

// ---- One USB-A port ---------------------------------------------------------
module usb_port (
    input  wire       clk,
    input  wire       reset,
    input  wire       clk_usb,
    input  wire       clk48,
    inout  wire       usb_dp,
    inout  wire       usb_dm,
    output reg        key_valid,
    output reg  [7:0] key_code,
    output reg        key_down,
    output reg        mouse_valid,
    output reg  [7:0] mouse_dx,
    output reg  [7:0] mouse_dy,
    output reg  [2:0] mouse_buttons,
    output reg  [7:0] mouse_wheel,
    output wire [63:0] spy              // the full-speed host's, for usb_spy.v
);
    // ---- Full speed, at 48 MHz -----------------------------------------------------------
    reg rst_f1 = 1'b1, rst_f2 = 1'b1;
    always @(posedge clk48) {rst_f2, rst_f1} <= {rst_f1, reset};
    wire        fs_active, fs_oe, fs_dp, fs_dm, fs_flip_k, fs_flip_m;
    wire [39:0] fs_snap_k;                  // {key4, key3, key2, key1, modifiers}
    wire [26:0] fs_snap_m;                  // {wheel, buttons, dy, dx}
    /* verilator lint_off PINCONNECTEMPTY */
    usb_fs_host fs (
        .clk(clk48), .rst(rst_f2), .dp_i(usb_dp), .dm_i(usb_dm), .oe(fs_oe), .dp_o(fs_dp), .dm_o(fs_dm),
        .active(fs_active), .k_flip(fs_flip_k), .k_snap(fs_snap_k), .m_flip(fs_flip_m), .m_snap(fs_snap_m), .spy(spy)
    );
    /* verilator lint_on PINCONNECTEMPTY */

    // ---- The pins: one driver, for whichever host is sending --------------------------------
    // (the full-speed one first; the other is in reset then, and lets go)
    wire ls_oe, ls_dp, ls_dm;
    wire pin_oe = fs_oe | ls_oe;
    assign usb_dp = pin_oe ? (fs_oe ? fs_dp : ls_dp) : 1'bz;
    assign usb_dm = pin_oe ? (fs_oe ? fs_dm : ls_dm) : 1'bz;

    // ---- Low speed, at 12 MHz ------------------------------------------------------------
    reg rst_u1 = 1'b1, rst_u2 = 1'b1;
    always @(posedge clk_usb) {rst_u2, rst_u1} <= {rst_u1, reset | fs_active};
    wire [1:0] typ;
    wire       report;
    wire [7:0] mods, k1, k2, k3, k4, mbtn;
    wire signed [7:0] mdx, mdy;
    /* verilator lint_off PINCONNECTEMPTY */
    usb_hid_host host (
        .usbclk(clk_usb), .usbrst_n(!rst_u2), .usb_dm(usb_dm), .usb_dp(usb_dp),
        .usb_dm_o(ls_dm), .usb_dp_o(ls_dp), .usb_oe(ls_oe),
        .typ(typ), .report(report), .conerr(),
        .key_modifiers(mods), .key1(k1), .key2(k2), .key3(k3), .key4(k4),
        .mouse_btn(mbtn), .mouse_dx(mdx), .mouse_dy(mdy),
        .game_l(), .game_r(), .game_u(), .game_d(),
        .game_a(), .game_b(), .game_x(), .game_y(), .game_sel(), .game_sta(),
        .dbg_hid_report()
    );
    /* verilator lint_on PINCONNECTEMPTY */

    // The latest keyboard state (when the keyboard goes away: nothing held), and the
    // latest mouse report.
    reg [39:0] snap_k = 40'd0;              // {key4, key3, key2, key1, modifiers}
    reg        flip_k = 1'b0;
    reg [18:0] snap_m = 19'd0;              // {buttons, dy, dx}
    reg        flip_m = 1'b0;
    always @(posedge clk_usb) begin
        if (report && typ == 2'd1) begin
            snap_k <= {k4, k3, k2, k1, mods};
            flip_k <= ~flip_k;
        end else if (typ != 2'd1 && snap_k != 40'd0) begin
            snap_k <= 40'd0;
            flip_k <= ~flip_k;
        end
        if (report && typ == 2'd2) begin
            snap_m <= {mbtn[2:0], mdy, mdx};
            flip_m <= ~flip_m;
        end
    end

    // ---- Our side ------------------------------------------------------------------
    // (index 0: the low-speed host's, 1: the full-speed one's)
    reg [1:0] fk1 = 2'd0, fk2 = 2'd0, seen_k = 2'd0;
    reg [1:0] fm1 = 2'd0, fm2 = 2'd0, seen_m = 2'd0;
    wire      m_fs = fm2[1] != seen_m[1];
    wire      k_fs = fk2[1] != seen_k[1];
    reg [39:0] cur, prev;
    reg [3:0]  step;                        // 0-7 modifiers, 8-11 old keys, 12-15 new keys
    reg        busy;
    reg        half;                        // each step: a clock to pick its keys, a clock to compare
    reg [7:0]  old_q, new_q;                //  (two clocks: one was too slow at 148.5 MHz; board prep)
    reg        mod_old, mod_new;
    reg        old_held, new_held;          // (worked out in the first clock too)

    function held(input [7:0] k, input [39:0] s);   // is key k in report s?
        held = (k == s[15:8]) || (k == s[23:16]) || (k == s[31:24]) || (k == s[39:32]);
    endfunction

    wire [7:0] old_key = old_q;
    wire [7:0] new_key = new_q;

    always @(posedge clk) begin
        key_valid   <= 1'b0;
        mouse_valid <= 1'b0;
        {fk2, fk1} <= {fk1, fs_flip_k, flip_k};
        {fm2, fm1} <= {fm1, fs_flip_m, flip_m};
        // the mouse: one event per report
        if (fm2 != seen_m) begin
            seen_m        <= fm2;
            mouse_valid   <= 1'b1;
            {mouse_wheel, mouse_buttons, mouse_dy, mouse_dx} <= m_fs ? fs_snap_m : {8'd0, snap_m};
        end
        // the keyboard: walk through a new report
        if (!busy) begin
            if (fk2 != seen_k) begin
                seen_k <= fk2;
                cur    <= k_fs ? fs_snap_k : snap_k;
                step   <= 4'd0;
                half   <= 1'b0;
                busy   <= 1'b1;
            end
        end else if (!half) begin               // pick this step's keys
            old_q   <= prev[8 + 8 * step[1:0] +: 8];
            new_q   <= cur[8 + 8 * step[1:0] +: 8];
            mod_old <= prev[step[2:0]];
            mod_new <= cur[step[2:0]];
            old_held <= held(prev[8 + 8 * step[1:0] +: 8], cur);
            new_held <= held(cur[8 + 8 * step[1:0] +: 8], prev);
            half    <= 1'b1;
        end else begin                          // compare them
            half <= 1'b0;
            if (step < 4'd8) begin
                if (mod_new != mod_old) begin
                    key_valid <= 1'b1;
                    key_code  <= 8'd224 + {5'd0, step[2:0]};
                    key_down  <= mod_new;
                end
            end else if (step < 4'd12) begin
                if (old_key >= 8'd4 && !old_held) begin             // (1-3 are error codes)
                    key_valid <= 1'b1;
                    key_code  <= old_key;
                    key_down  <= 1'b0;
                end
            end else begin
                if (new_key >= 8'd4 && !new_held) begin
                    key_valid <= 1'b1;
                    key_code  <= new_key;
                    key_down  <= 1'b1;
                end
            end
            step <= step + 4'd1;
            if (step == 4'd15) begin
                prev <= cur;
                busy <= 1'b0;
            end
        end
        if (reset) begin
            busy   <= 1'b0;
            prev   <= 40'd0;
            seen_k <= fk2;
            seen_m <= fm2;
        end
    end

    /* verilator lint_off UNUSEDSIGNAL */
    wire [4:0] unused = mbtn[7:3];
    /* verilator lint_on UNUSEDSIGNAL */
endmodule

`default_nettype wire
