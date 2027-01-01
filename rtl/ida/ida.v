// ============================================================================
// Mirage 2000 — ida.v: Ida, the I/O chip (version 1: the keyboard and the mouse)
// ============================================================================
// Ida ("Input Devices Adapter") is the CIAs' successor: everything the machine
// hears from the outside world. Version 1 takes the keyboard and the mouse.
//
// They come in on pins, as EVENTS, the boundary the Mirage 64 used for its
// keyboard:
//   - a key went down or up: its USB code (the USB standard's key numbers:
//     4 = A, 40 = Enter, 225 = left Shift ...);
//   - the mouse moved (dx, dy: -128..127), its wheel turned and/or its buttons
//     changed;
//   - a tablet (or touchscreen: USB has both) points at a place on the picture:
//     an ABSOLUTE position, x 0..1919, y 0..1079. (The lab bench is one: where
//     your PC's pointer is over the picture. It can't be a mouse there: the lab
//     bench runs at a few percent of the real speed, and a mouse's moves, read
//     a few times a real second and accelerated, can't follow your hand.)
// Where they come from is not Ida's business: in the lab bench, from your PC's
// keyboard and mouse (SDL's key numbers ARE the USB numbers); on the board, from
// USB host cores in the board wrapper (nand2mario's usb_hid_host, as on the
// Mirage 64), one for each of the Tang Console's two USB ports.
//
// What Ida adds for the CPU:
//   - a queue of 16 key events, so no key is lost while the CPU is busy, each
//     with the modifiers (Shift, Ctrl ...) held when it HAPPENED
//   - the modifiers held now
//   - the mouse as two counters, the sums of every move (they wrap at 16 bits),
//     like the Amiga's JOY0DAT: whoever reads them takes the difference since
//     the last read, so no move is ever lost, however late the read
//   - an interrupt: a key event waiting and/or the mouse changed
// (A held key's repeating is the operating system's job, as on the Amiga:
// AROS's input.device does it.)
//
// Registers (0xEF05_0000; all readable, the Day 1 rule; reading never changes
// anything: taking an event is a write):
//   +0x00 KEY      R: bit 31 EVENT (one is waiting); bits 23:16 the modifiers
//                     when it happened; bit 8 DOWN (1 pressed, 0 released);
//                     bits 7:0 its USB code. W: (any value) take it: the next
//                     one shows
//   +0x04 KEYSTAT  R: bit 0 OVERRUN (an event was lost: the queue was full)
//                  W: 1 in bit 0 clears it
//   +0x08 MODS     R: the modifiers held now: bit 0 L-Ctrl, 1 L-Shift, 2 L-Alt,
//                     3 L-GUI, 4 R-Ctrl, 5 R-Shift, 6 R-Alt, 7 R-GUI (USB's order)
//   +0x10 MOUSEX   R: bits 15:0 the sum of every move right (wraps)
//   +0x14 MOUSEY   R: bits 15:0 the sum of every move down (wraps)
//   +0x18 BUTTONS  R: bit 0 left, 1 right, 2 middle (held now)
//   +0x1C TABLET   R: bit 31 VALID (a tablet has reported); bits 26:16 y,
//                     bits 11:0 x: the last place it pointed at
//   +0x20 IRQEN    R/W: bit 0 a waiting key event raises `irq`; bit 1 a mouse
//                  change does
//   +0x24 STATUS   R: bit 0 a key event is waiting; bit 1 the mouse (or the
//                     tablet) moved, the wheel turned or a button changed since this
//                     bit was cleared
//                  W: 1 in bit 1 clears it
//   +0x28 WHEEL    R: bits 15:0 the sum of the wheel's steps, + away from you (wraps)
// irq = (STATUS & IRQEN) != 0 (Day 3: the CPU's interrupt line 2).
// ============================================================================

