/* ============================================================================
 * Mirage 2000 — the machine, as software sees it (sw/include/mirage2000.h)
 * ============================================================================
 * The memory map and the chips' registers. One place for every address: the
 * Verilog (rtl/system_top.v's decoder), the lab bench's CPU model
 * (sim/common/a25.h: which addresses reach our pins) and this file must agree.
 *
 * The A25 decides what reaches our logic (Gowin's AE350 manual, Table 3-1;
 * docs/ae350-notes.md): the ROM region at 0x8000_0000 (our boot ROM: the CPU
 * starts there) and the "extended AHB slave" window 0xE800_0000 .. 0xEFFF_FFFF
 * (128 MB: chip RAM at the bottom, every chip's registers in the top 16 MB,
 * 64 KB each). The AE350's own parts: the PLIC at 0xE400_0000, the machine timer
 * at 0xE600_0000, its peripherals at 0xF000_0000 and up.
 * (Days 1-2 used guesses at 0x9000_0000 and 0xA000_0000: the AE350 has its local
 * memories there. Moved on Day 3.)
 * ============================================================================ */
#ifndef MIRAGE2000_H
#define MIRAGE2000_H

#include <stdint.h>

/* ---- The memory map ---------------------------------------------------------- */
#define M2K_DDR3_BASE      0x00000000u   /* the CPU's own memory: DDR3 ("fast RAM") */
#define M2K_DDR3_SIZE      0x20000000u   /* (512 MB reachable; the machine uses 128 MB: below) */
#define M2K_BOOTROM_BASE   0x80000000u   /* the boot ROM (16 KB of block RAM): the CPU starts here */
#define M2K_BOOTROM_SIZE   0x00004000u
#define M2K_CHIPRAM_BASE   0xE8000000u   /* chip RAM: what the custom chips can see (screens ...) */
#define M2K_CHIPRAM_SIZE   0x02000000u   /* 32 MB: the SDRAM module, behind Mira (Day 5) */
#define M2K_SYSCTL_BASE    0xEF000000u   /* the system controller */
#define M2K_UART_BASE      0xEF010000u   /* the serial port */
#define M2K_FLASH_BASE     0xEF020000u   /* the flash's SPI controller */
#define M2K_SD_BASE        0xEF030000u   /* the SD card's controller */
#define M2K_IRIS_BASE      0xEF040000u   /* Iris, the display chip */
#define M2K_IDA_BASE       0xEF050000u   /* Ida, the I/O chip: the keyboard and the mouse */
#define M2K_BELLA_BASE     0xEF060000u   /* Bella, the blitter */
#define M2K_PLIC_BASE      0xE4000000u   /* the AE350's interrupt controller */
#define M2K_PLMT_BASE      0xE6000000u   /* the AE350's machine timer (mtime, mtimecmp) */

/* ---- How much memory the machine HAS (decided Day 2, part 2) -------------------
 * The Mirage 2000 is a well-equipped computer of the year 2000: 32 MB of chip RAM
 * (screens, textures, sound: a top graphics card of 2000) and 128 MB of fast RAM
 * (CPU, OS, programs), 256 MB with the "maxed out" expansion. The DDR3 holds
 * more (512 MB reachable by the CPU), but the machine uses and reports only its
 * fast RAM: software lives within a real machine's limits. */
#define M2K_FASTRAM_SIZE   0x08000000u   /* 128 MB (the expansion: 256 MB) */

/* ---- Where things live (Phase 2: the boot) -------------------------------------
 * The boot ROM uses the first megabyte of fast RAM for its variables and stack.
 * Kickstart lives in the top 8 MB of fast RAM, the way the Amiga kept its
 * Kickstart at the top of the address space; everything below is free for the
 * system. In the flash, Kickstart sits 8 MB in, above the FPGA's own bitstream
 * (PROVISIONAL: the bitstream's size and the flash's are checked on board day). */
