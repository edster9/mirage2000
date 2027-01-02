# The Mirage 2000 blog — how the posts are written

**The series**: "How I Used Claude to Build the Amiga That Never Was" (settled 2026-12-12). The sequel to the Mirage 64's
"How I Used Claude to Build a Retro 64K Computer", and written by the same rules: see the Mirage 64's
[`blog/STYLE.md`](https://github.com/edster9/mirage64/blob/main/blog/STYLE.md). In short:

- **A true story**, first person (the project's owner), building the Mirage 2000 WITH Claude: the collaboration is
  the heart of it. Real quotes from the owner's messages (dictated: quote the idea, cleaned of speech-to-text
  typos), no invented dialogue, nothing Claude did that isn't visible in the sources.
- **Only true facts**: from the git history, ROADMAP.md, the lessons, the code and the owner's messages. Times are
  local (Pacific). If not sure, leave it out.
- Warm, curious, honest about what went wrong. Short paragraphs, plain words, technical terms explained the first
  time. No hype words, no emoji. **The author is named** (Ed Sahakian, edster9; contact ed.sahakian@gmail.com: the
  author's choice, 2026-12-12, to be known for this work); **no one else's personal details**.
- **Shape**: front matter (title, series, date, chapter, phases, summary, cover), an italic teaser, 1,200-2,000
  words in 3-6 `##` sections, `## Next time`. 2-6 pictures with an italic caption each, in `blog/images/`
  named `NN-short-name.png`; 0-3 short code snippets from the real files; a link to the matching lesson(s).
- Every working day adds a post.

## The story it tells (decided 2026-12-11)

**What if the Amiga had kept going?** The Amiga 1000 (1985: a 68000, the custom chips Agnus, Denise and Paula,
preemptive multitasking) became the Amiga 500 (1987), then ECS (1990) and AGA (1992: 256 colors from 16.8 million,
the Amiga 1200 and 4000), and the CD32 console (1993). AAA (begun 1988; Mary: 8 voices of 16-bit sound) was shelved
in 1993 with no working chips; its planned successor Hombre (a PA-RISC CPU and 3D, for a computer, a "CD64" console
and a 3D card) existed only on paper. Commodore began liquidation on 29 April 1994. The Mirage 2000 is the Amiga that
would have come after them, **the Amiga of the year 2000**: the same soul (custom chips working beside the CPU: a
copper, a blitter, sound by DMA; an OS of libraries with a Workbench; multitasking; games that own the machine), grown
the way the industry grew by 2000 (a RISC CPU, a 3D GPU, wide screens, 64 voices). **Not a compatible Amiga**: old
ROMs and games won't run; "the better Amiga, in the spirit of its OS".

The prologue opens with that history. The day-by-day story stays true: this framing was written down on 11 December
(day 2), so a chapter never claims we said it earlier than we did. Historical facts need a source like any other
fact: the prologue's come from Wikipedia's articles on the Amiga, the Amiga 1000, 500 and 1200, AGA, AAA, Hombre,
the music tracker, Ultimate Soundtracker and OctaMED, and reports of Commodore's bankruptcy (heise, OSnews).

**A family of what-ifs.** The Mirage 64 asks the same question of the Commodore 64 (its sibling series). The user's
idea (2026-12-11): more machines will follow, each a popular computer that stopped at some point, and what it could
have become.

## The chapters

| # | File | Day | What | Title |
|---|---|---|---|---|
| 0 | `00-prologue.md` | the history | the Amiga from 1985 to 1994, AAA and Hombre, the what-if | What if the Amiga had kept going? |
| 1 | `01-day-1-what-we-are-dealing-with.md` | Thu 10 Dec 2026, evening | the inventory, the CPU, the boot, console vs PC | Before the first line of code |
| 2 | `02-day-2-hello.md` | Fri 11 Dec 2026, morning | memory, display, the CPU's stand-in, the OS, sound; Phases 0, 1, 1b | Wide screens, an old OS, and a CPU that isn't there |
| 3 | `03-day-2-part-2-a-screen-of-its-own.md` | Fri 11 Dec 2026, afternoon (the day reopened) | 1080p, the boot, the chips' names, Iris v1, the memory, the AROS study begun (it has a 32-bit RISC-V port) | A screen of its own |
| 4 | `04-day-3-a-real-computer.md` | Sat 12 Dec 2026, early morning to noon | the AE350 map, interrupts, the pointer; AROS boots, DOS and a shell; going public; PR #2706 and the #2320 detective work; Iris's driver, the SD card (and the CPU-model bug), Ida's keyboard and mouse (and the tablet) | A real computer |
| 5 | `05-day-4-the-workbench.md` | Sun 13 Dec 2026, morning | between the days: flagship programs (Zune, RayStorm), m68kemu, Workbench colours, GPU cores; PR #2706 merged; the whole Workbench built and on a card; the black screen and its hunt (the theme is true-colour only); a click too quick; Day 5 = Mira + SDRAM | The Workbench |
| 6 | `06-day-5-ready-for-the-board.md` | Mon 14 Dec 2026, morning | Mira and 32 MB of chip RAM (the plug, MEMF_CHIP), the Workbench in 16 and 32 bits (the theme back), board prep (the wrapper, Gowin's builds, the findings), timing closure (86 -> 148.7 MHz), the pause for the hardware | Ready for the board |
| 7 | `07-board-day.md` | Tue 29 Dec 2026, evening | the Tang Console: the USB port's two faces, 1080p and the unread warning, the SDRAM's clock shift, the CPU without a clock, the DDR3's timings, the boot ROM's first words | The hardware has arrived |
| 8 | `08-board-day-2-the-workbench-for-real.md` | Wed 30 Dec 2026 | AROS from the SD card; caches off, the timer's rate; the A25's fcsr fault; the mouse's USB host; measuring, the 256 KB cache, dragging the screen, the SD card, Iris from main memory, the wheel; screenshots out of the board | The Workbench, for real |
| 9 | `09-board-day-3-the-blitter-and-a-cube.md` | Wed 30 Dec 2026, evening, and Thu 31 Dec | four wires to the SD card, windows dragged whole, MirageMark, Bella (100 -> 282), tearing, the static and HDMI's clock, the weekly AROS sync and the `fence` (282 -> 130 -> 272), OpenGL in software, MirageMark3D, the CPU's road to memory | A blitter, a cube and a lot of static |
| 10 | `10-board-day-4-side-by-side.md` | Fri 1 Jan 2027 | Bella version 2: blending, side by side with the CPU (the test that found no sabotage), MirageMarkZune; drawers keep their icons, the grey bar (layers.library); lines by the CPU; small jobs: the `fence` empties the cache, the unreliable cache command, Forbid/Permit (282 -> 428) | Side by side |
