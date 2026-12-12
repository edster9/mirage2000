# Lesson 2 — The boot: Kickstart from the flash or the SD card

*Phase 2 of the Mirage 2000 (2026-12-11, Day 2 part 2). The boot ROM stops being "the program" and becomes what an
Amiga's boot ROM was: the thing that finds the operating system, checks it, loads it and starts it.*

> **Addresses moved on Day 3.** This lesson quotes the addresses we guessed at the time (chips at `0xA00x_0000`,
> chip RAM at `0x9000_0000`). Gowin's AE350 manual showed the A25 only passes `0x8000_0000`-`0x8FFF_FFFF` (the
> boot ROM) and `0xE800_0000`-`0xEFFF_FFFF` to our logic, so every chip moved: the system controller to
> `0xEF00_0000`, the UART `0xEF01_0000`, the flash `0xEF02_0000`, the SD card `0xEF03_0000`, Iris `0xEF04_0000`,
> chip RAM `0xE800_0000` (each chip's own register offsets unchanged). [docs/ae350-notes.md](../ae350-notes.md)

![The lab bench after booting Kickstart from the SD card: the boot ROM's report, then Kickstart's own words](img/phase-02-sd-boot.png)

## 1. What Phase 2 is

In Phase 1 the C program lived in the boot ROM. A real computer can't work that way: the ROM is small (16 KB of block
RAM), it's baked into the FPGA's configuration, and changing it means rebuilding the hardware. The Amiga solved this
in 1985. The Amiga 1000 had a tiny boot ROM whose only job was to load **Kickstart** (the kernel and the core
libraries) from a floppy disk into memory. Later Amigas put Kickstart in a ROM chip. The Mirage 2000 takes both ideas:

```text
power on ─▶ the boot ROM (0x8000_0000, in the FPGA)
              │
              ├─ 1. an SD card with a KICK file?  ──yes──▶ load it   (the Amiga 1000's Kickstart disk)
              ├─ 2. Kickstart in the flash, 8 MB in? ─yes─▶ load it   (the later Amigas' Kickstart ROM)
              └─ 3. neither: "No Kickstart found. Insert an SD card with a KICK file." Wait for a card.
                                      │
              check the header and the checksum, copy it to 0x1F80_0000, fence.i, jump
                                      ▼
            Kickstart 0.1 ("Hello from the Mirage 2000!", where it came from, the machine check, echo)
```

The card comes first on purpose. To try a new Kickstart you copy **one file** onto a card. The flash's copy stays
safe, and if the card's Kickstart is damaged, the boot ROM falls back to the flash.

## 2. SPI: one controller design, two chips

The flash and the SD card both speak **SPI**: a clock (SCK), a line out (MOSI), a line in (MISO), and a chip select
(CS, active low). Each clock pulse moves one bit each way, so 8 pulses swap a byte. `rtl/io/spi.v` is the Mirage 64's
SPI controller on the 32-bit bus, and `system_top` has **two of them**: the flash at `0xA002_0000`, the SD card at
`0xA003_0000`.

| Register | Write | Read |
|---|---|---|
| `+0x00` DATA | send this byte (and receive one) | **bit 31 = BUSY**, bits 7..0 = the byte received |
| `+0x04` CTRL | bit 0 = CS | bit 0 = CS, bit 1 = PRESENT (the card-detect switch) |
| `+0x08` DIVIDER | SCK = 148.5 MHz / (2 x (DIVIDER + 1)) | the same |

**BUSY lives in DATA** (the UART does the same with "empty"), so one read both waits and fetches:

```c
SPI_DATA(base) = out;
while ((d = SPI_DATA(base)) & SPI_BUSY) {}   // still busy? else d is the answer
```

The divider matters because the two devices want different speeds. An SD card must be started at **400 kHz or
less** (DIVIDER = 185: 399 kHz, the reset value) and may then go to 25 MHz (DIVIDER = 2: 24.75 MHz). The flash's
READ command works up to 50 MHz (DIVIDER = 1: 37.1 MHz).

## 3. The flash, and where Kickstart lives

The flash is the board's **configuration flash**: at power-on the FPGA loads its own bitstream from the start of
it. Above the bitstream the chip is ours. Two commands are enough:

- `0x9F` **JEDEC ID**: three bytes, maker, type, size. `EF 40 18` is Winbond, SPI NOR, 2^24 bytes = 16 MB.
- `0x03` **READ** + a 3-byte address: the chip then sends byte after byte for as long as you keep clocking.

