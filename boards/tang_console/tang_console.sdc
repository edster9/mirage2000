// ============================================================================
// Mirage 2000 — the Tang Console's clocks, for the timing check
// (boards/tang_console/tang_console.sdc)
// ============================================================================
create_clock -name clk50 -period 20 -waveform {0 10} [get_ports {clk50}]
// the video PLL: 50 -> 148.75 (our chips, AHB: the 1080p pixel clock) and 743.75 (HDMI's serializers)
create_generated_clock -name clk    -source [get_ports {clk50}] -master_clock clk50 -multiply_by 119 -divide_by 40 [get_pins {pll_v/PLL_inst/CLKOUT0}]
create_generated_clock -name clk_5x -source [get_ports {clk50}] -master_clock clk50 -multiply_by 119 -divide_by 8 [get_pins {pll_v/PLL_inst/CLKOUT1}]
// the AE350's own: the core, its DDR and APB buses, its RTC
create_generated_clock -name ddr_clk  -source [get_ports {clk50}] -master_clock clk50 -multiply_by 1  [get_pins {pll_c/PLL_inst/CLKOUT0}]
create_generated_clock -name core_clk -source [get_ports {clk50}] -master_clock clk50 -multiply_by 16 [get_pins {pll_c/PLL_inst/CLKOUT1}]
create_generated_clock -name rtc_clk  -source [get_ports {clk50}] -master_clock clk50 -divide_by 5   [get_pins {pll_c/PLL_inst/CLKOUT4}]
// the DDR3 controller
create_generated_clock -name ddr3_clk_in  -source [get_ports {clk50}] -master_clock clk50 -multiply_by 1 [get_pins {pll_d/PLL_inst/CLKOUT0}]
create_generated_clock -name ddr3_mem_clk -source [get_ports {clk50}] -master_clock clk50 -multiply_by 8 [get_pins {pll_d/PLL_inst/CLKOUT2}]
// the DDR3 controller's own: its PHY's divided clock (as Sipeed's AE350 demo declares it)
create_generated_clock -name ddr3_sysclk -source [get_ports {clk50}] -master_clock clk50 -multiply_by 2 [get_pins {cpu/u_RiscV_AE350_SOC/u_riscv_ae350_ddr3_top/u_ddr3_memory_ahb_top/u_ddr3/gw3_top/u_ddr_phy_top/fclkdiv/CLKOUT}]

// the SDRAM controller (100 MHz) and the USB hosts (12 MHz; 48 for full speed)
create_generated_clock -name clk2    -source [get_ports {clk50}] -master_clock clk50 -multiply_by 2               [get_pins {pll_m/PLL_inst/CLKOUT0}]
create_generated_clock -name clk_usb -source [get_ports {clk50}] -master_clock clk50 -multiply_by 6 -divide_by 25 [get_pins {pll_m/PLL_inst/CLKOUT1}]
create_generated_clock -name clk48   -source [get_ports {clk50}] -master_clock clk50 -multiply_by 24 -divide_by 25 [get_pins {pll_m/PLL_inst/CLKOUT3}]

// the SDRAM chip's own clock: clk2 shifted (it only goes out of a pin)
create_generated_clock -name clk2_sd -source [get_ports {clk50}] -master_clock clk50 -multiply_by 2               [get_pins {pll_m/PLL_inst/CLKOUT2}]

// Unrelated clocks: their signals cross through queues and synchronizers, so the
// timing check must not compare them. (AHB runs on our clk: the CPU's buses to
// our chips need no crossing; the AE350 crosses to its core inside.)
set_clock_groups -asynchronous -group [get_clocks {clk clk_5x}] -group [get_clocks {clk2 clk2_sd}] -group [get_clocks {clk_usb}] -group [get_clocks {clk48}] -group [get_clocks {core_clk}] -group [get_clocks {ddr_clk}] -group [get_clocks {rtc_clk}] -group [get_clocks {ddr3_clk_in}] -group [get_clocks {ddr3_sysclk}] -group [get_clocks {ddr3_mem_clk}] -group [get_clocks {clk50}]
