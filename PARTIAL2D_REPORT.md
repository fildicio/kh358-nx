# PARTIAL2D report — cutting the field's 2D compose (18.6 ms at 2x) without lowering resolution

One lever: `gpu2d_partial = off|on|ab` (`switch_sys.h`, `profile_switch.c`).
Default **off = byte-for-byte today's behaviour** (verified: with the lever off the new code
paths only ever *add* to the census, never change a dispatch; `partial2d_test`'s whole compose
is the same function the off path models). Branch `lever-2d-partial`, 5 commits:
`10208de1` (step 0), `61016db8` (step 1 + the lever), `98036c5f` (step 2 + the test),
`cc7b6a67` (step 3), `023dd4ca` (step 5).

## Step 0 — the before-numbers (what really blocks reuse / the partial)

Evidence run 11 Dec (GPU 460 MHz, `evidence/2d-lines.log`, `evidence/settings.ini`), 300-compose
census windows:

- **Engine A** (first failed reuse test): `reused whole 2, at a still picture 20, new shape 7,
  HD pictures 265, BG pages 6` — 88% of composes recompute because "HD pictures" changed: with
  `hd_2d_precise = on` an element's `fills`/HD layout really changed. That is the animated KH2
  HUD (HP gauge, portrait, party pictures) refilling every frame.
- **Engine B** (the DS lower screen): composes whole ~250–285 of 300, although one-screen mode
  (`screens=one`) shows only HUD pieces of it.
- **The partial path is cheap when it runs**: `gpu2d_dirty times, engine A: dots full 4.19 ms
  x122, dots part 0.58 ms x173, pixels full 1.85 ms x122, pixels part 0.10 ms x173`. Yet in the
  field the run is `gpu2d_dirty ab: on, 0..7 partial composes ... of ~300`.
- The new step-0 lines (`gpu2d census all: ...` every failed test by combination, and
  `gpu2d_dirty refused: quads present ... bands ... rect over 60% ... empty rect ... lever off ...
  other`) show why: **quads present is the standing refusal**. With `hd_2d_quads = on` the
  over-picture quads are drawn into the out the compose keeps pixels in, so every compose with
  one present refused the bounded partial (`clean_soft`'s quads clause). Bands (the quads' atlas)
  and >60% rects were the other standing reasons, each now counted per 300.

Step 0 was committed alone (`10208de1`) so its numbers are the honest "before".

## The design

### Step 1 — the quads' rects join the dirty union (why the lever unblocks the partial)

A partial compose is only correct if every dot it *keeps* is already right. Quads change pixels
without changing any element, so the old rule ("no quads at all") was the safe one. The fix:
compute the **screen rectangles the quads cover — this frame's ∪ the compose before's — and put
them in the dirty union** alongside the changed elements' places. Now the dots a quad touches are
composed (never kept), so the quads may be on and the partial still produces exactly the whole
compose's pixels.

- Rect grouping: one rect per run of touched **8-dot group** tiles inside each 8-row band — tight
  on both axes, matches the dispatch's own granularity (`part` origin is in 8-dot groups).
- Quad rects are rounded **out** (floor x0/y0, ceil x1/y1, +1 dot of margin on the mark) so a
  sub-dot blend edge never sits on a kept dot.