#define M2K_KICK_BASE      (M2K_FASTRAM_SIZE - 0x00800000u)   /* 0x0780_0000: Kickstart, loaded and run here */
#define M2K_KICK_MAX       0x00800000u   /* at most 8 MB */
#define M2K_KICK_FLASH     0x00800000u   /* its offset in the flash */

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
#define UART_IRQEN      M2K_REG(M2K_UART_BASE, 0x0C)     /* STATUS bits that raise the interrupt line */

/* ---- The flash's SPI controller (rtl/io/spi.v) ----------------------------------- */
#define SPI_DATA(base)    M2K_REG(base, 0x00)   /* write: send a byte; read: bit 31 BUSY, 7..0 the byte received */
#define SPI_CTRL(base)    M2K_REG(base, 0x04)   /* bit 0 CS (1 = selected) */
#define SPI_DIVIDER(base) M2K_REG(base, 0x08)   /* SCK = clock / (2 x (DIVIDER + 1)) */
#define SPI_BUSY          (1u << 31)
#define SPI_CS            (1u << 0)

/* ---- The SD card's controller (rtl/io/sdhost.v: all of it is explained there) ------- */
#define SD_CMD            M2K_REG(M2K_SD_BASE, 0x00)   /* write: a command (and SD_REPLY, SD_LONG); read: SD_BUSY, SD_NONE, SD_SUM */
#define SD_ARG            M2K_REG(M2K_SD_BASE, 0x04)
#define SD_ANSWER(n)      M2K_REG(M2K_SD_BASE, 0x08 + 4 * (n))   /* its last 128 bits */
#define SD_CTRL           M2K_REG(M2K_SD_BASE, 0x18)   /* 7:0 DIVIDER, 10:8 SAMPLE, SD_WIDE, SD_CLOCK; read: SD_PRESENT */
#define SD_DATA           M2K_REG(M2K_SD_BASE, 0x1C)   /* write: SD_READ, SD_WRITE, SD_SMALL or 0; read: the state */
#define SD_QUEUE          M2K_REG(M2K_SD_BASE, 0x20)   /* the blocks' next 4 bytes */
#define SD_REPLY          (1u << 6)
#define SD_LONG           (1u << 7)
#define SD_BUSY           (1u << 31)
#define SD_NONE           (1u << 0)                    /* no answer */
#define SD_SUM            (1u << 1)                    /* its checksum was wrong */
#define SD_SAMPLE(n)      ((uint32_t)(n) << 8)
#define SD_WIDE           (1u << 11)
#define SD_CLOCK          (1u << 12)
#define SD_PRESENT        (1u << 31)
#define SD_READ           (1u << 0)
#define SD_WRITE          (1u << 1)
#define SD_SMALL          (1u << 2)
#define SD_ERROR          (1u << 1)                    /* reading SD_DATA: a wrong checksum, or a block refused */
#define SD_HOLD           (1u << 2)                    /* the card holds DAT0 low: busy */
#define SD_WRITTEN        (1u << 3)
#define SD_BLOCKS(v)      ((v) >> 4 & 7)               /* whole blocks in the queue */

