# tail2d profile (Step 0): where the 2D whole-compose spikes are

Measurement only (no code), from `evidence/run-1213-alllevers.log` (12259 lines, 15 x
300-frame census windows, `gpu2d_partial=ab` alternating on/off every 300 frames,
GPU 460 MHz, render scale unchanged). Log line numbers cited as L-nn.

## 1. Whole composes per 300 frames

The `gpu2d_partial ab:` line counts the engine composes that ran in the window and how
many took the bounded rects (partial); the rest went WHOLE (the spikes' source).
("composes" = per-engine composes, engine A + engine B, so up to ~600 per 300 frames.)

| L   | window | 2D ms/compose | partial of | whole |
|-----|--------|---------------|-----------|-------|
| 1021  | off |  7.67 |   0/498 | 498 |
| 5024  | on  |  9.11 |   0/303 | 303 |
| 7204  | off | 15.01 |   0/343 | 343 |
| 7865  | on  | 14.78 |   5/379 | 374 |
| 8459  | off | 24.29 |   0/435 | 435 |
| 9089  | on  | 11.60 | 197/446 | 249 |
| 9438  | off | 23.14 |   0/456 | 456 |
| 9947  | on  |  9.44 | 237/417 | 180 |
| 10438 | off | 19.31 |   0/434 | 434 |
| 10749 | on  | 10.93 | 267/445 | 178 |
| 11026 | off | 21.86 |   0/398 | 398 |
| 11307 | on  |  9.60 | 260/421 | 161 |
| 11620 | off | 22.26 |   0/425 | 425 |
| 11901 | on  |  9.75 | 254/446 | 192 |
| 12134 | off | 23.17 |   0/442 | 442 |

Steady state with the lever ON (the user's config, late windows): **161-249 whole
engine composes per 300 frames** (partial takes 180-267). Lever OFF (every compose
whole): 343-498. The early on-windows (303/374 whole) predate the bounded path ramping.

## 2. Split by WHY (the census reasons)

Per 15 windows (both engines), from the log's own census lines:

| census line (why a compose went whole) | total | per 300 frames |
|----------------------------------------|-------|----------------|
| `kept pixels' whole compose ... at a still picture` (L1026 ...) A 1062 + B 908 (kept-form A 1062) | 1970 | ~131 |
| `hd_2d_dirty ... whole because: head` (desc-head redraw: the mission/description panel) | 835 | ~28 |
| `hd_2d_dirty ... whole because: other` | 1336 | ~45 |
| `hd_2d_dirty ... whole because: tail / BG palette` | 8 | ~0.3 |
| `hd_2d_dirty ... whole because: shape / BG kind / place` | 0 | 0 |
| `gpu2d_dirty refused: rect over 60%` (bounded rect refused) | 9 | ~0.6 |
| `gpu2d_dirty refused: other` | 22 | ~1.5 |
| `gpu2d_dirty refused: quads/bands/empty/tiles/held/lever off` | 0 | 0 |
| `gpu2d_partial pieces: engine B window ... whole window` (5 on-windows, L9050 ...) | 963 (6 forced by a window change) | ~193 (of ~248 window composes) |
| every-8th true whole (interval): `hd_2d_reuse ... each 8th composes every dot` -- A 2908 + B 3380 composes, dots compared 1690/2371 | ~786 (Y/8) | ~52 |

Read: the big populations are (1) the **owed true-whole safety net** -- ~131 per 300
frames forced at a still picture (`idle`: the owed whole runs at once) plus the
every-8th interval (~52 per 300 frames), and (2) the **window/desc-head rebuilds**
(engine B's window whole ~193 per 300 frames, desc head ~28). The bounded rect is
rarely what refuses (9+22 whole log); it simply does not apply to those populations.

## 3. Their GPU ms

Whole compose = `dots full` + `pixels full` (`gpu2d_dirty times`), and the whole-only
windows' `ms 2D each` (lever OFF = every compose whole):

- active play: 19.31-24.29 ms per whole compose (windows L8459-L12134), 7.67-15.01 ms
  in the quiet early scenes.
- split (L12119): dots pass 8.46 ms + pixels pass 14.71 ms = 23.17 ms at 2x.
  L8420: 9.72 + 14.57 = 24.29. L9418: 8.88 + 14.26 = 23.14.
- per engine example (L9051): engine A full 5.18 + 9.03 = 14.21 ms x135.
- lever ON windows average 9.11-11.60 ms per compose (the partial/whole mix): the
  whole composes are the tail, not the mean.

## 4. How many of the frames above 33 ms they are

From the `gpu frame` tallies (17 x 300 frames; "the composes ran" vs "reuse2d skipped"):

- frames that ran a compose: 32-173 per 300 (mean ~108); their sum med in active play
  29.6-52.4 ms (L7161 51.5, L8375 52.4, L9329 50.7, L10122 49.3, L11045 52.2,
  L11554 49.9, L12051 43.9) and p95 75.9-133.6 ms.
- frames where reuse2d skipped the compose: sum med 16.2-32.1 ms, p95 35.3-88.9.
- so in active play **the majority of the compose frames are already above 33 ms**
  (their median is), and the whole frame tail (p95 80-134) lives almost entirely in
  the compose-ran group. The gpu2d share alone has p95 37-64 ms there (L7161 45.1,
  L8375 53.4, L9329 61.5, L11554 64.4): one whole 2D compose at 2x (23-24 ms), or two
  engine composes stacked in one frame, blows the 33.3 ms budget by itself.
- the skipped group's own p95 (35-89) is picture/3D scene cost, not the 2D compose;
  it is not what this task cuts.

## 5. The two candidate cuts -- which has numbers behind it

**(A) TIME-SLICE a whole compose into N bands over consecutive frames** (show the
previous complete image until the last band lands): addresses **every** whole compose
-- 161-249 per 300 frames in active play at 19-24 ms each -- and turns each spike into
N smaller ones (2 bands: ~12 ms each). This is where the numbers are: it covers the
owed-whole population (~131 + ~52), the window rebuilds (~193) and the desc-head
redraws (~28) alike.

**(B) `gpu2d_full_every = N`** (the safety-net interval, default 8): only moves the
every-8th interval whole (~52 per 300 frames, ~20-25% of the whole composes). The
idle force (whole at a still picture, ~131 per 300 frames) is a separate trigger and
does not move with N. Also weakens the wrong-keep bound: dirty2d.h says the true
whole "is what bounds a wrongly kept pixel" -- a bigger N keeps a wrongly kept pixel
longer. Trivial and safe at the default (byte-identical), worth having as a knob and
to A/B the interval on hardware, but it cannot be the fix.

Conclusion: **(A) has the numbers behind it** as the cut for the 30 fps tail; (B) is
implemented first anyway (trivial, safe, default 8), then (A) behind `gpu2d_slice`.