- `quads_prev` (the compose before's rects) is saved at **every** `made[e]` update, lever on or
  not — a moved quad ghosts otherwise (a turn's first partial needs the old place). This also
  covers the known pre-existing `engine_same` gap (a same-count quad move is not caught there).
- The dots' params pages for rect dispatches carry `nx_flags = 0` (no per-dot keep inside a rect:
  a keep could keep a quad's old blend) and bit 27 clear (no 3D-only form in a rect).
- Fallback to the whole compose (never wrong, only slower): union area > 60% of the screen,
  > 64 runs (`PARTIAL2D_RECTS`), an element whose place is not a number, or empty rects.
- Each rect dispatches separately over its own 0x100-aligned params page with its `part` origin —
  the scroll strips' proven pattern. No barriers between rects (per-dot compose is idempotent,
  overlaps safe), one barrier between the dots and pixels steps as before.

### Step 2 — the KH2 HUD's animated pictures take their rectangle only (route choice)

The animated HUD was the 88% "HD pictures" recompose. **Route chosen: rectangle-only.** Each
in-place refill registers as a `fills` change (`hd_deko3d.c`'s `fill()` bumps `fills[id]` and
`hd.changes`), so the HUD's boxes enter the dirty union like any changed element's place, and the
compose rewrites just those rects. The rejected alternative — moving those pictures to the quads
layer — would change the visible picture (they are DS-compose elements the compose samples;
quads blend 50% over everything) and would touch shaders (forbidden). Rectangle-only touches no
shader and no visible pixel: partial output is bit-for-bit the whole output.

### Step 3 — engine B's one-screen window (one rect a piece)

In one-screen mode the composition shows only HUD pieces of engine B's image, so only their
**source rects** need composing — the dots outside keep theirs (stale is invisible there).

- **Attribution**: a *piece* = a `hud_group` group (polygons whose boxes touch: a number's
  digits, a gauge and its frame). Its rect = the bounding box of that group's polygons' boxes
  (`hud_x0..hud_y1`, DS dots), rounded **out** to 8-dot groups (`khdays_gpu2d_pieces_rects`).
  Rounded in would leave edge dots the picture shows stale. Boxes are pure rect math from
  `hud_pieces`' index/group arrays; ≥2 rects fall out of any multi-group HUD.
- The window comes from the frame's own package (`p->list3d`'s polygon boxes — the shapes place
  the pieces elsewhere but the source rects are where they *read*), so it is current at every
  submit. `lower_whole` (the menu card over the whole lower screen) and a package whose engine A
  is the lower screen compose the **whole screen** as before.
- **A window change forces the whole window's compose** (the dots a grown window brings in have
  no compose before) and ends any skip and scroll strip; without that a moved piece shows stale
  dots. `nx_flags = 0` on those pages too.
