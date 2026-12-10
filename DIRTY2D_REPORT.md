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

## Risks
- Ghosts (moved/vanished elements): covered by the old+new union; -DGPU2D_DIRTY_SABOTAGE (old place dropped) FAILS the
  host test (4 failures), so a regression is caught before hardware.
- Pipelining: partial pixels build only on the same engine's own previous compose (fence at submit); one image per engine.
- Fill attribution/empties: partial only with hd_2d_precise on and no quads/bands in the image (clean); a changed picture
  with nothing visible yields an empty (zero-work) rect, verified.

## Tests
- tools/tests/gpu2d_dirty_test.sh: plain PASS (12 cases: one/two refills, 8-alignment, moved, vanished, new element,
  mosaic spread, NaN place, >60% fallback, under-60% partial, empty, zero-size); -DGPU2D_DIRTY_SABOTAGE FAILS, exit 1.

## Build
- docker devkitpro/devkita64, KHDAYS_FRAME_GEN=ON; shader dry-run `ninja -n | grep -c 'dksh:'` = 0 (no existing shader
  recompiled); tls-check: PASS, dksh-check: PASS (80 modules), bindings/diag checks PASS.

## A/B (settings.ini)
    gpu2d_split = on
    gpu2d_empty = on
    gpu2d_dirty = ab
- Each 300-compose window logs beside the gpu2d time: `gpu2d_dirty ab: on|off, N partial composes, mean rect P% of
  screen` (boot echoes `gpu2d_dirty=ab`); compare the on/off windows pair by pair.

DONE, commit a30385c1, build-switch/khdays.nro