/* ---- Iris, the display chip (rtl/iris/iris.v) ------------------------------------------ */
#define IRIS_CONTROL      M2K_REG(M2K_IRIS_BASE, 0x00)   /* bit 0 ENABLE, bits 6:4 DEPTH */
#define IRIS_BASE         M2K_REG(M2K_IRIS_BASE, 0x04)   /* the screen's first byte: an offset in chip RAM, or ... */
#define IRIS_BASE_MAIN    0x80000000u                    /* ... with this bit an address in main memory (clean the data cache!) */
#define IRIS_STRIDE       M2K_REG(M2K_IRIS_BASE, 0x08)   /* bytes from one line to the next */
#define IRIS_SIZE         M2K_REG(M2K_IRIS_BASE, 0x0C)   /* bits 11:0 width, 26:16 height */
#define IRIS_POS          M2K_REG(M2K_IRIS_BASE, 0x10)   /* bits 11:0 x, 26:16 y on the 1080p picture */
#define IRIS_SCALE        M2K_REG(M2K_IRIS_BASE, 0x14)   /* bits 3:0 across, 19:16 down */
#define IRIS_BORDER       M2K_REG(M2K_IRIS_BASE, 0x18)   /* 0x00RRGGBB */
#define IRIS_BEAM         M2K_REG(M2K_IRIS_BASE, 0x1C)   /* bits 11:0 x, 26:16 y */
#define IRIS_FRAME        M2K_REG(M2K_IRIS_BASE, 0x20)
#define IRIS_STATUS       M2K_REG(M2K_IRIS_BASE, 0x24)   /* bit 0 VBLANK, bit 1 LINE (write 1s to clear) */
#define IRIS_IRQEN        M2K_REG(M2K_IRIS_BASE, 0x28)   /* bit 0: VBLANK raises the interrupt line, bit 1: LINE */
#define IRIS_UNDERRUNS    M2K_REG(M2K_IRIS_BASE, 0x2C)   /* lines shown before their words came (write: clear) */
#define IRIS_LINE         M2K_REG(M2K_IRIS_BASE, 0x30)   /* bits 10:0: LINE is set when the beam gets to this line */
#define IRIS_CURSOR_POS   M2K_REG(M2K_IRIS_BASE, 0x40)   /* bits 11:0 x, 26:16 y (1080p pixels) */
#define IRIS_CURSOR_CTRL  M2K_REG(M2K_IRIS_BASE, 0x44)   /* bit 0 visible, bits 11:8 scale */
#define IRIS_CURSOR_COLOR(i) M2K_REG(M2K_IRIS_BASE, 0x44 + 4 * (i))   /* i = 1..3; 0 is transparent */
#define IRIS_CURSOR_SHAPE(w) M2K_REG(M2K_IRIS_BASE, 0x100 + 4 * (w)) /* 64 words: row r = words 2r, 2r+1 */
#define IRIS_PALETTE(i)   M2K_REG(M2K_IRIS_BASE, 0x400 + 4 * (i))
#define IRIS_ENABLE       (1u << 0)
#define IRIS_DEPTH_1      (0u << 4)                      /* bits per pixel: 1, 2, 4, 8 (palette), 16 (RGB 5:6:5) */
#define IRIS_DEPTH_2      (1u << 4)
#define IRIS_DEPTH_4      (2u << 4)
#define IRIS_DEPTH_8      (3u << 4)
#define IRIS_DEPTH_16     (4u << 4)
#define IRIS_DEPTH_32     (5u << 4)
#define IRIS_VBLANK       (1u << 0)
#define IRIS_AT_LINE      (1u << 1)

/* ---- Ida, the I/O chip (rtl/ida/ida.v): the keyboard and the mouse ----------------- */
#define IDA_KEY           M2K_REG(M2K_IDA_BASE, 0x00)    /* R: bit 31 EVENT, 23:16 mods then, 8 DOWN, 7:0 USB code; W: take it */
#define IDA_KEYSTAT       M2K_REG(M2K_IDA_BASE, 0x04)    /* bit 0 OVERRUN (write 1 to clear) */
#define IDA_MODS          M2K_REG(M2K_IDA_BASE, 0x08)    /* the modifiers held now (USB's order) */
#define IDA_MOUSEX        M2K_REG(M2K_IDA_BASE, 0x10)    /* bits 15:0: the sum of every move right (wraps) */
#define IDA_MOUSEY        M2K_REG(M2K_IDA_BASE, 0x14)    /* bits 15:0: the sum of every move down (wraps) */
#define IDA_BUTTONS       M2K_REG(M2K_IDA_BASE, 0x18)    /* bit 0 left, 1 right, 2 middle */
#define IDA_TABLET        M2K_REG(M2K_IDA_BASE, 0x1C)    /* bit 31 VALID, 26:16 y, 11:0 x: a tablet's place on the picture */
#define IDA_IRQEN         M2K_REG(M2K_IDA_BASE, 0x20)    /* bit 0 key events, bit 1 mouse changes raise the line */
#define IDA_STATUS        M2K_REG(M2K_IDA_BASE, 0x24)    /* bit 0 a key event waiting, bit 1 the mouse changed (write 1 to clear) */
#define IDA_WHEEL         M2K_REG(M2K_IDA_BASE, 0x28)    /* bits 15:0: the sum of the wheel's steps, + away from you (wraps) */
#define IDA_EVENT         (1u << 31)
#define IDA_DOWN          (1u << 8)