```text
The flash (16 MB)                         The DDR3 (512 MB)
0x000000 ┌──────────────────────┐         0x0000_0000 ┌──────────────────────┐
         │ the FPGA's bitstream │                     │ the boot ROM's data  │ (first 1 MB)
         │ (its size: checked   │                     ├──────────────────────┤
         │  on board day)       │                     │                      │
0x800000 ├──────────────────────┤                     │   free: the system   │
         │ Kickstart            │ ───── copied ─────▶ │                      │
         ├──────────────────────┤                     ├──────────────────────┤
         │ free                 │         0x1F80_0000 │ Kickstart (8 MB)     │ ◀─ the Amiga kept Kickstart
0xFFFFFF └──────────────────────┘                     │ ... its stack at top │    at the top of memory too
                                          0x1FFF_FFFF └──────────────────────┘
```

## 4. The SD card in SPI mode, and FAT32

An SD card powers up in its own 4-bit mode. Holding CS low while it receives `CMD0` switches it to SPI mode. Then
comes a short conversation (`sd_start()` in `sw/boot/boot.c`), every command 6 bytes long:

| Command | Meaning | The answer we want |
|---|---|---|
| 80 clocks, CS high | "wake up" | |
| `CMD0` | go idle (and into SPI mode) | `0x01` (idle) |
| `CMD8 0x1AA` | "do you speak version 2?" | `0x01` + the pattern `0xAA` echoed back |
| `CMD55`, `ACMD41` | "start up; I can do high capacity", repeated | `0x01` (busy)... then `0x00` |
| `CMD58` | read the OCR register | the CCS bit: **SDHC** (block numbers) or old SDSC (byte addresses) |
| `CMD17 n` | read block n | `0x00`, a wait, the token `0xFE`, 512 bytes, a CRC |

FAT32 needs only a few numbers from the boot block (the **BPB**): sectors per cluster, the reserved blocks, the size
and number of FATs, and the root directory's first cluster. From those come where the FAT starts and where the
clusters start. Then:

- the **root directory** is a file of 32-byte entries: the 8.3 name `KICK       `, its first cluster, its size;
- the **FAT** says, for each cluster, which cluster comes next (`0x0FFFFFF8` and up: the end).

The boot ROM's reader is about 100 lines. It reads the file's clusters **straight into the DDR3**, where Kickstart
will run, so nothing gets copied twice.

## 5. The Kickstart image and the Amiga's checksum

```c
struct kick_header {          // the image's first 32 bytes (sw/include/mirage2000.h)
    uint32_t magic;           // "KICK"
    uint32_t version;         // major << 16 | minor
    uint32_t load_addr;       // 0x1F80_0000
    uint32_t entry;           // where to jump
    uint32_t size;            // bytes, header included
    uint32_t checksum;        // see below
    uint32_t reserved[2];
};
```

The header comes from `sw/kickstart/start.S`. The **linker** fills in the load address, the entry point and the size
(`__kick_size = __kick_end - __kick_start` in `kick.ld`), so they can never disagree with the program.

