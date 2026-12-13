# gpu2d_partial HUD-bug — step 0 census (the honest "before", from evidence/ logs only)

Log: `evidence/run-1213-long.log` (13 Dec, GPU 460 MHz, `gpu2d_partial=ab`, `gpu2d_bgpart=off`).
Analysis only, no code changed. Numbers produced by hand (awk over the log's own lines); Qwen not used.

## The lever's own before/after (so the fix must not lose it)

| Metric (300-frame ab turns) | off (44 turns) | on (43 turns) |
|---|---|---|
| 2D ms each (mean of the `gpu2d_partial ab:` lines) | **15.37** | **7.77** |
| bounded-partial dispatches | 0 of 16819 composes | **6370 of 15883 (40%)** |
| mean rect area (per the ab line) | 0% | 1–50% of screen per window |

The lever is worth ~7.6 ms of 2D time per compose — the fix must keep every one of those
dispatches, not fall back more.

## Engine B's pieces window (where the mission panel lives)

`gpu2d_partial pieces:` — 36 windows, 6708 engine-B window composes:

- 5277 (79%) composed the **whole window**; 37 were forced whole by a window change;
  only ~1394 dispatched the piece rects.
- **Anomaly on record:** every single window line prints `mean 0.0 rects, mean 0% of screen`,
  although ~1394 composes did dispatch piece rects (1 rect a piece). The window census' means
  never accumulate (wrong denominator or integer division) — to verify in `compose2d_deko3d.c`
  when the code is read. Not the bug, but the log cannot currently say which/how many piece
  rects ran, which is exactly what a HUD-appears regression needs to see.

## Refusals (why a compose took no bounded partial)

`gpu2d_dirty refused: quads present 0, bands 0, rect over 60% 0..67, empty rect 0, lever off 0, other 0..7`
— in this run `quads present` never refused (the quads' rects joined the union as designed);
the standing reasons were `rect over 60%` (up to 67 per window) and `other` (up to 7).

## The bug (user's hardware shots, to be reproduced on the host)

- `evidence/shot-2237-correct-mission-panel.jpg`: mission panel top-left ("Learn about
  reconnaissance 0/1", MISSION GAUGE bar) over the 3D picture — what partial must keep.
- `evidence/shot-2348-mission-panel-missing.jpg`: panel gone entirely with the lever on.
- `evidence/shot-2146-panel-bg-without-content.jpg`: only the panel's dark background band
  (x 0–465, y 0–83) drawn, content missing; dark box bottom-left with dotted remnants (the
  INFORMATION text panel) — same bug (bgpart is off in this run).
- Shape of the failing case: a HUD element/quad/HD picture that **appears or disappears**
  (element count changes, quads' list index shifts) — the case `tools/tests/partial2d_test.c`
  does not cover. Suspects to check in code: `gpu_dirty_prepare`'s `use_rects` list and
  `clean_soft`'s quads clause (step 1), the fills attribution for animated HUD pictures
  (`made[e].fills_n != count`) (step 2), `quads_prev` matching when the list shifts.

## What "fixed" must look like

The host test's appear/disappear scenarios pass bit-for-bit vs the whole compose (failing test
committed first), the ~40% bounded-partial share and the 7.7 ms on-turn mean stay, and the
13 Dec log lines above are re-readable the same way after the fix.