`default_nettype none

module ida (
    input  wire        clk,
    input  wire        reset,

    // register bus
    input  wire        req,
    input  wire [3:0]  reg_sel,       // word address: bus_addr[5:2]
    input  wire        we,
    /* verilator lint_off UNUSEDSIGNAL */
    input  wire [31:0] wdata,         // (only bits 1:0 mean something)
    input  wire [3:0]  wstrb,
    /* verilator lint_on UNUSEDSIGNAL */
    output reg         ready,
    output reg  [31:0] rdata,
    output wire        irq,

    // the keyboard: one clock of key_valid = one event
    input  wire        key_valid,
    input  wire [7:0]  key_code,      // USB usage ID
    input  wire        key_down,      // 1 pressed, 0 released

    // the mouse: one clock of mouse_valid = one report (a move and the buttons)
    input  wire        mouse_valid,
    input  wire [7:0]  mouse_dx,      // signed: + right
    input  wire [7:0]  mouse_dy,      // signed: + down
    input  wire [2:0]  mouse_buttons, // left, right, middle
    input  wire [7:0]  mouse_wheel,   // signed: + away from you, in the wheel's steps

    // a tablet: one clock of tablet_valid = an absolute position on the picture
    input  wire        tablet_valid,
    input  wire [11:0] tablet_x,      // 0..1919
    input  wire [10:0] tablet_y       // 0..1079
);

    // ---- The key queue: 16 events of 17 bits (modifiers, down, code), flip-flops ----
    reg [16:0] q [0:15];
    reg [4:0]  wptr, rptr;            // one extra bit: full vs empty
    // "empty" and "full" are flip-flops, and an event goes into the queue a clock after it
    // arrives, its place and its bits held in flip-flops meanwhile; "empty" counts it only
    // once it's there. (Board prep, Day 5: the decision, the compare and the write in one
    // clock were too slow at 148.5 MHz.)
    reg        empty, full;
    reg        wr_q;
    reg [3:0]  wa_q;
    reg [16:0] wd_q;
    // The front event and "there is one", into flip-flops together before the CPU reads them
    // (board day 2: choosing the entry and the register in one clock was too slow). A take shows
    // here two clocks later; the CPU's next read is further away than that.
    reg [16:0] front;
    reg        front_ok;
    always @(posedge clk) begin
        front    <= q[rptr[3:0]];
        front_ok <= !empty && !reset;
    end

    // the key pins, a clock later
    reg        kv, kd;
    reg [7:0]  kc;
    always @(posedge clk) {kv, kd, kc} <= {key_valid, key_down, key_code};
    // ... and the mouse's reports
    reg        mv;
    reg  [7:0] mdx, mdy, mwh;
    reg  [2:0] mbt;
    always @(posedge clk) {mv, mdx, mdy, mwh, mbt} <= {mouse_valid, mouse_dx, mouse_dy, mouse_wheel, mouse_buttons};

    reg [7:0]  mods;                  // held now
    reg        overrun;
    reg [15:0] mouse_x, mouse_y, wheel;
    reg [2:0]  buttons;
    reg        mouse_changed;
    reg        tablet_seen;
    reg [11:0] tab_x;
    reg [10:0] tab_y;
    reg [1:0]  irqen;

    // A modifier key (USB 0xE0..0xE7) sets or clears its bit; the event carries the
    // modifiers as they are AFTER it (Shift's own "down" says Shift is held).
    wire       is_mod   = (kc[7:3] == 5'b11100);
    wire [7:0] mod_bit  = 8'd1 << kc[2:0];
    wire [7:0] mods_new = !is_mod ? mods : kd ? (mods | mod_bit) : (mods & ~mod_bit);

    // The CPU's writes, held a clock in flip-flops (as in spi.v: decided on the spot, too slow)
    reg        wr_key, wr_status, wr_irqen, wr_clear;
    reg [1:0]  wd;
    always @(posedge clk) begin
        wr_key    <= req && we && reg_sel == 4'd0 && !reset;
        wr_status <= req && we && reg_sel == 4'd1 && !reset;
        wr_irqen  <= req && we && reg_sel == 4'd8 && !reset;
        wr_clear  <= req && we && reg_sel == 4'd9 && !reset;
        wd        <= wdata[1:0];
    end

    wire       take   = wr_key && !empty;                             // the CPU takes the front event
    wire       push   = kv && !full;
    wire [4:0] wptr_n = wptr + {4'd0, push};
    wire [4:0] rptr_n = rptr + {4'd0, take};

    always @(posedge clk) if (wr_q) q[wa_q] <= wd_q;          // the queue's memory, a clock late

    assign irq = |({mouse_changed, !empty} & irqen);

    always @(posedge clk) begin
        ready <= req;
        if (reset) begin
            wptr          <= 5'd0;
            rptr          <= 5'd0;
            empty         <= 1'b1;
            full          <= 1'b0;
            wr_q          <= 1'b0;
            mods          <= 8'd0;
            overrun       <= 1'b0;
            mouse_x       <= 16'd0;
            mouse_y       <= 16'd0;
            wheel         <= 16'd0;
            buttons       <= 3'd0;
            mouse_changed <= 1'b0;
            irqen         <= 2'd0;
            tablet_seen   <= 1'b0;
            tab_x         <= 12'd0;
            tab_y         <= 11'd0;
        end else begin
            // the keyboard
            if (kv) begin
                mods <= mods_new;
                if (full) overrun <= 1'b1;
            end
            wr_q  <= push;
            wa_q  <= wptr[3:0];
            wd_q  <= {mods_new, kd, kc};
            wptr  <= wptr_n;
            rptr  <= rptr_n;
            empty <= (wptr == rptr_n);                       // (wptr: what's IN the queue by now)
            full  <= (wptr_n[3:0] == rptr_n[3:0]) && (wptr_n[4] != rptr_n[4]);

            // the mouse
            if (mv) begin
                mouse_x <= mouse_x + {{8{mdx[7]}}, mdx};
                mouse_y <= mouse_y + {{8{mdy[7]}}, mdy};
                wheel   <= wheel + {{8{mwh[7]}}, mwh};
                buttons <= mbt;
                if (mdx != 8'd0 || mdy != 8'd0 || mwh != 8'd0 || mbt != buttons)
                    mouse_changed <= 1'b1;
            end

            // the tablet
            if (tablet_valid) begin
                tablet_seen <= 1'b1;
                tab_x       <= tablet_x;
                tab_y       <= tablet_y;
                if (!tablet_seen || tablet_x != tab_x || tablet_y != tab_y) mouse_changed <= 1'b1;
            end

            // the CPU's writes
            if (wr_status && wd[0]) overrun <= 1'b0;
            if (wr_irqen) irqen <= wd;
            if (wr_clear && wd[1] && !mv && !tablet_valid) mouse_changed <= 1'b0;
        end

        if (req) begin
            case (reg_sel)
                4'd0:    rdata <= {front_ok, 7'd0, front[16:9], 7'd0, front[8:0]};
                4'd1:    rdata <= {31'd0, overrun};
                4'd2:    rdata <= {24'd0, mods};
                4'd4:    rdata <= {16'd0, mouse_x};
                4'd5:    rdata <= {16'd0, mouse_y};
                4'd6:    rdata <= {29'd0, buttons};
                4'd7:    rdata <= {tablet_seen, 4'd0, tab_y, 4'd0, tab_x};
                4'd8:    rdata <= {30'd0, irqen};
                4'd9:    rdata <= {30'd0, mouse_changed, !empty};
                4'd10:   rdata <= {16'd0, wheel};
                default: rdata <= 32'd0;
            endcase
        end
    end

endmodule

`default_nettype wire