/* Bella, the blitter (rtl/bella/bella.v): fills and copies rectangles in main memory. A job: every
 * word it uses (nothing stays from the one before), BELLA_GO last. Look at FREE first; and clean the
 * CPU's data cache of everything she reads or writes. */
#define BELLA_STATUS      M2K_REG(M2K_BELLA_BASE, 0x00)  /* R: bit 0 BUSY, 7:4 FREE places in the queue (of 7), 31:16 jobs DONE (wraps) */
#define BELLA_IRQ         M2K_REG(M2K_BELLA_BASE, 0x04)  /* bit 0 a job with BELLA_GO_IRQ is done (write 1 to clear), bit 8 ENABLE */
#define BELLA_CAN         M2K_REG(M2K_BELLA_BASE, 0x08)  /* R: bit 0: she can MIX and REORDER (the first Bella: 0) */
#define BELLA_ID          M2K_REG(M2K_BELLA_BASE, 0x0C)  /* R: BELLA_ID_VALUE; 0 in a design without her */
#define BELLA_DST         M2K_REG(M2K_BELLA_BASE, 0x40)  /* the first row's first byte in main memory */
#define BELLA_STRIDES     M2K_REG(M2K_BELLA_BASE, 0x44)  /* bytes from a row to the next, signed: 15:0 DST's, 31:16 SRC's */
#define BELLA_SIZE        M2K_REG(M2K_BELLA_BASE, 0x48)  /* 11:0 width in pixels (a row: 8,000 bytes at most), 27:16 height */
#define BELLA_SRC         M2K_REG(M2K_BELLA_BASE, 0x4C)
#define BELLA_COLOR       M2K_REG(M2K_BELLA_BASE, 0x50)  /* 8 and 16 bits a pixel: repeated to 32 */
#define BELLA_BACK        M2K_REG(M2K_BELLA_BASE, 0x54)
#define BELLA_MASK        M2K_REG(M2K_BELLA_BASE, 0x58)  /* a bit a pixel, the leftmost in a byte's bit 7 */
#define BELLA_MASKING     M2K_REG(M2K_BELLA_BASE, 0x5C)  /* 15:0 its stride, 19:16 pixels to skip; a pattern: 22:20 first row, 25:24 log2 of its rows */
#define BELLA_PATTERN(i)  M2K_REG(M2K_BELLA_BASE, 0x60 + 4 * (i))  /* 0..3: two rows of 16 pixels each, the first in 15:0 */
#define BELLA_BEAM        M2K_REG(M2K_BELLA_BASE, 0x70)  /* with BELLA_GO_WAIT: stay clear of lines 10:0 .. 26:16 of the picture */
#define BELLA_GO          M2K_REG(M2K_BELLA_BASE, 0x74)
#define BELLA_BLEND       M2K_REG(M2K_BELLA_BASE, 0x78)  /* for MIX and REORDER: 7:0 opacity, 8 byte 3 of the source (or COLOR) is its alpha, 23:16 order */
#define BELLA_ID_VALUE    0x42454C4Cu                    /* "BELL" */
#define BELLA_BUSY        (1u << 0)
#define BELLA_FREE(st)    (((st) >> 4) & 15u)
#define BELLA_DONE(st)    ((st) >> 16)
#define BELLA_GO_SOURCE   (1u << 0)                      /* pixels from SRC (else COLOR) */
#define BELLA_GO_MASK     (1u << 1)                      /* only where the mask in memory has a 1 */
#define BELLA_GO_PATTERN  (2u << 1)                      /* ... or the pattern */
#define BELLA_GO_OPAQUE   (1u << 3)                      /* BACK where it has a 0 */
#define BELLA_GO_INVERT   (1u << 4)
#define BELLA_GO_BYTES(l) ((uint32_t)(l) << 5)           /* log2 of the bytes a pixel: 0, 1, 2 */
#define BELLA_GO_WAIT     (1u << 7)
#define BELLA_GO_IRQ      (1u << 8)
#define BELLA_GO_ALPHAMASK (3u << 1)                     /* a mask of one byte a pixel, its alpha (with MIX) */
#define BELLA_GO_MIX      (1u << 9)                      /* mixed with what's there, by its alpha (4 bytes a pixel) */
#define BELLA_GO_REORDER  (1u << 10)                     /* the source's bytes in another order (4 bytes a pixel) */
#define BELLA_BLEND_ALPHA (1u << 8)
#define BELLA_ORDER(b0, b1, b2, b3) ((uint32_t)((b0) | (b1) << 2 | (b2) << 4 | (b3) << 6) << 16)  /* which of the source's bytes becomes byte 0, 1, 2, 3 */

