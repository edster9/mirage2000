/* ============================================================================
 * Mirage 2000 — the boot ROM (sw/boot/boot.c)
 * ============================================================================
 * Phase 2: the boot, Amiga-style updated. The boot ROM's one job is to find
 * Kickstart (the operating system's kernel and core libraries), load it into
 * the DDR3 and start it:
 *
 *   0. Over the serial port, if a PC is sending 'K's as we start (sw/tools/sendkick.py):
 *      for trying a new Kickstart on the board without touching the card.
 *   1. A KICK file on the SD card, if there is one: a new Kickstart is tried
 *      by copying one file onto a card (the Amiga 1000's Kickstart disk, reborn).
 *   2. Otherwise the Kickstart in the flash, 8 MB in.
 *   3. Neither? Say so, and wait for a card to be inserted (the Amiga's "insert
 *      disk" hand, on the serial terminal for now).
 *
 * An image is believed only if its header makes sense and its checksum (the
 * Amiga's: sw/include/mirage2000.h) comes out right. A bad image on the card
 * falls back to the flash.
 * ============================================================================ */
#include <stdint.h>

#include "console.h"
#include "mirage2000.h"

#define BOOT_VERSION "0.4"

/* ============================================================================
 * SPI: one byte each way
 * ============================================================================ */
static uint8_t spi_xfer(uint32_t base, uint8_t out) {
    SPI_DATA(base) = out;
    uint32_t d;
    while ((d = SPI_DATA(base)) & SPI_BUSY) {}   /* one read: still busy? else the byte */
    return (uint8_t)d;
}

/* ============================================================================
 * The flash
 * ============================================================================ */
static void flash_read(uint32_t addr, void *dst, uint32_t n) {
    uint8_t *p = dst;
    SPI_CTRL(M2K_FLASH_BASE) = SPI_CS;
    spi_xfer(M2K_FLASH_BASE, 0x03);              /* READ, then a 24-bit address */
    spi_xfer(M2K_FLASH_BASE, (uint8_t)(addr >> 16));
    spi_xfer(M2K_FLASH_BASE, (uint8_t)(addr >> 8));
    spi_xfer(M2K_FLASH_BASE, (uint8_t)addr);
    while (n--) *p++ = spi_xfer(M2K_FLASH_BASE, 0xFF);   /* it keeps sending, byte after byte */
    SPI_CTRL(M2K_FLASH_BASE) = 0;
}

static uint32_t flash_id(void) {
    SPI_CTRL(M2K_FLASH_BASE) = SPI_CS;
    spi_xfer(M2K_FLASH_BASE, 0x9F);              /* JEDEC ID: maker, type, size */
    uint32_t id = (uint32_t)spi_xfer(M2K_FLASH_BASE, 0xFF) << 16;
    id |= (uint32_t)spi_xfer(M2K_FLASH_BASE, 0xFF) << 8;
    id |= spi_xfer(M2K_FLASH_BASE, 0xFF);
    SPI_CTRL(M2K_FLASH_BASE) = 0;
    return id;
}

/* ============================================================================
 * The SD card (rtl/io/sdhost.v): four data wires, 25 MHz: 12 MB/s
 * ============================================================================ */
#define SD_START 185                             /* DIVIDER: 400 kHz, as cards start */
#define SD_RUN   (2u | SD_SAMPLE(2) | SD_CLOCK)  /* 25 MHz, and when to look at its wires */

static int sd_block_addr;                        /* SDHC/SDXC: block numbers; old SDSC: bytes */
static uint32_t sd_rca;                          /* the address it gave itself (bits 31..16) */

/* A command. 0 = answered, or SD_NONE / SD_SUM (the answer's checksum was wrong). */
static uint32_t sd_cmd(uint32_t cmd, uint32_t arg) {
    SD_ARG = arg;
    SD_CMD = cmd;
    uint32_t s;
    while ((s = SD_CMD) & SD_BUSY) {}
    return s & (SD_NONE | SD_SUM);
}
static uint32_t sd_value(void) { return SD_ANSWER(1) << 24 | SD_ANSWER(0) >> 8; }

