# gpu2d_dirty report (branch lever-dirty2d, on base-1209 e3244cab)

## Design
- `gpu2d_dirty = off|on|ab` (default off; `ab` = lever_turn bit 0, on in odd 300-frame turns, as gpu2d_empty).
- Fires only when engine_same's first failure is WHY_HD and every later test passes (`same_hd_only`): shape, BG/OBJ/HD
  pages, bands and the description the same, only the elements' pictures' fills different (hd_2d_precise's attribution
  trusted; pictures moved or hd_2d_precise off -> whole screen).
- Rect = union of every changed element's old AND new box (dirty2d.c's element_box, +-16 for mosaic layers), clamped to
  256x192, rounded out to the dispatch's 8-dot groups (= Compose2dParams.part origin units); over 60% of the screen ->
  whole compose. Routed as DIRTY2D_PART through khdays_dirty2d_step (keeps the every-8th true whole compose, the owed
  still-picture compose, the reuse/bands/idle guards) and the existing AT_DIRTY dispatch; NO shader changes.
- Outside the rect keeps the previous compose's pixels: same target nx.out[2], its fence waited before the overwrite
  (submit), so "the previous image is this engine's own last compose" holds.
- Files: port/host/switch/gpu2d_dirty.{c,h} (new, pure C), compose2d_deko3d.c (engine_same's HD fall-through, per-element
  fills snapshot in made[], gpu_dirty_prepare, step wiring, log), switch_sys.h + profile_switch.c (setting, "ab"->2, help).

## Hardware run 1 (log sd-1210-1807-dirty.log) - findings
- **The ab leaked.** Windows logged `gpu2d_dirty ab: off` still ran 161-227 partial composes (only the very first off
  window ran 0). Root cause: `gpu_rect_ok[e]`/`gpu_rect[e]` were written only in gpu_dirty_prepare (an on-window HD-only
  compose) and read unconditionally by the step's gpu_ok -- the off windows composed from a stale rectangle (a ghost
  risk too: a stale rect misses changes until the every-8th whole compose). The old log line could not show this: it
  counted every partial without the state the compose read.
- **No GPU gain at mean rect 23-27%.** 2D time stayed 17-23 ms per 300-compose window, the dots pass 5-7 ms flat.
  Ranked causes (DIRTY2D_ANALYSIS.md, the analyst's read of the same log):
  1. measurement masking: both engines compose in one submit under one timestamp pair and engine A (the 3D screen)
     composes full or whole3d in nearly every frame (census: "only its 3D" 76-104, "desc head" 133 per 300); engine
     B's 2-4 ms rect saving hides under A's 10-15 ms;
  2. whole3d: engine A's "partial" composes ran the FULL-SCREEN 3D-only dots pass (W/8 x H/8 groups) and then the
     rect's on top, and the pixels pass ran the full grid -- the lever saved literally nothing on the dominant engine
     (A kept 0% of its dots);
  3. fixed costs: 4-6 DkBarrier_Full per submit, the forced two-pass structure (~1-2 ms), and the copies/quads folded
     into the old "pixels" figure.
- Engine B's rect dispatches were already rect-only (dots and pixels); the leak aside, the "off" windows were not a
  clean full-compose baseline.

## Fixes (commit 47c80ca2)
- **Leak (fix 3):** the lever is re-read per compose (`gpu_ok` gates on `gpu2d_dirty_on()`) and `gpu_rect_ok[e] = 0`
  every compose (the rectangle is scoped to its own compose). Off windows do 0 partials again, no stale rect.
- **Truthful log:** `gpu2d_dirty ab: on|off, N partial composes (X with the lever on, Y with it off), mean rect P% of
  screen` -- Y is the leak detector and must stay 0.
- **Per-kind timing (fix 1):** each engine's dots and pixels pass gets its own DkCounter_Timestamp pair (reports 3-10
  past the frame's three, read back with them), accumulated per engine x pass x kind and logged per window:
  `gpu2d_dirty times, engine A|B: dots full/part/3d ms xN, ...; pixels full/part/3d ms xN` (part = rect compose, 3d =
  rect compose over a changed 3D layer). The next log shows exactly where the 2D ms go per engine and kind.
- **whole3d bounded (fix 2), `gpu2d_dirty3d = off|on` (default off, no ab):** the 3D-only dots pass covers the 3D
  layer's changed rectangle and the whole3d pixels pass the 2D and 3D rects' bounding box, not the full screen.
  The 3D rect = khdays_gpu2d_dirty_rect3d: the differing pixels' bounding box over the two layers (layer3d_made vs
  p->layer3d), a dot round it (the N-scale pixels sample the 3D at their dot's edge), rounded out to 8-dot groups;
  over 60% of the screen the passes run whole as before (the camera's move makes it near full: no gain there).
  Logged: `gpu2d_dirty3d: N composes bounded (M whole), mean 3D rect P% of screen`.
- **Barrier (fix 4), behind gpu2d_dirty:** the Full barrier after the dispatches is skipped when nothing later in the
  submit reads the passes' images -- no quads fix or draws (quads_any == 0), Nx (no 1x out->screens copy) and no
  census copy of pre this compose. The trailing Full+L2 barrier's flush for the fence is the only reader then. Kept:
  the dots->pixels barrier and every barrier the quads or copies need.

## Risks
- Ghosts (moved/vanished elements): covered by the old+new union; -DGPU2D_DIRTY_SABOTAGE (old place dropped, and now
  also the 3D rect rounded in) FAILS the host test (exit 1), so a regression is caught before hardware.
- Ghosts (3D rect): the +-1 dot spill covers the N-scale pixels' sampling of the 3D at dot edges; pixels pass the two
  rects' bounding box so no dot the 3D-only pass can mark is left out.
- Pipelining: partial pixels build only on the same engine's own previous compose (fence at submit); one image per engine.
- Fill attribution/empties: partial only with hd_2d_precise on and no quads/bands in the image (clean); a changed picture
  with nothing visible yields an empty (zero-work) rect, verified.

## Tests
- tools/tests/gpu2d_dirty_test.sh: plain PASS (20 cases: the 12 element ones plus 8 for the 3D rect - empty, one pixel,
  both corners, group edge, scattered, over-60% fallback, under-60% partial); -DGPU2D_DIRTY_SABOTAGE FAILS, exit 1.

## Build
- docker devkitpro/devkita64, KHDAYS_FRAME_GEN=ON; shader dry-run `ninja -n | grep -c 'dksh:'` = 0 (no existing shader
  recompiled); tls-check: PASS, dksh-check: PASS (80 modules), bindings/diag checks PASS.

## Next hardware test (settings.ini)
    gpu2d_split = on
    gpu2d_empty = on
    gpu2d_dirty = ab
    gpu2d_dirty3d = on
- Boot echoes `gpu2d_dirty=ab gpu2d_dirty3d=on`; each 300-compose window logs `gpu2d_dirty ab: ...`, the
  `gpu2d_dirty times, engine A|B` lines and `gpu2d_dirty3d: ...`.
- Compare on vs off windows pair by pair: the off windows' "with it off" count must be 0 and their whole-kind times are
  the full-compose baseline; the on windows' part/3d counts and times show what the rectangles saved per engine; the
  gpu2d_dirty3d line shows whether gameplay leaves a bounded 3D rect at all (camera moves may run it whole).

DONE, commit 47c80ca2, build-switch/khdays.nro
