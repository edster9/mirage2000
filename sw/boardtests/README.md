# Tests that need the real board

Small AROS programs for things the lab can't show (the CPU block's own quirks) or shows slowly. Build them with
`make boardtests` (the AROS tree has to be built), then, with `core-remote.kick` running on the board:

    sw/tools/boardshell.py "put:build/boardtests/irqpins:RAM:irqpins" "protect RAM:irqpins rwed" "RAM:irqpins"

- `irqpins`: does the CPU block's interrupt controller ever lose one of our lines? (0 of 20,000)
- `movecheck [n]`: random copies within the screen, every pixel compared with the same copy in memory (0 wrong)
- `beamtest [steps]`: how often the monitor's beam gets to a window that's still being moved
- `dragwatch`: how long a window move takes from the beam's signal, on its own (MoveLayer), as programs do it (MoveWindow:
  not before the next input event!) and with an empty event right after it (as Opaque does)