The checksum is **the one every Amiga Kickstart ROM has used since 1985**: add up all the 32-bit words of the image,
and whenever the sum overflows, add the carry back in at the bottom (an "end-around carry", or one's-complement sum).
A good image sums to exactly `0xFFFFFFFF`. To make it do that, `sw/tools/mkkick.py` sums the image with the checksum
word at 0, getting S, and stores **NOT S**: S + NOT S = 0xFFFFFFFF, with no overflow and so no carry. The boot ROM
just adds everything up and compares. One flipped bit anywhere changes the sum (`make test-boot` flips one).

The boot ROM also refuses an image that makes no sense: the wrong magic, a size of zero or over 8 MB, an entry point
outside the image, or a load address over its own first megabyte. An erased flash (all `0xFF`) is reported as
"empty (erased)".

## 6. Handing over

```c
__asm__ volatile ("fence.i" ::: "memory");
((void (*)(uint32_t))h->entry)(source);      // a0 = BOOT_FROM_SD or BOOT_FROM_FLASH
```

The image arrived as **data**: the CPU wrote it with store instructions. A CPU with an instruction cache could still
hold old instructions for those addresses. `fence.i` tells it to forget them. (Our model's cache only covers the AHB
side, but the real A25 has a 32 KB instruction cache: the rule is there for the board.)

Kickstart's `start.S` is simpler than the boot ROM's. The boot ROM had to copy `.data` from ROM to RAM; Kickstart was
loaded whole into RAM, so its `.data` is already in place, and only `.bss` gets cleared. It keeps `a0` safe in `s0`
while it clears, and passes it to `kickstart_main(boot_source)`.

## 7. The test, and the bug it found

`make test-boot` runs eight boots, each a fresh machine with its own flash and card. The card images are made by the
Mirage 64's FAT32 code (`sim/common/fat32.cpp`), brought over unchanged.

| Case | Expected | |
|---|---|---|
| 1. flash only | Kickstart from the flash; the DDR3 holds the image byte for byte | ✔ |
| 2. a card with a KICK file (a "0.99" variant) | the card wins, the flash isn't even asked | ✔ |
| 3. the same with 1 KB clusters and another file first | a different FAT32 layout, same result | ✔ |
| 4. a card without KICK | "no KICK file on it", then the flash | ✔ |
| 5. a card with one bit flipped in KICK | "checksum WRONG", then the flash | ✔ |
| 6. a blank card | "no partition table", then the flash | ✔ |
| 7. a damaged flash, no card, then a card goes in | "No Kickstart found", then Kickstart from the card | ✔ (after a fix) |
| 8. an erased flash, no card | "empty (erased)", waiting | ✔ |

**Case 7 found a real bug.** The boot ROM printed its "insert a card" message, *then* read the card-detect switch and
waited for it to change. The test inserted the card as soon as it saw the message, while the end of the message was
still going out of the serial port. The boot ROM then read "a card is in", waited for that to change, and waited
forever. A person pushing a card in while the message scrolls would hit the same thing. The fix: remember what the
switch said **when the boot ROM looked at the card**, and wait for a change from *that*. A card that arrived in the
meantime counts at once.

Also new in `make test-bus`: the test plays the **SPI device itself** on the SD pins. It checks mode 0 (SCK resting
low, MOSI carrying `0xA5` bit by bit, MISO's `0x3C` arriving in DATA), a period of exactly 2 x (DIVIDER + 1) clocks,
and the card-detect bit.

## 8. The lab bench

- **A flash chip** (`sim/common/spi_flash.h`): lab equipment on the flash pins, like the serial adapter. It answers
  JEDEC ID, READ and FAST READ from `build/flash.bin`, which `sw/tools/mkflash.py` makes: erased up to 8 MB, then
  Kickstart.
- **The SD card** (`sd_card.cpp`) and **FAT32** (`fat32.cpp`), from the Mirage 64.
- **`mkcard`** (`sim/tools/mkcard.cpp`): `mkcard IMAGE MB NAME=FILE ...` makes a card image. `make run-card` boots
  the lab bench from a card that holds Kickstart as `KICK`.
- The debugger knows **Kickstart's labels** too (from `build/sw/kickstart.elf`), so the CPU panel names functions in
  the DDR3 as well as in the boot ROM.
- **Shrinking a 1080p picture.** Since Phase 0b the picture is bigger than the monitor panel, and drawing it smaller
  by picking every other pixel skipped whole 1-pixel lines (the grid half vanished). Now, when the scale isn't a
  whole number, the lab bench does what a monitor's scaler does: it averages k x k blocks into a smaller copy, then
  lets the GPU smooth the rest. A trap on the way: SDL2's `SDL_SetTextureScaleMode()` confused its own OpenGL
  renderer about which texture was in use, and every label drawn before the picture came out garbled. The fix:
  choose the smoothing once, when the texture is created.

## 9. The numbers

- The boot ROM: **4,073 of 16,384 bytes** (the SD card, FAT32, the flash, the checks, the messages).
- Kickstart 0.1: **1,496 bytes**.
- From reset to Kickstart's prompt, booting from the flash: **47 ms** of machine time. Phase 1's program took 27 ms;
  the difference is the boot ROM reading the flash (each byte is 8 SCK pulses plus two bus transfers).
- `make bench`: **11.5 MHz** simulated, 4.7 pictures a second. The CPU model now runs **16.5 million instructions a
  second**: Kickstart runs from the DDR3, where the model needs no bus transfer per instruction, so it gets through
  more instructions in each clock. More CPU work per clock means fewer clocks a second.
- `make test`: **all five suites PASS** (isa 99/99, bus, video, serial, boot).

## Try it

```sh
make run          # boots Kickstart from the flash (the serial terminal shows the boot ROM's report)
make run-card     # the same with an SD card holding KICK: Kickstart from the card
make test-boot    # the eight boots
less build/sw/boot.lst build/sw/kickstart.lst   # the two programs, C and assembly side by side
```

## What's next

Phase 3: **the display chip, first version**, so Kickstart gets a screen and text console of its own. That's when
the boot ROM gets its **boot screen** too (the Amiga's "insert disk" hand), not just words on the serial terminal.