/* A while: n register reads (on the board 1/4 microsecond each, in the lab bench less). */
static void sd_wait(uint32_t n) { while (n--) (void)SD_DATA; }

/* Is a card there? Ask it: CMD0 ("reset") has no answer, but CMD8 after it has. The socket's own
 * sense pin says "no" when it can, but it can't be trusted to say "yes": the Tang Console's
 * doesn't move at all, card or no card, so there the board says "maybe" (board day). */
static int sd_there(void) {
    if (!(SD_CTRL & SD_PRESENT)) return 0;
    SD_DATA = 0;
    SD_CTRL = SD_START | SD_SAMPLE(1) | SD_CLOCK;
    sd_wait(8000);                               /* 74 clocks or more to wake it (185 us) */
    sd_cmd(0, 0);
    return sd_cmd(8 | SD_REPLY, 0x1AA) == 0 && (sd_value() & 0xFFF) == 0x1AA;
}

/* Start the card up. 0 = ready; otherwise a short reason. */
static const char *sd_start(void) {
    if (!sd_there()) return "no answer to CMD8";

    /* ACMD41 ("start up, I can do high capacity") until the card says it's done: real cards
     * take up to a second (each try: 0.3 ms). */
    uint32_t ocr = 0;
    for (int tries = 0; tries < 5000 && !(ocr >> 31); ++tries) {
        if (sd_cmd(55 | SD_REPLY, 0)) return "no answer to CMD55";
        if (!(sd_cmd(41 | SD_REPLY, 0x40FF8000u) & SD_NONE)) ocr = sd_value();   /* (no checksum in this one) */
    }
    if (!(ocr >> 31)) return "it never finished starting up";
    sd_block_addr = (ocr >> 30) & 1;             /* CCS: a high-capacity card */

    if (sd_cmd(2 | SD_REPLY | SD_LONG, 0)) return "no answer to CMD2";
    if (sd_cmd(3 | SD_REPLY, 0)) return "no answer to CMD3";
    sd_rca = sd_value() & 0xFFFF0000u;
    if (sd_cmd(7 | SD_REPLY, sd_rca)) return "no answer to CMD7";
    for (int i = 0; i < 1000000 && (SD_DATA & SD_HOLD); ++i) {}
    if (!sd_block_addr && sd_cmd(16 | SD_REPLY, 512)) return "can't set 512-byte blocks";
    if (sd_cmd(55 | SD_REPLY, sd_rca) || sd_cmd(6 | SD_REPLY, 2)) return "it doesn't take four wires";
    SD_CTRL = SD_RUN | SD_WIDE;
    return 0;
}

static int sd_read(uint32_t block, uint8_t *dst) {
    for (int tries = 0; tries < 3; ++tries) {
        SD_DATA = SD_READ;
        uint32_t s = 0;
        if (!sd_cmd(17 | SD_REPLY, sd_block_addr ? block : block * 512u))
            for (int i = 0; i < 1000000 && !(SD_BLOCKS(s) || (s & SD_ERROR)); ++i) s = SD_DATA;
        if (SD_BLOCKS(s)) {
            for (int i = 0; i < 512; i += 4) {
                const uint32_t w = SD_QUEUE;
                dst[i] = (uint8_t)w;
                dst[i + 1] = (uint8_t)(w >> 8);
                dst[i + 2] = (uint8_t)(w >> 16);
                dst[i + 3] = (uint8_t)(w >> 24);
            }
            SD_DATA = 0;
            return 1;
        }
        SD_DATA = 0;
        sd_wait(1000);
    }
    return 0;
}

static void sd_stop(void) {
    SD_DATA = 0;
    SD_CTRL = 2;                                 /* its clock stops */
}