/* ---- Interrupts and time: the AE350's PLIC and machine timer (docs/ae350-notes.md) ---------
 * Our chips' interrupt lines are the A25's EXT_INT[15:0]; the PLIC numbers them as
 * sources GP0 = 4, GP1..GP15 = 11..25. The machine timer counts M2K_MTIME_HZ. */
#define M2K_IRQ_IRIS      0                              /* EXT_INT line: Iris (VBLANK) */
#define M2K_IRQ_UART      1                              /* EXT_INT line: the UART */
#define M2K_IRQ_IDA       2                              /* EXT_INT line: Ida (a key, the mouse) */
#define M2K_IRQ_BELLA     3                              /* EXT_INT line: Bella (a job is done) */

#define M2K_PLIC_SOURCE(line) ((line) == 0 ? 4u : 10u + (line))
#define PLIC_PRIORITY(n)  M2K_REG(M2K_PLIC_BASE, 4 * (n))
#define PLIC_PENDING      M2K_REG(M2K_PLIC_BASE, 0x1000)
#define PLIC_ENABLE_M     M2K_REG(M2K_PLIC_BASE, 0x2000) /* context 0: hart 0, machine mode */
#define PLIC_THRESHOLD_M  M2K_REG(M2K_PLIC_BASE, 0x200000)
#define PLIC_CLAIM_M      M2K_REG(M2K_PLIC_BASE, 0x200004) /* read: claim; write: complete */
#define M2K_MTIME_HZ      SYS_CLOCK                      /* mtime counts our own clock (board day): ask it */
#define PLMT_MTIME_LO     M2K_REG(M2K_PLMT_BASE, 0x0)
#define PLMT_MTIME_HI     M2K_REG(M2K_PLMT_BASE, 0x4)
#define PLMT_MTIMECMP_LO  M2K_REG(M2K_PLMT_BASE, 0x8)
#define PLMT_MTIMECMP_HI  M2K_REG(M2K_PLMT_BASE, 0xC)

/* ---- The Kickstart image ------------------------------------------------------------
 * What the boot ROM loads, from the flash or from a KICK file on the SD card: this
 * 32-byte header, then the program, all of it linked to run at load_addr. The
 * checksum is the Amiga's own (every Kickstart ROM since 1985): add up all the
 * 32-bit words of the image, header included, carrying any overflow back into
 * the sum; a good image comes to exactly 0xFFFFFFFF (the `checksum` word is
 * chosen to make it so: sw/tools/mkkick.py). */
#define KICK_MAGIC        0x4B43494Bu   /* "KICK", as bytes in memory */

struct kick_header {
    uint32_t magic;          /* KICK_MAGIC */
    uint32_t version;        /* major << 16 | minor */
    uint32_t load_addr;      /* where the image goes (M2K_KICK_BASE) */
    uint32_t entry;          /* where to jump */
    uint32_t size;           /* bytes in the image, header included (a multiple of 4) */
    uint32_t checksum;       /* makes the Amiga-style sum come to 0xFFFFFFFF */
    uint32_t reserved[2];
};

/* How Kickstart was found: the boot ROM passes it in a0 (the first argument). */
#define BOOT_FROM_FLASH   1u
#define BOOT_FROM_SD      2u
#define BOOT_FROM_SERIAL  3u

#endif
