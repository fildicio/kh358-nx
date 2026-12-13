# RASTER2D report — GPU-drawn quads/tiles for the full 2D redraw (`gpu2d_raster = off|on|ab`)

Task: evidence/PLAN.md. Rules: evidence/RULES.md. Design: docs/ai-tasks/2d-raster-design.md.

## Step 0 (done, 13 Dec) — measurement + design, committed alone

- docs/ai-tasks/2d-raster-design.md: what the compute compose does per pixel today
  (compose.h:833 kd_compose, :1078 kd_element_texel; the five walks merged at :1330),
  the DS features per element kind (frame.h:53-70), what hd_2d_quads covers today
  (quad-safe 4.8-7.2 of 25.5-32.4 elements a frame; blocked: layer above, blend,
  window, brightness — evidence/run-1213-partial.log `gpu2d: quads:` lines), the
  raster design (priority = draw order, windows = stencil, blending = fragment rules),
  the expected cost (gpu2d med 11.01-16.23 ms when a compose runs, the compose's own
  GPU time 7.17-17.30 ms at Nx; target <= 7-8 ms full redraw), risks and the steps.
- No code in this commit (the "before" is on record).

## Step 1 (in progress) — the smallest slice behind `gpu2d_raster = ab`, PLAN2's correction applied

PLAN2 (evidence/PLAN2.md) corrected step 1: the replaced tiles (HD tile sheets) must be IN the
slice (`kd_hd`, not refused — on the user's card every UI layer's tiles are replaced), and a
census must show the coverage on the first hardware run even with `gpu2d_raster = off`.

### Part 1 — the corrected gate + the census counter (this commit; logging only, draws next)

- `port/host/switch/raster2d.h` / `raster2d.c` (NEW, in `port/switch/CMakeLists.txt:706`):
  `khdays_raster2d_layers` — the step-1 gate, now with **replaced tiles allowed** (the hd
  refusal is gone; `KHR2D_REF_HD` stays in the census at 0 as the proof). What refuses and is
  counted, per kept layer under its first failing test: elements/left-out parts, window, master
  brightness, blend effect (1st *or* 2nd target), mosaic, sprite at-or-above the layer's
  priority (sprite wins ties, quad_kind's order), non-text/other (engine A, forced blank, VRAM
  display, affine/bitmap layers); a layer under a failed one is counted under the topmost
  failure's reason (the chain: "everything above it rasterises too", DS top-to-bottom order:
  lower priority number above, ties the lower slot).
- `port/host/switch/compose2d_deko3d.c`: the gate is asked of **every engine's frame
  description** (right after `write_desc`, compose submit), **whatever `gpu2d_raster` is set
  to** — the gate is evaluated, the draws are not. The per-300-compose log line (PLAN2's exact
  shape), printed after the other 300-window censuses:
  `gpu2d_raster gate: frames N, layers taken L, refused by: elements E, window W, brightness M, blend B, mosaic Z, sprite-priority S, hd H (should be 0 now), other O`
  Accounting: the counts are **layers kept in the walk** under their first failing test, so
  `L + E + W + M + B + Z + S + H + O = the layers the engines showed` over N engine frames (A
  and B each). H must read 0 — a non-zero H means a replaced tile still refuses somewhere.
- `gpu2d_raster = off|on|ab` setting: `switch_sys.h` (field), `profile_switch.c` (default OFF
  = byte-for-byte today, ini text, `ab` → 2), and `gpu2d_raster == 2` added to the
  `++lever_turn` gate list in compose2d_deko3d.c (the AB LESSON — the turn must advance for
  this lever). The census line is the one always-on path (PLAN2: "default ON, cheap").
- The gate was smoke-tested on synthetic frames (12 verdicts: plain, mosaic top/bottom with
  the chain, elements, window, brightness, 2nd-target blend, sprite ties at/below priority,
  non-text layer, engine A, empty slot) — all as designed. The bit-exact host test and the
  draws land in part 2.

To read on hardware: `gpu2d_raster gate:` in the log every 300 composes — with
`gpu2d_raster = off`! It shows how much of real play the step-1 slice would cover and which
category refuses the rest (expected on the user's card: hd 0 now; elements/window showing
what the next step must absorb). The settings.ini line (draws in part 2, safe to set now):
`gpu2d_raster = off` (or `ab` once part 2 lands).
