# frame_skip report (branch lever-frameskip)

## What it is
`settings.ini frame_skip = off|on|ab` (default **off**): a game step whose VBlank comes while the frame before is
still being drawn or presented steps **anyway**, and that step's picture is **dropped** -- merged into the next
capture, which shows that step's state too (the capture always reads the state as it is then). Game state, input
and sound are never skipped; only the picture is. `frame_skip_max = 2` (1-8) caps the drops: never more than N in
a row, so the screen always updates and the picture shown trails the game by at most N steps (the input lag the
cap bounds). `off` is byte-for-byte the old behaviour (only a late VBlank's picture merges, as ever).

## What blocked before (why busy Twilight Town plays in slow motion)
- The game steps **once per finished frame** (`.github/copilot-instructions.md`; HANDOFF 6bada494: "slow motion
  only comes from game-thread frames longer than 33 ms"). The field's step cadence is one step per 2 VBlanks =
  33.43 ms (29.92 fps); anything that stretches the game thread's frame past that drops steps/s = slow motion.
- The picture is part of that frame **on the game thread**: `khdays_events_update` (events.c) runs
  `khdays_display_vblank`'s capture/package fill (~11 ms) synchronously *before* the VBlank IRQ reaches the game
  (`wait_for_interrupt` -> `khdays_irq_deliver`). The picture's cost is therefore paid by every step -- even when
  the window cannot show it: in busy Twilight Town at 460 MHz the GPU frame is ~48-50 ms (2D 24-25 + 3D 27-29 +
  picture 11), so the previous frame is still being drawn when the next step is due, and the package the step
  paid for is dropped by the 3-slot mailbox anyway ("a package the window never got to is dropped").
- The old merge (`now < next_vblank + KHDAYS_CYCLES_PER_FRAME`, `timing_merged`) skips a *late* VBlank's picture
  but says nothing about the pipeline: an on-time step still paid its capture while the window was behind.

## The design
- `port/host/switch/frameskip.h` (new, pure C, header-only -- no shader, no build-list change):
  `khdays_frameskip_step(state, setting, turn, busy, late, max_run)` returns 1 to drop the picture and keeps the
  counts. Drop when `wants(setting, turn)` (on, or ab's turn bit 0 -- the house convention, a turn every 300
  frames) and (`busy` or `late`), **unless** the run already hit `max_run`. `off` (or ab's off turn) drops only
  when `late` -- exactly the old condition.
- `busy` = `khdays_host_frame_in_flight()` (window_switch.c): the game's newest published frame is not yet
  finished by the window. Each package carries its frame number (`package_seq_of`, written before the mailbox
  swap); the window answers with the number it finished (`frame_finished_seq`, at the compose's end and when a
  package is swallowed uncomposed behind an HD video). The mailbox's overwrite (a dropped package) never lies:
  finishing the newest taken one answers for all older.
- Wiring (events.c, `#ifdef KHDAYS_SWITCH`): the capture branch becomes `take = !khdays_frameskip_step(...)` --
  the decision sees `late` as `!take` did, so **off reproduces the old condition exactly**. Input (`khdays_input_frame`),
  IRQs, DMA, ARM7 and the clock advance every VBlank whatever the picture does; nothing reads a package after it
  is published (unchanged), and no half-updated package exists (a drop is simply no package).
- `frame_skip_max`: with `run >= max_run` the step captures **however busy** (even on a late VBlank), so the run
  of drops is at most N. Worst picture staleness = N drops + the pipeline's own one-frame lag.
- ab: `turn = (vblank_count / 300) & 1` (the game thread's own; compose2d's `lever_turn` is the window's), so the
  two ways alternate every 300 frames and each `frameskip:` line covers one turn.

## Tests (host, `tools/tests/frameskip_test.sh`; no game data, no GPU)
- `frameskip_test.c` PASSes: off = old behaviour for every busy/late combination (drop == late, counted);
  on drops busy steps and shows calm ones; late drops regardless; the cap for max_run 1/2/3 over 100 busy steps
  (`run` and `longest` never exceed it, the forced capture lands right); max_run 0 keeps every picture; the four
  counts.
- `-DFRAMESKIP_SABOTAGE` (the cap forgotten -- drops run dark while the window is behind) FAILs (901 failures,
  exit 1); the script requires plain PASS + sabotage FAIL.

## settings.ini
- `frame_skip = off|on|ab`, `frame_skip_max = 2` (default file gets both lines with comments; echoed in the
  `settings:` lines as `frame_skip=... frame_skip_max=N`).

## Log lines to read
- `frameskip: %u steps, %u shown, %u skipped, longest run %u` (every 300 VBlanks, only when the lever is set,
  right after the `game:` line): shown+skipped == steps; with the lever on in busy Twilight Town expect
  `skipped` around 2 of every 3 steps (the GPU frame ~50 ms vs the 33.4 ms step) and `longest run` == frame_skip_max.
  Compare the `game:` line's `rate` (1.0000 = real time) and `merged` against the off stretches of an `ab` run.
- `game: vblank ... rate %.4f`: the win is the rate holding 1.0000 in busy scenes (real game speed) while the
  shown picture runs at the GPU's own pace.

## settings.ini A/B
- A: `frame_skip = on`, `frame_skip_max = 2` (busy Twilight Town: game time at real speed, picture at GPU pace).
- B: `frame_skip = ab` (each `frameskip:` line then names one 300-frame turn's way; diff adjacent lines), or
  `off` to compare with the same spot before.

## Risks
- **Input lag**: the picture trails by at most `frame_skip_max` steps (2 by default ~ 67 ms) + the pipeline's own
  frame. Lower `frame_skip_max` to 1 to halve it; the screen still updates every other step.
- **Not a GPU fix**: the shown frame rate stays the GPU's (busy TT ~20 fps at 460); the lever buys *game speed*,
  not pictures. hd_hw_tex / dyn_res / pic_fast are the frame-rate levers.
- The cap can force a capture on a late VBlank (mid-stall): one extra capture in a burst the old merge merged --
  a few ms, and the screen gets a fresher picture.
- A window that never answers (stuck present) parks `busy` at 1: the cap still forces a capture every N+1 steps,
  so the screen keeps updating; the 100 ms idle flush is unchanged.
- ab's turns are 300 VBlanks (game time), not wall time: in slow motion a turn lasts longer on the wall.
