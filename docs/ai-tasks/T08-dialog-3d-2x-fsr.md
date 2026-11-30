# T08 — Dialogs sharper than the 1x latch: 2x dialog 3D, optionally EASU-grown

Optional; after T02, and mainly worth it once T07.1's KH2-model dialogs make 1x 3D
unacceptable. Background: the HD close-up dialog measured ~176 ms GPU (raster fallback
204 ms) — the `hd_3d_keep = off` latch saves 30 fps by dropping dialog 3D to 1x. HANDOFF
item 5's open idea is the middle ground: "lower 3D resolution with FSR upscale".

## Do

1. A dialog-scale lever (today `hd_3d_keep` is on/off only): e.g. `hd_3d_keep_scale`
   (1..hd_scale) or the keep path honoring a 2x intermediate. Small change in the same
   settings block (`profile_switch.c`) + the keep branch (`hd_3d_keep`'s latch site).
2. **Probe before polishing**: measure ONE dialog close-up at 2x in present.log. The 3x
   raster fallback was 204 ms; 2x should land at roughly 1/2–1/3 of it. If it still blows
   the 33.4 ms budget, stop here — the 1x latch is final, with the number written down.
3. If 2x holds 30 fps: try EASU growing the 2x dialog picture (`upscale = fsr`, the
   `present_deko3d.cpp:977` path) to buy sharpness back — judged by eye on a close-up,
   same rule as the roadmap §3: one run, look at the face, read present.log.

## Acceptance

Either a close-up dialog at 2x (+ EASU if it helps) inside 33.4 ms, logged with its scene
and frame — or "1x latch is final, 2x measures X ms" in HANDOFF.

## Also in item 5 (this task's home)

Visual checks on hardware of `hd_zcull`, `hd_3d_early`, `hd_3d_slim` (missing edges,
holes, flicker) — none reported so far; T02.6 is the first pass, this task owns the rest if
anything shows.