/* ============================================================================
 * FAT32: just enough to find and read one file in the root directory
 * ============================================================================
 * The card: block 0 is a partition table (MBR); the partition starts with the
 * FAT32 boot block (the BPB: the layout's numbers). Then the FAT (one 32-bit
 * entry per cluster: the next cluster of the same file), then the clusters.
 * A directory is a file of 32-byte entries. (The Mirage 64's kernel had the
 * whole of FAT32; this is the boot ROM's minimum.) */
static uint8_t sector[512];
static uint32_t fat_start, data_start, root_cluster, sectors_per_cluster;

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

static int is_fat32_bpb(const uint8_t *b) {
    return b[510] == 0x55 && b[511] == 0xAA && le16(b + 11) == 512 && b[13] != 0 &&
           b[82] == 'F' && b[83] == 'A' && b[84] == 'T' && b[85] == '3' && b[86] == '2';
}

static const char *fat_mount(void) {
    if (!sd_read(0, sector)) return "can't read block 0";
    uint32_t part = 0;
    if (!is_fat32_bpb(sector)) {                 /* not a bare FAT32: a partition table */
        if (sector[510] != 0x55 || sector[511] != 0xAA) return "no partition table";
        const uint8_t type = sector[0x1C2];
        if (type != 0x0B && type != 0x0C) return "the first partition isn't FAT32";
        part = le32(sector + 0x1C6);
        if (!sd_read(part, sector) || !is_fat32_bpb(sector)) return "the partition isn't FAT32";
    }
    sectors_per_cluster = sector[13];
    fat_start = part + le16(sector + 14);        /* after the reserved blocks */
    data_start = fat_start + sector[16] * le32(sector + 36);   /* after every copy of the FAT */
    root_cluster = le32(sector + 44);
    return 0;
}

static uint32_t cluster_block(uint32_t c) { return data_start + (c - 2) * sectors_per_cluster; }

static uint32_t fat_next(uint32_t c) {
    if (!sd_read(fat_start + c / 128, sector)) return 0x0FFFFFFF;
    return le32(sector + (c % 128) * 4) & 0x0FFFFFFF;
}

