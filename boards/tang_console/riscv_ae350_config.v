// ============================================================================
// Mirage 2000 — which parts of Gowin's RiscV_AE350_SOC we use
// (boards/tang_console/riscv_ae350_config.v)
// ============================================================================
// Gowin's IP generator writes this file from its options; ours is written by
// hand (the build puts it next to the IP's own files, taken from your Gowin
// install: they're Gowin's, some of them encrypted, and stay out of this repo).
//   AE350_EXT_I_MEM_EN      the ROM port (ROM_H*): our boot ROM, where the CPU starts
//   AE350_EMB_DDR3_EN       Gowin's DDR3 controller: the CPU's fast RAM
//   DEFAULT_DDR3_SETTINGS   ... with its default settings (gwmc_param.v)
//   AE350_EXT_AHB_SLAVE_EN  the extended AHB slave port (EXTS): our chips
//   AE350_EXT_INT_EN        16 interrupt lines through the PLIC: our chips' (EXT_INT)
//   AE350_APB_SMU_EN        the system management unit (the reset vector)
// Not used: the AE350's own UARTs, SPI, I2C, GPIO, PIT, WDT, RTC, DMA (the
// Mirage 2000 has its own chips for those jobs).
// ============================================================================
`define AE350_EXT_I_MEM_EN
`define AE350_EMB_DDR3_EN
`define DEFAULT_DDR3_SETTINGS
`define AE350_EXT_AHB_SLAVE_EN
`define AE350_EXT_INT_EN
`define AE350_APB_SMU_EN
