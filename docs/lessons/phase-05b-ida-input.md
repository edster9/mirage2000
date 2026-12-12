# Lesson 5b — Ida: a keyboard and a mouse

*Day 3 of the Mirage 2000 (2026-12-12), evening. The last chip of the day: Ida, the I/O chip, gets its first job,
the keyboard and the mouse, and AROS gets drivers for both. Now you can type into AROS's window and move its
pointer: the machine has a screen, a disk, a keyboard and a mouse.*

![Typed on Ida's keyboard: a command in the window, run by the shell, which wrote a file to the SD card](img/phase-05b-typed.png)

## 1. Ida, version 1

Ida ("Input Devices Adapter") is the CIAs' successor: everything the machine hears from outside. Version 1
(`rtl/ida/ida.v`, 0xEF05_0000) takes the keyboard and the mouse, as **events on pins**, the boundary the Mirage 64
used for its keyboard:

- "a key went down or up": its **USB key code** (4 = A, 40 = Enter, 225 = left Shift ...);
- "the mouse moved" (dx, dy: -128 to 127) and its buttons.

Where the events come from isn't Ida's business. In the lab bench they come from your PC's keyboard and mouse
(SDL's key numbers *are* USB's). On the board they will come from USB host cores in the board wrapper
(nand2mario's `usb_hid_host`, already proven on the Mirage 64), one for each of the Tang Console's USB ports.

What Ida adds for the CPU:

| Register | What it holds |
|---|---|
| `KEY` | the oldest key event: its USB code, pressed or released, and the modifiers held when it **happened**. A queue of 16. Reading changes nothing; writing takes the event |
| `MODS` | the modifiers held now |
| `MOUSEX`, `MOUSEY` | two counters: the sums of every move, 16 bits, wrapping |
| `BUTTONS` | the buttons held now |
| `IRQEN`, `STATUS` | an interrupt: a key waiting, the mouse changed (the CPU's line 2) |

The mouse counters are the Amiga's idea (`JOY0DAT`): whoever reads them takes the difference since their last
read, so no move is ever lost, however late the read. A key held down repeats in the operating system
(`input.device`), as on the Amiga: Ida only reports what the keys did.

`make test-bus` checks Ida through its pins: events in order, the modifiers they carry, a full queue's OVERRUN,
the counters (a move left wraps below zero), and the interrupt line.

## 2. AROS's drivers

Two small drivers in our AROS fork (`hidd/idakbd`, `hidd/idamouse`), adapted from AROS's own drivers for the
Amiga's keyboard and mouse. The Amiga's mouse driver already worked like Ida: it reads `JOY0DAT` at every VBLANK
(50 times a second on a PAL Amiga) and reports the difference. Ours reads `MOUSEX`/`MOUSEY` the same way.

- Both run **100 times a second**, from exec's VBLANK interrupt (our kernel's tick).
- The keyboard driver turns USB codes into the **Amiga's raw key codes** with the table from AROS's USB keyboard
  class (Poseidon's, by Chris Hodges).
- **Caps Lock**: the Amiga's locks down (its key is "down" while the light is on), a USB one goes down and up at
  every press, so the driver toggles.

## 3. The lab bench: click to type

**Click the monitor picture**: your keyboard and mouse now belong to the Mirage 2000. The PC's pointer hides, and
every key and every move goes to Ida's pins. **F12** gives them back (so does switching to another window). It's
how a virtual machine's window works.

## 4. A queue that overflowed

The first test typed a whole line at once, and AROS got "echo typ" and nothing more: 8 characters, **16 key
events**, exactly Ida's queue. The lab bench put an event on the pins every 6.7 microseconds, and AROS looks 100
times a second: hundreds of events per look. A real USB keyboard reports at most once a millisecond (it's polled
every 1 to 10 ms), and people type far slower. The lab bench now paces events like a USB host: one a millisecond,
10 per look, well inside the queue.

## The numbers

- Ida: 165 lines of Verilog; the drivers: 191 and 175 lines of C.
- The Kickstart image: 995,396 bytes.
- `make test-aros` part 5: the prompt waits 1.43 s after reset; a line typed on Ida's keyboard runs, and the file
  it writes is on the card; a mouse move of (100, 60) moves the pointer by (200, 120) on the 1080p picture (x2).

## Try it

```sh
make run-aros         # then click the picture, and type: dir SYS:C, info, avail ... (F12 gives the keys back)
AROS_PART=5 make test-aros
```

## What's next

Phase 5 is done: the first big goal, **the Workbench and a window moved with the mouse**, now needs only software.
That's AROS's own desktop and its programs on the card, and Day 4's work.
