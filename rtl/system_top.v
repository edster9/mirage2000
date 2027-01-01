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
// Phase 0: the workbench. A heartbeat LED and the video output: 1920 x 1080 at
//          60 Hz from the 148.5 MHz pixel clock, showing test patterns chosen
//          by three switches. (Day 2 began at 720p; it moved to 1080p, the
//          native resolution of our monitors: see video_timing.v.)
// Phase 1: the CPU on a bus. The A25 RISC-V is a hard block outside our Verilog;
//          it reaches us through its AHB port (pins ahb_*; in the lab bench a
//          C++ model of the A25 drives them). ahb_slave turns each transfer into
//          a request on our register bus, the decoder below picks the chip: the
//          boot ROM, the system controller, the serial port.
// Phase 2: the boot. Two SPI controllers: the flash (where Kickstart lives,
//          above the FPGA's own bitstream) and the SD card. The boot ROM looks
//          for a KICK file on the card, then for Kickstart in the flash, loads
//          it into the DDR3 and starts it.
// Phase 3: Iris, the display chip (rtl/iris/iris.v), showing a screen from
//          chip RAM; the test patterns show while Iris is switched off.
// Day 5:   Mira (rtl/mira/mira.v) owns the chip RAM: 32 MB on the SDRAM module,
//          behind the chip RAM plug (cr_*): the board's SDRAM controller, or
//          the lab bench's model of the SDRAM. Until then: 512 KB of block RAM.
//
// The memory map, as the CPU sees it (sw/include/mirage2000.h), within what the
// A25 passes to our logic (Gowin's AE350 manual: docs/ae350-notes.md):
//   0x0000_0000 .. 0x1FFF_FFFF  the DDR3 (512 MB): the CPU's own memory, behind
//                               its own controller: never on these pins
//   0x8000_0000 .. 0x8000_3FFF  boot ROM (16 KB): the CPU starts here (on the ROM port, rom_h*)
//   0xE800_0000 .. 0xE9FF_FFFF  chip RAM (32 MB: the SDRAM module, through Mira)
//   0xEF00_0000                 system controller (sysctl.v)
//   0xEF01_0000                 serial port (uart.v)
//   0xEF02_0000                 the flash's SPI controller (spi.v)
//   0xEF03_0000                 the SD card's controller (sdhost.v)
//   0xEF04_0000                 Iris, the display chip (iris.v)
//   0xEF05_0000                 Ida, the I/O chip (ida.v)
//   0xEF06_0000                 Bella, the blitter (bella.v)
//   (the AE350 passes on 0x8000_0000 .. 0x8FFF_FFFF, its ROM region, and
//    0xE800_0000 .. 0xEFFF_FFFF, its "extended AHB slave" window: anything there
//    without a chip reads 0 and ignores writes. Before Day 3 our chips sat at
//    guessed addresses, 0x9000_0000 and 0xA000_0000.)
//   (0x8000_0000 .. 0xBFFF_FFFF reaches these pins; anything here without a
//    chip reads 0 and ignores writes)
//
// The video pins carry the picture as a monitor's cable would, before any
// encoding: 8 bits each of red, green and blue, the two sync pulses and DE
// ("data enable": 1 for a visible pixel). The board wrapper turns them into
// HDMI; the lab bench's virtual monitor reads them directly.
// ============================================================================

