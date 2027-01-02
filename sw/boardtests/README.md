# Tests that need the real board

Small AROS programs for things the lab can't show (the CPU block's own quirks) or shows slowly. Build them with
`make boardtests` (the AROS tree has to be built), then, with `core-remote.kick` running on the board:

    sw/tools/boardshell.py "put:build/boardtests/irqpins:RAM:irqpins" "protect RAM:irqpins rwed" "RAM:irqpins"

- `irqpins`: does the CPU block's interrupt controller ever lose one of our lines? (0 of 20,000)
- `movecheck [n]`: random copies within the screen, every pixel compared with the same copy in memory (0 wrong)
- `beamtest [steps]`: how often the monitor's beam gets to a window that's still being moved
- `dragwatch`: how long a window move takes from the beam's signal, on its own (MoveLayer), as programs do it (MoveWindow:
  not before the next input event!) and with an empty event right after it (as Opaque does)
- `sizewatch [drawer] [steps] [map]`: how long after a new size a drawer window is drawn again, and how much of that is work.
  With `core-prof.kick` the profiler's report follows, and `map` names the libraries for `sw/tools/profile.py` (2027-01-01:
  137 ms a step, 120 of them work; 60 and 29 since Wanderer keeps the icons)
- `mixcheck [n]`: n random blended drawings (see-through pictures, smooth text, other byte orders) compared with AROS's
  formula, then the time of small to large ones: it says from which size on Bella is faster than the CPU (0 wrong)
- `sidecheck [seconds] [tasks] [seed]`: the CPU and Bella side by side. Several tasks draw at once and keep their own account of
  every pixel; it aims at the moments when one of them could touch what she's still working on (0 wrong). Tried with the
  driver sabotaged in five ways, each found within 8 seconds: the CPU not waiting for her (the machine goes down: a bitmap is
  freed under her hands), her not waiting for the CPU, cache lines shared with a neighbour, a program's picture overwritten
  too early, single pixels without a look whether she's busy
- `linecheck [drawings] [seed]`: random lines, circles and pixels in all drawing modes, with patterns, partly outside, compared
  with a model of its own; then what a line costs by its length (2027-01-01: 3,000 drawings, 0 wrong; 200 pixels 43 -> 6.2 us)
- `smallops [n]`: what small drawings cost in a bitmap, on the screen and in a window; each at another place, so mostly not
  in the CPU's cache. With a number: only that one, for 5 seconds (for `core-prof.kick`)
- `jobcost`: where a job for Bella spends its time, without AROS's driver: registers, cache commands, `fence`, and her own work
  by the width and number of rows, in ns and MB/s
- `fencecost`: what a `fence` or a cache command does to the rest of the CPU's data cache (2027-01-01: `fence`, `fence w,w` and
  `fence w,o` empty it; `fence r,r`, `fence o,o` and the commands for single lines don't)
- `stale`: which cache commands really get a changed line out of the CPU's cache (2027-01-01: "write back and forget",
  L1D_VA_WBINVAL, leaves 1 in 35 if the cache has other changed lines in the same sets; written back first, then forgotten: none
  of 64,000; only forgotten: none of 128,000)
- `barriercheck [rounds]`: has what the CPU wrote arrived when Bella starts? (20,000 copies each, twice: no barrier 199 and 145 wrong,
  a line of our own written back and read again: none.) `sidecheck` doesn't find a missing barrier, it's too rare there; it does find
  the one-step command (28 of 13,620 drawings)
- `fastsize [drawer] [rounds] [ms] [seed] [moves]`: pulls a drawer window's size gadget narrow and wide as fast as an impatient mouse,
  then looks for anything that wasn't drawn. Stops at the first fault and shows the window as it was and as it should be.
  (2027-01-01: a grey strip at the left in round 1, `fastsize Mirage2000:Prefs 10 15 9 14`: layers.library cleared the
  wrong end of a window's saved picture when the window reached past the screen's edge. Fixed: 23 rounds, nothing)
- `listcheck [changes] [seed]`: random changes to a Zune list; after each, the picture is compared with a complete redraw
  (2027-01-01: two old faults, e.g. `600 7`: scrolling up clears the first line of the row below)
- `forget NAME...`: takes a library out of Exec's list, so that the next program loads it again (`assign LIBS: RAM:L SYS:Libs
  SYS:Devs/Drivers SYS:Classes` first). Only for a program of its own: Wanderer with a mixture of both stops the machine