- "Whole" in window mode = the whole window (all piece rects); a scroll shift sits a windowed
  engine out entirely (it would move never-composed dots into view). The noel/plain specialised
  shaders are not used for window dispatches (they are full-grid; the big compose reads the
  rect's origin from `part`).

### Step 4 — every 8th compose is a TRUE whole

Inherent in the existing gate: `khdays_dirty2d_refresh_due` (REUSE_FULL_EVERY) keeps every 8th
compose a true whole — not kept dots, not a narrow rect — so a wrong keep self-heals within 8
composes (the window mode's "whole" is the whole window, the image's visible part). Proved by
`partial2d_test` case 7 over 17 frames.

### Step 5 — the `ab` turn's timed line

With `gpu2d_partial = ab` the lever alternates every 300 composes (`lever_turn` bit 0, the other
ab levers' turn). Each turn logs at the same boundary the ab levers turn at (so every number in
it came from one mode and on/off windows compare pair by pair):

```
gpu2d_partial ab: on, 12.34 ms 2D each, partial 412 of 600 composes, mean rect 18% of screen
```

`2D ms` is the GPU's own time per compose (the "GPU's own time" line's stamp measure);
`partial N of M` counts the engine composes that ran (M) and those that dispatched the lever's
bounded rects — the union's list or engine B's window, exactly the dispatch's own decision;
`mean rect %` is those rects' mean area share of the screen.

## Files changed

| File | What |
|---|---|
| `port/host/switch/gpu2d_dirty.{c,h}` | `khdays_gpu2d_dirty_rects` (union → per-band x-runs), `khdays_gpu2d_pieces_rects` (one rect a piece) |
| `port/host/switch/compose2d_deko3d.{c,h}` | `gpu2d_partial` state, `quads_prev`, AT_RECT params pages, the rect/window dispatches, force-whole rules, census + ab lines, `khdays_compose2d_nx_b_pieces` setter |
| `port/host/switch/onescreen_switch.c` | `b_pieces_window` feeds the HUD pieces' rects before each submit |
| `port/host/switch/include/switch_sys.h`, `profile_switch.c` | the `gpu2d_partial = off\|on\|ab` lever (default 0) |
| `port/host/switch/reuse_verdict.h` | step 0's verdict-only header for the sabotage builds |
| `tools/tests/partial2d_test.{c,sh}`, `gpu2d_dirty_test.{c,sh}`, `reuse_verdict_test.{c,sh}` | the host tests below |

**No shader (`.hlsl/.glsl/.vert/.frag/.comp`) was touched** — the rect dispatches bind the same
compose2d shaders as the whole one, only the grid and `part` origin change (the scroll strips'
pattern). No Switch build was run (host tests only, per the rules).

## Tests (host, all green)

- `tools/tests/partial2d_test.sh` — CPU model of the pipeline contract (dot values from the
  current desc, rect compose = rewrite rects + keep rest, quads blending 50% non-idempotently,
  the union fed cur+prev quads like compose2d does): animated HUD frames, quads over a changed
  element, moved quad, vanished quad, static quad + animated HUD, engine B pieces (every visible
  dot, non-8-aligned edges included), every-8th whole over 17 frames, window change → whole
  window. **Plain: PASS.** `-DPARTIAL2D_SABOTAGE` (drops the previous frame's quads' rects from
  the union): **FAILS** (moved-quad and vanished-quad cases) — the test catches the bug.
- `tools/tests/gpu2d_dirty_test.sh` — the rect/grouping math incl. quads-only, mosaic, >60%,
  NaN, piece cases. Plain **PASS**; `-DGPU2D_DIRTY_SABOTAGE` **FAILS** (20 cases).
- `tools/tests/reuse_verdict_test.sh` — step 0's per-test census. Plain **PASS**;
  the `-DSABOTAGE` build **FAILS** (the feedback's requirement).

## Expected 2D ms (and how to confirm)

From the evidence's own timings: engine A's full passes are `dots 4.19 + pixels 1.85 ≈ 6.0 ms`,
engine B's `3.91 + 0.60 ≈ 4.5 ms`; their partial passes are `0.58 + 0.10` and the rects measured
12–16% of screen in the scenes where the partial ran. With the lever on:

- Engine A's "HD pictures" frames (88% of composes) become bounded partials: the animated HUD's
  boxes are a few % of screen, so A's ~6 ms compose falls toward ~1–2 ms in those frames.
- Engine B's window composes cover the HUD pieces (well under half the screen in one-screen
  mode) instead of the whole screen: most of its ~4.5 ms goes in most frames.
- Every 8th compose and every >60%/fallback stays a true whole (~10 ms), capping the average.

Rough expectation: the 2D's ~18.6 ms median toward **~10–13 ms** (the quads' own draws, bands,
text and copies are untouched and stay). The honest number is the `ab` line on hardware: the
on/off windows are adjacent 300-frame turns of the same play. Compare `gpu2d_partial ab:` lines
pair by pair — the `2D ms` difference is the win, `partial N of M` says how often it applied.

## Risks

- **Kept-dot staleness** is the correctness core: mitigated by cur ∪ prev quads' rects, `nx_flags
  0` in every rect page, force-whole on a window change, scroll sat out in window mode, and the
  every-8th true whole as the self-heal. The tests model each of these; hardware A/B cannot prove
  pixels, so the `off` lever is the byte-for-byte escape hatch.
- **Same-count quad moves** are invisible to `engine_same` (pre-existing gap, not fixed here);
  the cur ∪ prev union covers them for the partial path regardless.
- **> 64 rect runs / > 60% / non-number boxes** fall back to the whole compose — safe, and
  counted (`refused` line) so a scene that never goes partial is visible in the log.
- **realloc'd piece arrays**: the setter copies the rects at submit entry; the arrays are read
  only inside `hud_pieces_for`'s lifetime (the same call pattern `place_hud` uses).
- **Untested on hardware**: no Switch build was run (rules); the dispatches reuse the scroll
  strips' exact params/origin pattern, but the `ab` run is the real validation.

## The log lines to read

- `gpu2d_partial ab: on|off, ... ms 2D each, partial N of M composes, mean rect % of screen` —
  the A/B result (step 5).
- `gpu2d_partial pieces: engine B window N composes (whole M, forced whole K), mean R rects,
  mean P% of screen` — step 3's census.
- `gpu2d_dirty refused: quads present .., bands .., rect over 60% .., empty rect .., lever off ..,
  other ..` — why a compose took no bounded partial (step 0).
- `gpu2d census all: ...` — every failed reuse test, per combination (step 0).
- `gpu2d: the GPU's own time ... ms each at Nx ...` — the 2D's GPU time, cross-check of the ab
  line's `2D ms`.
