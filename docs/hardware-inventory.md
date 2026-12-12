# Mirage 2000: hardware inventory

*Researched 2026-12-10, before the board arrived. Everything here comes from Sipeed's wiki, Gowin and Andes
announcements, and the pin files of projects that already run on this board (sources at the end). Items marked
**verify** are to be checked on the real board.*

## The board: Sipeed Tang Console with the Tang Mega 138K SOM

Two pieces: the **SOM** (system on module, 35 x 45 mm: the FPGA, its DDR3 memory and the flash) plugs into the
**Tang Console** carrier board (the connectors). The same Console also takes the smaller Tang Mega 60K SOM. Sipeed
sells it as a development board and as the "Tang Console Retro" (the same board with nand2mario's TangCore firmware
for retro game cores).

### The FPGA: Gowin GW5AST-LV138 (Arora V family, 22 nm)

| Resource | GW5AST-138 (Mirage 2000) | GW5A-25 (Mirage 64's Primer 25K) | Ratio |
|---|---|---|---|
| Logic (LUT4) | **138,240** | 23,040 | 6x |
| Flip-flops | 138,240 | 23,040 | 6x |
| Block RAM (BSRAM) | **340 blocks, 6,120 Kbit (~765 KB)** | 56 blocks (~126 KB) | 6x |
| Shadow SRAM (LUT RAM) | 1,080 Kbit, **only on device version C** (verify) | none usable | |
| DSP multipliers (18x18) | **298** | (the Mirage 64 used 7) | |
| PLLs | 12 | | |
| Global / high-speed clocks | 16 / 24 | | |
| SerDes (transceivers) | 4 (table) or 8 (text), 270 Mbps to 8 Gbps | none | |
| Hard blocks | **RISC-V CPU (below)**, PCIe 3.0 controller, MIPI D-PHY RX, 2 ADCs | none | |

- Part: **GW5AST-LV138PG484AC1/I0** (Sipeed's pages also print FPG676A; the IDE setting they give is package
  **PBG484A**, device version **B** or **C**). **Verify** the marking on the chip: the version decides whether shadow
  SRAM can be used (version B has it switched off).
- Gowin EDA **Education edition supports the 138K** (non-Pro) according to Sipeed (needs 1.9.9 or later; the FAQ says
  1.9.11.03). We have 1.9.12.04. **Verify** it lists the device. Programming: Sipeed recommends Gowin's Programmer
  1.9.12 SP1; its FAQ says openFPGALoader may need newer debugger firmware.

### The hard CPU inside the FPGA: Andes A25 in an AE350 subsystem

| | |
|---|---|
| Cores | **one** (an Andes A25; no source mentions more) |
| ISA | RV32IMACFDBP: 32-bit, multiply/divide, atomics, compressed, **single + double precision floating point**, bit manipulation, the draft P (DSP/SIMD) extension |
| MMU | yes (Sv32, with supervisor mode): Linux-capable on paper; **no report found of Linux running on this chip** |
| Clock | **800 MHz** per Sipeed (wiki and reference design: core 800, AHB/APB 100 MHz, DDR3 200 MHz); 400 MHz in Gowin's 2023 announcement. **Verify** |
| Caches | 32 KB instruction + 32 KB data |
| Speed (Andes' figures for the core) | 1.98 DMIPS/MHz, 3.57 CoreMark/MHz: ~1,600 DMIPS at 800 MHz (estimate, not measured) |
| Memory | no memory controller of its own: the **DDR3 controller and the SPI flash controller are built in the FPGA fabric**; code is copied from flash into DDR3 at boot |
| Subsystem | AXI/AHB bus matrix, interrupt controller (PLIC), timers, UART, GPIO, watchdog, RTC, debug module (JTAG) |
| Maturity | Sipeed's demo is marked "Unreviewed", with an RTOS port still on its to-do list; documentation of the ports into our logic (bus widths, clocks) not found yet |

For scale: the Amiga 500's 68000 at 7.09 MHz manages roughly 1 DMIPS.

**How it connects to our logic** (read 2026-12-11 from Gowin's own IP, `IDE/ipcore/RiscV_AE350_SOC` in Gowin EDA
1.9.12.04: the wrapper `riscv_ae350_top.v`; the subsystem itself is encrypted, so it can't be simulated):

| Port | Width | Direction | For |
|---|---|---|---|
| Extended **AHB slave** (`EXTS_*`) | 32-bit | CPU -> our logic | our chips' registers |
| Extended **APB slave** (`APB_*`) | 32-bit | CPU -> our logic | simple registers |
| Extended **AHB master** (`EXTM_*`) | 64-bit | our logic -> the CPU's bus | our chips reading/writing the CPU's memory (DMA) |
| `EXT_INT[15:0]` | 16 lines | our logic -> CPU | interrupts from our chips |
| `DMA_REQ/ACK[7:0]` | 8 | both | the subsystem's DMA controller |
| Built-in **DDR3 controller** (`DDR3_*`) | **16-bit: one DDR3 chip, 512 MB** | to the DDR3 pins | the CPU's memory; plus two FPGA-logic lanes (`*_lane4` write, `*_lane5` read, bursts) so our chips can use the same DDR3 |
| or **external data memory** (`DDR_H*`) | 64-bit AHB | CPU -> our logic | we provide the CPU's memory ourselves (e.g. our own controller using both DDR3 chips) |
| Boot: SPI flash (`FLASH_SPI_*`) or an **external ROM** over AHB (`ROM_H*`) | | | our boot ROM in block RAM could be the CPU's first code |
| JTAG, UART1/2, SPI, I2C, GPIO, timers (PIT), WDT, RTC | | | the subsystem's own peripherals |

Gowin's reference documents: [gowinsemi.com IP page](https://www.gowinsemi.com/en/support/ip_detail/111/) (memory
map, clocks: still to read).

### Memory

| Memory | Size | Where | Notes |
|---|---|---|---|
| **DDR3** | **1 GB** (2 x 512 MB, Micron MT41J256M16: 16 bits each) | on the SOM | 800 Mbps per pin. Up to 3.2 GB/s in theory if both chips form a 32-bit bus (**verify**: LiteX's board file only wires the first chip). Needs a controller in the fabric: Gowin's DDR3 IP, or LiteDRAM's open-source GW5 PHY |
| **Block RAM** | ~765 KB | inside the FPGA | fast, dual-ported, any width: line buffers, caches, palettes, fonts, FIFOs, small "chip RAM" |
| Shadow SRAM | 135 KB | inside the FPGA | version C only |
| SPI flash | 128 Mbit (16 MB) or 64 Mbit | on the SOM | the bitstream + boot code; 128 Mbit on boards from Oct 2025 on (**verify**) |
| **SDRAM modules** (optional) | 64 MB each (Sipeed Tang SDRAM V1.3) | the Console's **two 40-pin headers** are laid out for them | low latency, simple controller (the Mirage 64's `sdram16.v`); **we already own one**; Sipeed runs it at up to 133 MHz on this carrier |

There is no SRAM chip on the board: "SRAM" in the FPGA world means the FPGA's own block RAM and shadow SRAM.

### The Tang Console carrier: connectors

| Connector | What it is | Wired to | For the Mirage 2000 |
|---|---|---|---|
| **HDMI** | TX (picture out), "DVI" in Sipeed's table | **FPGA pins directly** (emulated differential pairs, like our Primer 25K HDMI module) | our HDMI encoder with sound (the Mirage 64's `hdmi_encode.v`), at **1080p60: 1.485 Gbit/s per wire** (decided Day 2, part 2; above the 1.25 Gbit/s LVDS figure, though Gowin lists HDMI 1080p60 for its own GW5A kit; fallback 720p) |
| **2 x USB-A** (bottom) | the USB 2 data pair goes to **FPGA pins** (soft USB); the USB 3 pairs go to SerDes lanes ("device mode") | FPGA | **keyboard and mouse on separate ports**: nand2mario's `usb_hid_host` (the core already in the Mirage 64), twice |
| microSD | 4-bit SDIO or SPI | **FPGA pins**; on the retail version also the BL616 through a multiplexer (**verify** who controls it) | the storage, as on the Mirage 64 (faster with 4-bit SD mode later) |
| 2 x PMOD | 8 I/O each | FPGA | the gamepad module (PMOD-2xDS2, we own it), the TF card module, LEDs for debugging |
| 2 x 40-pin header | "SDRAM module" layout, up to 2 x 38 I/O | FPGA | SDRAM module(s), or anything else |
| USB-C (MCU) | BL616 microcontroller: **JTAG programmer + UART bridge** (2 Mbit/s with TangCore), USB OTG | FPGA JTAG + UART pins | programming, the serial console, Mirage Link |
| USB-C (power) | 5 V, at least 2 A | | |
| Speaker connector | mono, 2 W | (amplifier and pins: **verify** on the schematic) | sound without a monitor |
| RGB LCD | RGB888 parallel (also "RGB to VGA converter") | FPGA | a small screen, a VGA adapter |
| PCIe | 1 lane, Raspberry Pi 5 PCIe HAT compatible | SerDes | not needed |
| Buttons | 2 user + 1 reconfigure | FPGA | reset, a RESTORE-style key |
| LEDs | 2 RGB + 1 user, 3 battery | | status |
| Battery, fan | 3.7 V Li-ion with charging; 5 V fan, 1 W | | |
| Clock | 50 MHz oscillator; MS5351 clock generator for the SerDes | | |

## What we already own (from the Mirage 64)

- **Sipeed Tang SDRAM V1.3** (2 x W9825G6KH, 64 MB): fits the Console's 40-pin header. **A second one ordered**
  (2026-12-11), so the Console can carry one, or one on each header.
- **Sipeed Game Module** (PMOD-2xDS2) + DualShock pads: PMOD.
- Sipeed PMOD kit: TF card, DVI/HDMI, LEDs, 7-segment, buttons (debugging aids).
- A USB keyboard, two HDMI monitors, an HDMI audio extractor and speaker.
- Tang Primer 25K, Nano 20K, Nano 9K (spare boards for experiments).
- Gowin EDA 1.9.12.04 with an Education license; the Mirage 64's headless build script.
- The Mirage 64's Verilog that carries over: HDMI with audio (TMDS + data islands), SDRAM controller, USB HID host
  wrapper, SD/SPI, gamepads, UART, SID, timers, the blitter's ideas.

## To verify when the board arrives

1. The chip's marking: GW5AST-LV138**PG484A**, version **B or C** (shadow SRAM), speed grade.
2. Flash size (64 or 128 Mbit); the BL616 debugger firmware version; what the retail board boots by default.
3. Gowin EDA Education: the device is listed, a bitstream builds and loads; Programmer vs openFPGALoader.
4. DDR3: both chips usable as one 32-bit bus; the controller's real latency and bandwidth.
5. **The hard RISC-V**: boots, its real clock (400 or 800 MHz), the ports between it and our logic.
6. USB-A ports: a low-speed keyboard and a mouse through `usb_hid_host`, one per port.
7. **HDMI at 1080p60** on these pins (1.485 Gbit/s per wire through emulated differential pairs): the color bars,
   then pattern 3 (1-pixel detail) crisp on the 1080p monitor. If not: 720p, or 1080p30 at half the speed.
8. **The flash from the fabric** (Phase 2): the configuration flash's pins usable by our logic after the FPGA has
   loaded (Gowin's "MSPI as regular I/O" option, or the AE350's own SPI flash port), and the **bitstream's size**:
   Kickstart sits 8 MB in and must be clear of it. The SD socket's card-detect pin, if it has one.
9. The SD slot's multiplexer; the speaker's amplifier and pins (the schematic, downloadable only in a browser:
   dl.sipeed.com, TANG/Console/02_Schematic).

## Sources

- Sipeed: [Tang Console](https://wiki.sipeed.com/hardware/en/tang/tang-console/mega-console.html),
  [Tang Console Retro](https://wiki.sipeed.com/hardware/en/tang/tang-console/retro-console.html),
  [Tang Mega 138K (SOM parameters)](https://wiki.sipeed.com/hardware/en/tang/tang-mega-138k/mega-138k.html),
  [AE350 reference design](https://github.com/sipeed/TangMega-138KPro-example/tree/main/ae350_customized_demo),
  [Mega 60K examples (SDRAM module, DDR3 pins)](https://github.com/sipeed/TangMega-60K-example)
- Gowin / Andes: [announcement of the RISC-V SoC FPGA](https://www.andestech.com/en/2023/08/29/gowin-semiconductor-andes-technology-corp-announce-the-first-risc-v-cpu-and-subsystem-ever-embedded-22nm-soc-fpga/),
  [Andes A25](https://www.andestech.com/en/products-solutions/andescore-processors/riscv-a25/),
  [Gowin Arora V](https://gowinsemi.com/en/product/arora-v-fpga/)
- Pin files: [LiteX Tang Console platform](https://github.com/litex-hub/litex-boards/blob/master/litex_boards/platforms/sipeed_tang_console.py)
  and [dock](https://github.com/litex-hub/litex-boards/blob/master/litex_boards/extensions/sipeed.py),
  [SNESTang console.cst](https://github.com/nand2mario/snestang/blob/master/src/boards/console.cst) (USB-A pins),
  [TangCore](https://nand2mario.github.io/tangcore/) and [its BL616 firmware](https://github.com/nand2mario/firmware-bl616)
- Press: [CNX Software](https://www.cnx-software.com/2025/05/27/sipeed-tang-console-a-gowin-gw5ast-gw5at-board-with-60k-or-138k-lut-for-fpga-development-and-retro-gaming/),
  [Hackster.io](https://www.hackster.io/news/sipeed-takes-on-the-mighty-mister-with-its-tang-console-fpga-development-board-112a417b3ec6)
