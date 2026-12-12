# BGPART (`gpu2d_bgpart`): a compose whose only change is the BG pages composes only its changed rects

Task: `evidence/TASK.md` (lever branch `lever-bgpages`). A new lever `gpu2d_bgpart = off | on | ab`
(default **off**, byte-for-byte today) makes a compose whose only change is the BG pages (the map or
the tiles' bytes; the shape, the pictures and every other page the same) compose only the changed BG
dots' **runs of 8-dot groups**, joined to `gpu2d_partial`'s dirty union behind the quads' rectangles,
instead of one big box or the whole screen. Every 8th true whole compose (REUSE_FULL_EVERY) stays and
repays wrong keeps as before. A step-0 census measures first, per 300 composes, how much of the BG
actually changes when its pages change.

## Step 2 first: the scroll shift is NOT the usual cause (and cannot be one here)

The task asked to check whether a scroll shift is the usual reason BG pages change, and if so to
propose a cheaper route. It is not, on both counts:

- **By construction:** the scroll registers live in the built description (KD_LAYERS's KDL_HOFS/VOFS).
  A BG-pages-only change keeps the description **byte-identical** (the trigger is
  `khdays_bgpart_verdict`: `fail_mask` exactly `WHY_BG_PAGES`, and `khdays_dirty2d_bg_runs` re-checks
  the description with `memcmp` and refuses otherwise). A scroll shift therefore can never enter this
  lever's path — it composes as before (whole, or `gpu2d_scroll`'s shifted strips where that lever
  takes it).
- **By measurement** (`evidence/run-1212.log`, 300-compose window, lines ~7270-7320):
  `gpu2d_scroll ab: off, 0 partial of 272 composes (engine A; scroll-only 0, map/char 136, both 0, other 136)`
  — scroll-only changes: **0**. The BG-page changes are map/char edits (136 composes' class).

No cheaper route is proposed or needed. (If scroll shifts had been the cause, the cheaper route is
already built: `gpu2d_scroll`'s shift-and-strips path, `SCROLL_REPORT.md`.)

## What the evidence says the gain can be (honest accounting)

The 12 Dec window's `gpu2d_dirty times, engine A: dots full 6.08 ms x142, dots part 0.28 ms x130,
pixels full 18.29 ms x142, pixels part 0.89 ms x130` and
`hd_2d_dirty: engine A composed in part in 130 of 272 composes, 2% of its dots each` show:

- The 130 BG-pages-only composes (`census all: ... BG pages only 130 ...`) **already compose in part**
  via `hd_2d_dirty`'s single rectangle (≈1.2 ms each, 2% of the dots). The 2D time is not spent there.
- The window's 20.5 ms/compose is the **142 whole composes** (111 `at a still picture` owed repays +
  30 `new shape` + 1 `HD pictures`) at ≈24 ms each — the every-8th true-whole repays this lever
  deliberately keeps. BGPART does not touch them.
- So on *this* scene the direct win is the **130 composes' rect tightening** (a single bounding box
  becomes tight runs: a scattered map edit currently composes everything between its corners) and
  only where the change is scattered. Where is that? The new step-0 census answers it on hardware:
  `gpu2d bgpart: ... changed ... 8-dot groups, the rect a mean ...% of the screen`. If the mean rect
  is already a few percent, the win is small; if it is tens of percent with few groups, the runs cut
  real GPU time (the pixels pass is proportional to the rect area).
- Engine B shows the same shape (`BG pages only 26`, part at 35% of its dots each) but engine B's
  one-screen window mode declines BGPART (below).
- Independent value: the route no longer depends on `hd_2d_dirty`'s finder (its `other` refusals made
  31 composes whole in the window) and the measurement itself (step 0) did not exist before.

## Files changed

| file | what |
|---|---|
| `port/host/switch/include/switch_sys.h` | `gpu2d_bgpart` setting field (`off\|on\|ab`) |
| `port/host/switch/profile_switch.c` | default 0, settings.ini template text, `ab`→2 parse, boot-line echo |
| `port/host/switch/reuse_verdict.h` | `khdays_bgpart_verdict` — the trigger as pure C (BG-pages-only, tutorial/movie decline) |
| `port/host/switch/dirty2d.h`, `dirty2d.c` | `khdays_dirty2d_bg_runs` — the changed BG dots as runs of 8-dot groups per band (the finder's text-layer walk, mosaic dilation, refusal codes); `BGPART2D_SABOTAGE` hook |
| `port/host/switch/compose2d_deko3d.c` | `bgpart_prepare` (runs into the union behind the quads' rects, 60% bound, step-0 census, snapshot keep when `hd_2d_dirty` is off, `made[].hd_entries` guard), the trigger wiring, `bg_ok` beside `gpu_ok`, the ab line `gpu2d_bgpart ab:`, `gpu2d_bgpart == 2` in the `++lever_turn` gate |
| `tools/tests/bgpart2d_test.c`, `.sh` | the host test and its grep checks |

## Design (short)

- **Trigger:** `khdays_bgpart_verdict(fail_mask, p->situation.tutorial, p->situation.movie)` — only
  `fail_mask == (1u << WHY_BG_PAGES)`; the tutorial and movie scenes always compose whole (06ce62f7's
  lesson); engine B's window mode (`b_win`) declines and stays as today.
- **Rects:** `khdays_dirty2d_bg_runs` walks the BG pages whose versions moved, follows each text
  layer's changed map entries and tile bytes to the screen through its scroll, and emits one rect per
  run of changed 8-dot groups per band (mosaic dilated 2 groups). Non-text layer over a changed byte,
  a display that is not the layers', or too many runs ⇒ refusal, the compose stays whole (always
  safe). The runs join `gpu2d_partial`'s `rect_list` behind the quads' rectangles (this frame's and
  the compose before's — the quads blend every compose, PARTIAL2D's rule), the union's own area kept
  under 60% of the screen.
- **Bookkeeping:** `bg_ok` mirrors `gpu_ok`'s gates (`clean`, no owed true whole, no scroll, no window
  force, no bands); `khdays_dirty2d_step` keeps its contract (a true whole every 8th repays).
- **Snapshot:** the compose-before's BG lives in `snap[e].bg`; `bgpart_prepare` keeps it itself when
  `hd_2d_dirty` is off (when on, `dirty_prepare` keeps it — copying first would empty its diff). A
  missing or stale baseline can only over-cover (the snapshot never regresses), never ghost.
- **ab:** `gpu2d_bgpart = ab` turns the lever on in odd 300-compose turns and off in even ones;
  `gpu2d_bgpart == 2` was added to the `++lever_turn` gate (the lesson from the `gpu2d_partial` run:
  without it value 2 never turns on) and the log label names the window that **just ran** (printed
  after the flip, `gpu2d_partial`'s idiom). The `leaked` count is the 18:07 leak detector and must
  stay 0.

## Tests (host only; the Switch target is never built here)

- `sh tools/tests/bgpart2d_test.sh` → **PASS** (plain passes, sabotage caught, the ab gate and the
  scenes' gate wired).
  - Plain build: 900 random trials (both engines; tile bytes, map entries, HD words, scattered bytes,
    several at once, mosaic; element/sprite changes decline; an affine layer refuses):
    `plain: 900 trials (160 changed the picture): 600 by runs (280 empty, 1.2% of the screen), 100 refused; 0 with a changed dot outside them`
    — **PASS**. Both frames are composed by the real compose (`compose_host.c`) and every changed dot
    must lie inside the runs (the partial compose's kept dots are then bit-for-bit the whole
    compose's).
  - Sabotage build (`-DBGPART2D_SABOTAGE`, `dirty2d.c`: the map entries' changes ignored):
    `48 with a changed dot outside them` — **FAIL**, exit 1, caught by the script as required.
  - Grep checks: `gpu2d_bgpart == 2` present in the `++lever_turn` gate, the `gpu2d_bgpart ab:` line
    present, the trigger passing `p->situation.tutorial`/`.movie`.
- Regression: `sh tools/tests/reuse_verdict_test.sh` PASS, `sh tools/tests/partial2d_test.sh` PASS,
  `tools/tests/dirty2d_test` PASS (`0 with a changed dot outside its rectangle`).

## Log lines to read on the next hardware run

```
settings: ... gpu2d_partial=on gpu2d_bgpart=ab          <- the boot echo of the new lever
gpu2d bgpart: 130 composes changed the BG pages alone of 300, 87 bounded (this turn), 4 with no dot
    changed; 51200 32-byte units and 320 8-dot groups, the rect a mean 12.4% of the screen;
    refused: shape 2 kind 0 other 1                      <- step 0's census, per 300 composes
gpu2d_bgpart ab: on, bounded 87 of 130 composes changed the BG pages alone, mean rect 12% of screen,
    leaked 0                                             <- one line per 300-frame window (ab: the label
                                                            names the window that ran; leaked must stay 0)
```

(Numbers above are the format, not predictions.)

## Enabling it

`evidence/settings.ini` / the SD card's `settings.ini`:

```
gpu2d_bgpart = ab     # or "on"; "off" (default) is byte-for-byte today
```

## Risks

- **Correctness net kept:** the every-8th true whole compose repays any wrong keep
  (`khdays_dirty2d_step`'s contract); a refusal or decline at any check keeps the whole compose.
- **Needs `clean`:** the part path runs only with `hd_2d_once` on and nothing drawn outside the
  union (as `gpu2d_partial`); with `hd_2d_once` off everything stays whole — slower, never wrong.
- **Budget:** over 64 rects minus the quads', or the union's area over 60% of the screen, or the
  pictures' count moved since the compose before (`made[].hd_entries`) ⇒ whole.
- **Leak detector:** `leaked` in the ab line must stay 0; a non-zero value would mean a bounded
  compose ran in an "off" window (the 18:07 lesson's failure mode).
- **Expected gain is scene-dependent** (see the accounting above): the lever tightens the 130
  BG-only composes' rects and keeps the route alive without `hd_2d_dirty`; it does not reduce the
  owed true-whole composes, which are the window's real cost.
