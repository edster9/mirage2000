/* ============================================================================
 * Mirage 2000 — the machine, as software sees it (sw/include/mirage2000.h)
 * ============================================================================
 * The memory map and the chips' registers. One place for every address: the
 * Verilog (rtl/system_top.v's decoder), the lab bench's CPU model
 * (sim/common/cpu_bus.h) and this file must agree.
 *
 * PROVISIONAL: the A25's own memory map (where its DDR3, its timer and
 * interrupt controller sit, where it starts after reset) is in Gowin's AE350
 * documents, not read yet. When they arrive, these numbers move to match.
 * ============================================================================ */
#ifndef MIRAGE2000_H
#define MIRAGE2000_H

#include <stdint.h>

/* ---- The memory map ---------------------------------------------------------- */
#define M2K_DDR3_BASE      0x00000000u   /* the CPU's own memory: 512 MB of DDR3 ("fast RAM") */
#define M2K_DDR3_SIZE      0x20000000u
#define M2K_BOOTROM_BASE   0x80000000u   /* the boot ROM (16 KB of block RAM): the CPU starts here */
#define M2K_BOOTROM_SIZE   0x00004000u
#define M2K_SYSCTL_BASE    0xA0000000u   /* the system controller */
#define M2K_UART_BASE      0xA0010000u   /* the serial port */

#define M2K_REG(base, off) (*(volatile uint32_t *)((base) + (off)))

/* ---- System controller (rtl/io/sysctl.v) ---------------------------------------- */
#define SYS_ID          M2K_REG(M2K_SYSCTL_BASE, 0x00)   /* 0x4D324B30 "M2K0" */
#define SYS_BUILD       M2K_REG(M2K_SYSCTL_BASE, 0x04)   /* 0 lab bench, 1 board */
#define SYS_CLOCK       M2K_REG(M2K_SYSCTL_BASE, 0x08)   /* master clock, Hz */
#define SYS_SWITCHES    M2K_REG(M2K_SYSCTL_BASE, 0x0C)
#define SYS_LEDS        M2K_REG(M2K_SYSCTL_BASE, 0x10)
#define SYS_SCRATCH     M2K_REG(M2K_SYSCTL_BASE, 0x14)
#define SYS_ID_VALUE    0x4D324B30u

/* ---- Serial port (rtl/io/uart.v) ---------------------------------------------- */
#define UART_DATA       M2K_REG(M2K_UART_BASE, 0x00)     /* read: bits 7..0, bit 31 = empty */
#define UART_STATUS     M2K_REG(M2K_UART_BASE, 0x04)
#define UART_DIVISOR    M2K_REG(M2K_UART_BASE, 0x08)
#define UART_RX_READY   (1u << 0)
#define UART_TX_READY   (1u << 1)
#define UART_TX_IDLE    (1u << 2)
#define UART_OVERRUN    (1u << 3)
#define UART_INTR       (1u << 4)
#define UART_EMPTY      (1u << 31)                       /* in DATA: there was no byte */

#endif
