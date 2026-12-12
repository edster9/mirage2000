# Lesson 5a — AROS's first disk

*Day 3 of the Mirage 2000 (2026-12-12), late afternoon. AROS gets a driver for our SD card and boots from it: its
commands, libraries and our own Startup-Sequence come from a FAT32 card made on the PC. On the way, a bug that
had been hiding in our CPU model since the morning.*

![AROS booted from the SD card: the Startup-Sequence's hello, Version, Dir SYS: and Avail, then the prompt](img/phase-05a-aros-from-sd.png)

## 1. What a disk is, to AROS

Five pieces, from the card up:

| Piece | What it does | Ours? |
|---|---|---|
| a **device** (`sdspi.device`) | reads and writes 512-byte blocks: the trackdisk commands (`CMD_READ`, `CMD_WRITE`, `TD_GETGEOMETRY` ...) | **new today** |
| a **DOS node** for the whole card | "here is a disk", with no file system yet (`MakeDosNode`, `AddBootNode`) | the device makes it |
| **partition.library** | dosboot's scan reads the card's partition table and makes a node for each partition | AROS's |
| a **handler** (`fat-handler`) | turns a FAT32 partition into files and directories | AROS's |
| `AROS.boot` | a file naming the CPU (`riscv`): the volume is **bootable** | on the card |

The device, partition.library and fat-handler are in the Kickstart (990 KB now); everything else comes from the card.

## 2. sdspi.device

About 400 lines (`arch/riscv-mirage2000/devs/sdspi` in our AROS fork). It speaks to the card exactly as our boot ROM
does, in **SPI mode**, one byte at a time through the SD card's SPI controller (0xEF03_0000):

- start-up: 80 clocks to wake the card, `CMD0` (reset), `CMD8` (which voltage, and "I know SD 2.0"), `ACMD41`
  until the card says it's ready, `CMD58` (is it a high-capacity card, addressed in blocks?), then full speed
  (24.75 MHz);
- its size: `CMD9` returns the **CSD** register, with the card's capacity in it;
- `CMD17` reads one block, `CMD24` writes one.

Every transfer runs in the task that asked for it (the FAT handler's), one at a time (a semaphore).

## 3. The card

`make aros` builds it (`build/aros/card.img`, 64 MB): our `mkcard` makes a FAT32 card partitioned like a PC's, and
**mtools** (`mcopy`, `mmd`) copies in AROS's commands (`C:`, 132 of them), handlers (`L:`), 24 libraries (`Libs:`),
our own `S:Startup-Sequence` (`sw/aros/S`) and `AROS.boot`. (AROS's own Startup-Sequence sets up USB, the
Workbench and more that the card doesn't carry yet.) `make run-aros` and `make run-aros-shell` put the card in the
slot.

## 4. A byte that went missing

`Version`, `Dir` and `Avail` ran from the card at once. `Info` didn't: AROS's program loader said "Unknown
relocation type 185", and loading a library crashed the library loader. Neither has a relocation type 185: the
**bytes were wrong**.

The hunt, step by step:

1. **Checksums.** AROS has `Sha256Sum`. Three files read through AROS matched the PC's checksums; `locale.library`
   didn't. The card's copy (read back with mtools) was right, so the damage happened on the way in.
2. **Where.** AROS copied the file back onto the card, and the PC compared it with the original byte by byte. In
   block 50, one byte was **missing**; in block 93, one byte was **repeated**. Each block is its own SD read, so
   something lost or doubled a single byte now and then.
3. **When.** The same read with interrupts switched off (`Disable()`) gave the right checksum every time. So it
   happened only when an **interrupt** came in the middle of the byte loop.
4. **Why.** In our CPU model, an instruction that talks to our chips is *tried again* until its bus transfer is
   done, keeping the answers it has so far. But the model checked for interrupts at the start of **every try**.
   An interrupt between two tries threw the answers away, and after the interrupt the instruction ran again from
   the start. A **store to the SPI controller's DATA register went out twice**: the card sent one more byte, and
   one was lost.

A real CPU takes an interrupt **between** instructions, never inside one, and the real A25 does too. The fix is
one condition (`sim/common/rv32.cpp`): no interrupt while an instruction is part-way through its transfers. The bug
was there since interrupts arrived this morning. Kickstart 0.3, the boot ROM and the self-tests never hit it: it
took a long stream of device accesses with the timer ticking.

`make test-aros` now checks this on every run: when the card is made, the PC writes the SHA-256 of three files
(`build/aros/card.sha256`), and AROS, with interrupts running, has to compute the same.

## The numbers

- The Kickstart image: 990,580 bytes, with the device, partition.library and fat-handler.
- The card: 64 MB, 11.4 MB used. `Info` sees it as `SDSPI0P0:`, FAT32, the volume `Mirage2000`.
- The shell's prompt 0.39 s after reset, booted from the card.
- `make test-aros`: four parts (the self-tests, the serial shell, the screen, the card), PASS.

## Try it

```sh
make run-aros         # AROS boots from the card: its Startup-Sequence in the window on the screen
make run-aros-shell   # the same card, the shell on the serial terminal: type dir SYS:C, info, avail ...
AROS_PART=4 make test-aros    # just the card
```

## What's next

The other half of Phase 5: **input**. The window has a prompt and the card has commands, but nothing can type
into it yet: a keyboard and a mouse, through Ida's USB hosts. It came the same evening:
[Lesson 5b, Ida: a keyboard and a mouse](phase-05b-ida-input.md).