/* Find `name` (11 characters, 8.3 as stored: "KICK       ") in the root directory. */
static int fat_find(const char *name, uint32_t *first_cluster, uint32_t *size) {
    for (uint32_t c = root_cluster; c >= 2 && c < 0x0FFFFFF8; c = fat_next(c)) {
        for (uint32_t s = 0; s < sectors_per_cluster; ++s) {
            if (!sd_read(cluster_block(c) + s, sector)) return 0;
            for (int i = 0; i < 512; i += 32) {
                const uint8_t *e = sector + i;
                if (e[0] == 0x00) return 0;      /* the end of the directory */
                if (e[0] == 0xE5 || (e[11] & 0x18) || e[11] == 0x0F) continue;   /* deleted, dir, label, long name */
                int same = 1;
                for (int k = 0; k < 11; ++k) same &= e[k] == (uint8_t)name[k];
                if (same) {
                    *first_cluster = le16(e + 20) << 16 | le16(e + 26);
                    *size = le32(e + 28);
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Read a file's clusters straight to `dst` (whole blocks: up to 511 bytes past
 * the end get written too). */
static int fat_load(uint32_t c, uint32_t size, uint8_t *dst) {
    uint32_t done = 0;
    while (done < size) {
        if (c < 2 || c >= 0x0FFFFFF8) return 0;  /* the chain ended too soon */
        for (uint32_t s = 0; s < sectors_per_cluster && done < size; ++s, done += 512)
            if (!sd_read(cluster_block(c) + s, dst + done)) return 0;
        c = fat_next(c);
    }
    return 1;
}

/* ============================================================================
 * Kickstart images
 * ============================================================================ */
/* Is this header believable? 0 = yes; otherwise why not. */
static const char *check_header(const struct kick_header *h) {
    if (h->magic == 0xFFFFFFFFu) return "empty (erased)";
    if (h->magic != KICK_MAGIC) return "no Kickstart there";
    if (h->size < sizeof *h || h->size > M2K_KICK_MAX || (h->size & 3)) return "its size makes no sense";
    if (h->load_addr < 0x00100000u || h->load_addr + h->size > M2K_DDR3_BASE + M2K_DDR3_SIZE)
        return "it wants to load outside the free DDR3";
    if (h->entry < h->load_addr || h->entry >= h->load_addr + h->size) return "its entry point is outside it";
    return 0;
}

/* The Amiga's Kickstart checksum: add every 32-bit word, carrying overflow back in. */
static uint32_t kick_sum(const uint32_t *p, uint32_t words) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < words; ++i) {
        const uint32_t t = sum + p[i];
        sum = t + (t < sum);                     /* the end-around carry */
    }
    return sum;
}

static void say_version(uint32_t v) {
    con_dec(v >> 16);
    con_putc('.');
    con_dec(v & 0xFFFF);
}

/* Checked and loaded: report and say yes, or say why not. */
static int verify(const struct kick_header *h, const char *where) {
    const uint32_t sum = kick_sum((const uint32_t *)h->load_addr, h->size / 4);
    con_puts("  Kickstart ");
    say_version(h->version);
    con_puts(" from ");
    con_puts(where);
    con_puts(": ");
    con_num(h->size);
    con_puts(" bytes at 0x");
    con_hex(h->load_addr, 8);
    if (sum != 0xFFFFFFFFu) {
        con_puts(", checksum WRONG (0x");
        con_hex(sum, 8);
        con_puts(")\n");
        return 0;
    }
    con_puts(", checksum OK\n");
    return 1;
}

/* The SD card: a KICK file? Returns its header (loaded and checked) or 0.
 * `seen` = was a card in the socket when we looked. */
static const struct kick_header *try_sd(uint32_t *seen) {
    con_puts("SD card : ");
    *seen = (uint32_t)sd_there();
    if (!*seen) {
        con_puts("none\n");
        return 0;
    }
    const char *why = sd_start();
    if (!why) why = fat_mount();
    uint32_t cluster = 0, size = 0;
    if (!why && !fat_find("KICK       ", &cluster, &size)) why = "no KICK file on it";
    if (why) {
        con_puts(why);
        con_puts("\n");
        sd_stop();
        return 0;
    }
    con_puts(sd_block_addr ? "SDHC, FAT32, " : "SDSC, FAT32, ");
    con_puts("a KICK file of ");
    con_num(size);
    con_puts(" bytes\n");

    /* The header first (it lands in `sector`), then the whole file where it says. */
    static struct kick_header h;
    if (!sd_read(cluster_block(cluster), sector)) why = "can't read it";
    if (!why) {
        h = *(const struct kick_header *)sector;
        why = check_header(&h);
    }
    if (!why && h.size != size) why = "the header's size isn't the file's";
    if (!why && !fat_load(cluster, size, (uint8_t *)h.load_addr)) why = "can't read it";
    sd_stop();
    if (why) {
        con_puts("  KICK: ");
        con_puts(why);
        con_puts("\n");
        return 0;
    }
    return verify(&h, "the SD card") ? &h : 0;
}

/* The flash: Kickstart 8 MB in? */
static const struct kick_header *try_flash(void) {
    SPI_DIVIDER(M2K_FLASH_BASE) = 1;             /* 37.1 MHz: within READ's 50 MHz */
    const uint32_t id = flash_id();
    con_puts("Flash   : JEDEC ID ");
    con_hex(id, 6);
    if ((id & 0xFF) >= 0x10 && (id & 0xFF) <= 0x20) {
        con_puts(" (");
        con_num((1u << (id & 0xFF)) >> 20);    /* the last byte is log2 of the size */
        con_puts(" MB)");
    }
    con_puts("\n");

    static struct kick_header h;
    flash_read(M2K_KICK_FLASH, &h, sizeof h);
    const char *why = check_header(&h);
    if (why) {
        con_puts("  Kickstart: ");
        con_puts(why);
        con_puts("\n");
        return 0;
    }
    flash_read(M2K_KICK_FLASH, (void *)h.load_addr, h.size);
    return verify(&h, "the flash") ? &h : 0;
}

/* ============================================================================
 * The serial port: a Kickstart sent by a PC (sw/tools/sendkick.py)
 * ============================================================================
 *   PC: K K K K ... (while the machine starts)     ROM: "Serial  : send\n"
 *   PC: 0x02, the KICK image                       ROM: checks it, starts it */
static int ser_get(uint32_t ms) {                /* a byte, or -1 after ms of silence */
    const uint32_t start = PLMT_MTIME_LO, wait = SYS_CLOCK / 1000 * ms;
    for (;;) {
        const uint32_t d = UART_DATA;
        if (!(d & UART_EMPTY)) return (int)(d & 0xFF);
        if (PLMT_MTIME_LO - start > wait) return -1;
    }
}

static int ser_bytes(uint8_t *p, uint32_t n) {
    while (n--) {
        const int c = ser_get(1000);
        if (c < 0) return 0;
        *p++ = (uint8_t)c;
    }
    return 1;
}

static int ser_until(int what) {                 /* skip up to and including this byte */
    int c;
    while ((c = ser_get(3000)) >= 0) if (c == what) return 1;
    return 0;
}

static const struct kick_header *try_serial(void) {
    if (ser_get(20) != 'K') return 0;
    con_puts("Serial  : send\n");
    while (!(UART_STATUS & UART_TX_IDLE)) {}
    static struct kick_header h;
    const char *why = 0;
    if (!ser_until(0x02) || !ser_bytes((uint8_t *)&h, sizeof h)) why = "nothing came";
    if (!why) why = check_header(&h);
    if (!why) {
        *(struct kick_header *)h.load_addr = h;
        if (!ser_bytes((uint8_t *)h.load_addr + sizeof h, h.size - sizeof h)) why = "it stopped half-way";
    }
    if (why) {
        con_puts("  ");
        con_puts(why);
        con_puts("\n");
        return 0;
    }
    return verify(&h, "the serial port") ? &h : 0;
}

int main(void) {
    con_puts("\nMirage 2000 boot ROM " BOOT_VERSION "\n");
    const struct kick_header *sent = try_serial();
    for (;;) {
        uint32_t source = BOOT_FROM_SD, seen = 0;
        const struct kick_header *h = sent;
        if (h) source = BOOT_FROM_SERIAL;
        else   h = try_sd(&seen);
        if (!h) {
            source = BOOT_FROM_FLASH;
            h = try_flash();
        }
        if (h) {
            con_puts("Starting Kickstart at 0x");
            con_hex(h->entry, 8);
            con_puts("...\n");
            while (!(UART_STATUS & UART_TX_IDLE)) {}   /* every byte out before we go */
            /* The image arrived as data: the instruction cache must forget whatever it
             * held for those addresses before we run them (fence.i). */
            __asm__ volatile ("fence.i" ::: "memory");
            ((void (*)(uint32_t))h->entry)(source);   /* never comes back */
        }

        /* Nothing to start. Wait for the card to change (inserted, or taken out and
         * put back), then try again. "Change" means: from what it was when we
         * LOOKED, not from what it is now: a card pushed in while this message is
         * still printing counts (found by make test-boot, which did exactly that). */
        con_puts("\nNo Kickstart found. Insert an SD card with a KICK file.\n");
        while ((uint32_t)sd_there() == seen) {}
        /* Just pushed in: let its contacts and its supply settle (50 ms or more). */
        sd_wait(400000);
        con_puts("\n");
    }
}