`default_nettype none

module system_top #(
    // The master clock's frequency: the 1080p pixel clock. Everything timed in
    // seconds is computed from it (here: the heartbeat).
    // (One clock for everything, for now. If the board's chips can't all run at
    // 148.5 MHz, the standard fix: the chips at 74.25 MHz, the video output
    // taking 2 pixels per clock.)
    parameter integer CLK_HZ = 148_500_000,
    parameter BOOT_FILE = "build/sw/boot.hex",   // the boot ROM's contents (made by `make sw`)
    parameter [31:0] BUILD = 32'd0               // sysctl's BUILD register: 0 = the lab bench
) (
    input  wire       clk,        // master clock: CLK_HZ (148.5 MHz, the 1080p pixel clock)
    input  wire       reset,      // active-high: while 1, the board is held in reset
    input  wire [2:0] sw,         // 3 board switches: the test pattern

    output reg        led,        // heartbeat LED: blinks once a second (the hardware is alive)
    output wire [7:0] leds,       // 8 LEDs the CPU controls (sysctl LEDS)

    // The CPU's AHB port: the A25 is the master, we are the slave. (The A25's
    // "extended AHB slave" port; HBURST and HPROT aren't needed and aren't wired.)
    input  wire        ahb_hsel,
    input  wire [31:0] ahb_haddr,
    input  wire [1:0]  ahb_htrans,
    input  wire        ahb_hwrite,
    input  wire [2:0]  ahb_hsize,
    input  wire        ahb_hready,
    input  wire [31:0] ahb_hwdata,
    output wire [31:0] ahb_hrdata,
    output wire        ahb_hreadyout,
    output wire        ahb_hresp,
    // The CPU's ROM port: the AE350's "extended instruction memory" AHB bus (ROM_H*), which
    // carries every access to 0x8000_0000 .. 0x8FFF_FFFF, where the CPU starts: our boot ROM.
    // Read-only, no select line (a transfer on it is for us). (Until Day 5 the lab bench carried
    // the boot ROM on the port above; the real AE350 never passes 0x8000_0000 there.)
    input  wire [31:0] rom_haddr,
    input  wire [1:0]  rom_htrans,
    output wire [31:0] rom_hrdata,
    output wire        rom_hready,
    output wire        rom_hresp,
    output reg  [15:0] cpu_irq,   // interrupt requests to the CPU (the A25's EXT_INT, through its PLIC):
                                  // 0 Iris (VBLANK), 1 the UART, 2 Ida, 3 Bella; the rest unused yet

    // Serial port (the board's USB-serial bridge, or the lab bench's virtual adapter)
    input  wire       uart_rx,    // data coming IN to the Mirage 2000
    output wire       uart_tx,    // data going OUT of the Mirage 2000
    output wire       uart_rts_n, // flow control: 0 = "send more", 1 = "pause"

    // The SPI flash (the board's configuration flash: the FPGA loads its bitstream
    // from the start of it; above that, Kickstart)
    output wire       flash_cs_n,
    output wire       flash_sck,
    output wire       flash_mosi,
    input  wire       flash_miso,

    // The microSD card: its clock, the command wire and four data wires, which go both ways
    // (oe: we drive; the board makes one pin of each three; nobody drives: pulled up)
    output wire       sd_sck,
    output wire       sd_cmd_o,
    output wire       sd_cmd_oe,
    input  wire       sd_cmd_i,
    output wire [3:0] sd_dat_o,
    output wire       sd_dat_oe,
    input  wire [3:0] sd_dat_i,
    input  wire       sd_cd_n,    // card detect: 0 = a card is in the socket

    // The keyboard and the mouse, as events (Ida): from the lab bench, or on the
    // board from USB host cores in the board wrapper
    input  wire       key_valid,  // one clock: a key went down or up
    input  wire [7:0] key_code,   // its USB code
    input  wire       key_down,   // 1 pressed, 0 released
    input  wire       mouse_valid,   // one clock: a mouse report
    input  wire [7:0] mouse_dx,      // signed, + right
    input  wire [7:0] mouse_dy,      // signed, + down
    input  wire [2:0] mouse_buttons, // left, right, middle
    input  wire [7:0] mouse_wheel,   // signed, + away from you
    input  wire        tablet_valid, // one clock: a tablet's absolute position on the picture
    input  wire [11:0] tablet_x,     // 0..1919
    input  wire [10:0] tablet_y,     // 0..1079

    // The chip RAM plug (Mira's way out, rtl/mira/mira.v): on the board, the SDRAM
    // controller in the board's wrapper; in the lab bench, its model of the SDRAM.
    // A request is taken at an edge where cr_req and cr_ready are both 1; a read's
    // answer comes later (cr_rvalid, cr_rdata), in the order the reads were taken.
    output wire        cr_req,
    output wire        cr_we,
    output wire [22:0] cr_addr,      // a word address (32 bits a word): 32 MB
    output wire [31:0] cr_wdata,
    output wire [3:0]  cr_wstrb,
    input  wire        cr_ready,
    input  wire        cr_rvalid,
    input  wire [31:0] cr_rdata,
    // The main memory plug (rtl/mira/scan.v): Iris reading a screen in the CPU's own memory,
    // 512 bytes at a time. On the board: the CPU's cache (l2cache.v); in the lab: its model.
    output wire         mm_req,
    output wire [18:0]  mm_at,       // the block's address, bits 27:9
    input  wire         mm_ready,
    input  wire         mm_valid,    // 32 beats of 16 bytes for each block, in order
    input  wire [127:0] mm_data,     // (Bella's too)
    // Bella's plug into the same memory (rtl/bella/bella.v): reads and writes, up to 512 bytes at a time
    output wire         bm_req,
    output wire         bm_we,
    output wire [23:0]  bm_at,       // address bits 27:4
    output wire [4:0]   bm_n,        // beats of 16 bytes - 1
    input  wire         bm_ready,
    output wire         bm_wvalid,   // a write's beats, before its request
    output wire [127:0] bm_wdata,
    output wire [15:0]  bm_wbe,
    input  wire         bm_wready,   // there's room for 16 more
    input  wire         bm_rvalid,   // mm_data is a beat she asked for

    // The video output (to the HDMI encoder on the board, or the virtual monitor)
    output reg        vid_hsync,  // horizontal sync (positive: HIGH during the pulse)
    output reg        vid_vsync,  // vertical sync   (positive)
    output reg        vid_de,     // 1 = a visible pixel
    output wire [7:0] vid_r,      // (from Iris: its own picture, or the test pattern)
    output wire [7:0] vid_g,
    output wire [7:0] vid_b
);

    // ---- Reset, a copy for each part of the chip --------------------------------
    // One flip-flop reaching every corner of the FPGA is slow (board day: 7 ns): each group of
    // chips gets its own copy, a clock later. (syn_preserve: Gowin's tools would merge them.)
    (* syn_preserve = 1 *) reg rst_bus, rst_io, rst_ram, rst_iris, rst_bella;
    always @(posedge clk) begin
        rst_bus <= reset; rst_io <= reset; rst_ram <= reset; rst_iris <= reset;
        rst_bella <= reset;
    end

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
    wire [11:0] x;
    wire [10:0] y;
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
    // The test pattern answers one clock after it sees (x, y); Iris takes its
    // answer and answers itself three clocks later (four after the beam). So the
    // syncs and DE go through four registers too: all of them reach the pins on
    // the same clock.
    wire [7:0] tp_r, tp_g, tp_b;
    test_pattern pattern (
        .clk(clk), .en(1'b1), .x(x), .y(y), .frame(frame), .sel(sw),
        .r(tp_r), .g(tp_g), .b(tp_b)
    );

    reg [2:0] hs_d, vs_d, de_d;                 // three registers here + the pin's own = four
    always @(posedge clk) begin
        hs_d <= {hs_d[1:0], hsync};
        vs_d <= {vs_d[1:0], vsync};
        de_d <= {de_d[1:0], active};
        vid_hsync <= hs_d[2];
        vid_vsync <= vs_d[2];
        vid_de    <= de_d[2];
    end

    // ========================================================================
    // Phase 1: the CPU's bus
    // ========================================================================
    // (The CPU is in a corner of the chip, its bridge beside it, our chips are everywhere: a request stops
    //  halfway, in these flip-flops; 7 ns more for each.)
    wire        cpu_req, cpu_we;
    wire [31:0] cpu_addr, cpu_wdata;
    wire [3:0]  cpu_wstrb;
    reg         bus_req, bus_we;
    /* verilator lint_off UNUSEDSIGNAL */
    reg  [31:0] bus_addr;      // (bits 1:0 aren't decoded: wstrb carries them)
    /* verilator lint_on UNUSEDSIGNAL */
    reg  [31:0] bus_wdata;
    reg  [3:0]  bus_wstrb;
    always @(posedge clk) begin
        bus_req   <= cpu_req && !rst_bus;
        bus_we    <= cpu_we;
        bus_addr  <= cpu_addr;
        bus_wdata <= cpu_wdata;
        bus_wstrb <= cpu_wstrb;
    end
    reg         bus_ready;
    reg  [31:0] bus_rdata;

    ahb_slave ahb (
        .clk(clk), .reset(rst_bus),
        .hsel(ahb_hsel), .haddr(ahb_haddr), .htrans(ahb_htrans), .hwrite(ahb_hwrite), .hsize(ahb_hsize),
        .hready(ahb_hready), .hwdata(ahb_hwdata), .hrdata(ahb_hrdata), .hreadyout(ahb_hreadyout), .hresp(ahb_hresp),
        .req(cpu_req), .addr(cpu_addr), .we(cpu_we), .wdata(cpu_wdata), .wstrb(cpu_wstrb),
        .ready(bus_ready), .rdata(bus_rdata)
    );
    // The ROM port: the same bridge, its register bus going to the boot ROM alone.
    wire        rom_req, rom_ready;
    wire [31:0] rom_rdata;
    /* verilator lint_off UNUSEDSIGNAL */
    wire [31:0] rom_addr;
    wire        rom_we;
    wire [31:0] rom_wdata;
    wire [3:0]  rom_wstrb;
    /* verilator lint_on UNUSEDSIGNAL */
    ahb_slave rom_port (
        .clk(clk), .reset(rst_bus),
        .hsel(1'b1), .haddr(rom_haddr), .htrans(rom_htrans), .hwrite(1'b0), .hsize(3'd2),
        .hready(rom_hready), .hwdata(32'd0), .hrdata(rom_hrdata), .hreadyout(rom_hready), .hresp(rom_hresp),
        .req(rom_req), .addr(rom_addr), .we(rom_we), .wdata(rom_wdata), .wstrb(rom_wstrb),
        .ready(rom_ready), .rdata(rom_rdata)
    );
    boot_rom #(.ROM_FILE(BOOT_FILE)) rom (
        .clk(clk), .req(rom_req), .word(rom_addr[13:2]), .ready(rom_ready), .rdata(rom_rdata)
    );

    wire iris_irq, uart_irq, ida_irq, bella_irq;
    // The interrupt lines leave from flip-flops: the CPU block is far away on the chip
    // (on the Tang Console, 3.8 ns of wire: board prep, Day 5).
    always @(posedge clk) cpu_irq <= {12'd0, bella_irq, ida_irq, uart_irq, iris_irq};

    // ---- The address decoder: which chip does this request belong to? ----------
    // Worked out a clock early and kept in flip-flops: ahb_slave sets the address one
    // clock before it raises `req`, so the answer is ready when the request comes,
    // and the chips' request lines start from a flip-flop. (Board prep, Day 5: decoded
    // on the spot, this was the slowest path at 148.5 MHz.)
    reg is_sysctl, is_uart, is_flash, is_sd, is_iris, is_ida, is_bella, is_chip;
    always @(posedge clk) begin
        is_sysctl <= (bus_addr[31:16] == 16'hEF00);
        is_uart   <= (bus_addr[31:16] == 16'hEF01);
        is_flash  <= (bus_addr[31:16] == 16'hEF02);
        is_sd     <= (bus_addr[31:16] == 16'hEF03);
        is_iris   <= (bus_addr[31:16] == 16'hEF04);
        is_ida    <= (bus_addr[31:16] == 16'hEF05);
        is_bella  <= (bus_addr[31:16] == 16'hEF06);
        is_chip   <= (bus_addr[31:25] == 7'h74);             // 0xE800_0000 .. 0xE9FF_FFFF
    end

    wire        sys_ready, uart_ready, flash_ready, sd_ready, iris_ready, chip_ready, ida_ready, bella_ready;
    wire [31:0] sys_rdata, uart_rdata, flash_rdata, sd_rdata, iris_rdata, chip_rdata, ida_rdata, bella_rdata;

    sysctl #(.CLK_HZ(CLK_HZ), .BUILD(BUILD)) sys (
        .clk(clk), .reset(rst_io), .req(bus_req & is_sysctl), .reg_sel(bus_addr[7:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(sys_ready), .rdata(sys_rdata), .sw(sw), .leds(leds)
    );

    uart #(.CLK_HZ(CLK_HZ)) serial (
        .clk(clk), .reset(rst_io), .req(bus_req & is_uart), .reg_sel(bus_addr[3:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(uart_ready), .rdata(uart_rdata),
        .rx(uart_rx), .tx(uart_tx), .rts_n(uart_rts_n), .irq(uart_irq)
    );

    // The flash starts at the safe slow clock too; the boot ROM speeds it up.
    spi flash (
        .clk(clk), .reset(rst_io), .req(bus_req & is_flash), .reg_sel(bus_addr[4:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(flash_ready), .rdata(flash_rdata),
        .cs_n(flash_cs_n), .sck(flash_sck), .mosi(flash_mosi), .miso(flash_miso), .present_n(1'b0)
    );

    sdhost sd (
        .clk(clk), .reset(rst_io), .req(bus_req & is_sd), .reg_sel(bus_addr[5:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(sd_ready), .rdata(sd_rdata),
        .sck(sd_sck), .cmd_o(sd_cmd_o), .cmd_oe(sd_cmd_oe), .cmd_i(sd_cmd_i),
        .dat_o(sd_dat_o), .dat_oe(sd_dat_oe), .dat_i(sd_dat_i), .present_n(sd_cd_n)
    );

    // ---- Mira and the chip RAM; Iris ---------------------------------------------
    wire        chip_m_req, chip_m_ready, chip_m_valid;
    wire [22:0] chip_m_word;
    wire [31:0] chip_m_data;

    mira chipram (
        .clk(clk), .reset(rst_ram),
        .req(bus_req & is_chip), .a_word(bus_addr[24:2]), .we(bus_we), .wdata(bus_wdata),
        .wstrb(bus_wstrb), .ready(chip_ready), .rdata(chip_rdata),
        .s_req(chip_m_req), .s_word(chip_m_word), .s_ready(chip_m_ready),
        .s_valid(chip_m_valid), .s_data(chip_m_data),
        .cr_req(cr_req), .cr_we(cr_we), .cr_addr(cr_addr), .cr_wdata(cr_wdata), .cr_wstrb(cr_wstrb),
        .cr_ready(cr_ready), .cr_rvalid(cr_rvalid), .cr_rdata(cr_rdata)
    );

    wire        line_req, line_ready, line_valid;
    wire [27:2] line_start;
    wire [10:0] line_words;
    wire [2:0]  line_tag, line_rtag;
    wire [31:0] line_data;
    scan scanner (
        .clk(clk), .reset(rst_ram),
        .l_req(line_req), .l_start(line_start), .l_words(line_words), .l_tag(line_tag), .l_ready(line_ready),
        .l_valid(line_valid), .l_data(line_data), .l_rtag(line_rtag),
        .mm_req(mm_req), .mm_at(mm_at), .mm_ready(mm_ready), .mm_valid(mm_valid), .mm_data(mm_data)
    );

    iris display (
        .clk(clk), .reset(rst_iris), .req(bus_req & is_iris), .reg_sel(bus_addr[10:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(iris_ready), .rdata(iris_rdata),
        .x(x), .y(y), .vblank_start(vblank_start),
        .m_req(chip_m_req), .m_word(chip_m_word), .m_ready(chip_m_ready),
        .m_valid(chip_m_valid), .m_data(chip_m_data),
        .l_req(line_req), .l_start(line_start), .l_words(line_words), .l_tag(line_tag), .l_ready(line_ready),
        .l_valid(line_valid), .l_data(line_data), .l_rtag(line_rtag),
        .bg_r(tp_r), .bg_g(tp_g), .bg_b(tp_b),
        .r(vid_r), .g(vid_g), .b(vid_b), .irq(iris_irq)
    );

    // ---- Ida, the I/O chip: the keyboard and the mouse -------------------------
    ida io (
        .clk(clk), .reset(rst_io), .req(bus_req & is_ida), .reg_sel(bus_addr[5:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(ida_ready), .rdata(ida_rdata), .irq(ida_irq),
        .key_valid(key_valid), .key_code(key_code), .key_down(key_down),
        .mouse_valid(mouse_valid), .mouse_dx(mouse_dx), .mouse_dy(mouse_dy), .mouse_buttons(mouse_buttons),
        .mouse_wheel(mouse_wheel), .tablet_valid(tablet_valid), .tablet_x(tablet_x), .tablet_y(tablet_y)
    );

    // ---- Bella, the blitter: fills and copies in main memory -------------------
    bella blitter (
        .clk(clk), .reset(rst_bella), .req(bus_req & is_bella), .reg_sel(bus_addr[6:2]), .we(bus_we),
        .wdata(bus_wdata), .wstrb(bus_wstrb), .ready(bella_ready), .rdata(bella_rdata), .irq(bella_irq), .y(y),
        .b_req(bm_req), .b_we(bm_we), .b_at(bm_at), .b_n(bm_n), .b_ready(bm_ready),
        .b_wvalid(bm_wvalid), .b_wdata(bm_wdata), .b_wbe(bm_wbe), .b_wready(bm_wready),
        .b_rvalid(bm_rvalid), .b_rdata(mm_data)
    );

    // No chip at that address: answer anyway (reads 0), one clock later, so the
    // CPU never waits forever.
    reg nobody_ready;
    always @(posedge clk)
        nobody_ready <= bus_req & ~(is_sysctl | is_uart | is_flash | is_sd | is_iris | is_chip | is_ida | is_bella);

    // The answers: whichever chip says "ready" (only one can at a time), into flip-flops on the
    // way back to the bridge (board prep, Day 5: a chip's read-back and this choice in one
    // clock were too slow at 148.5 MHz; a read takes a clock more).
    always @(posedge clk) begin
        bus_ready <= sys_ready | uart_ready | flash_ready | sd_ready | iris_ready | chip_ready |
                     ida_ready | bella_ready | nobody_ready;
        bus_rdata <= sys_ready   ? sys_rdata :
                    uart_ready  ? uart_rdata :
                    flash_ready ? flash_rdata :
                    sd_ready    ? sd_rdata :
                    iris_ready  ? iris_rdata :
                    chip_ready  ? chip_rdata :
                    ida_ready   ? ida_rdata :
                    bella_ready ? bella_rdata : 32'd0;
        if (rst_bus) bus_ready <= 1'b0;
    end

endmodule

`default_nettype wire
