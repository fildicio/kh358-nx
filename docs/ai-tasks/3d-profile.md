# 3D + picture pass profile (step 0: measured before any cut)

Source: `evidence/run-1211-baseline-460mhz.log` (543 windows x 300 frames, stock GPU 460 MHz,
gpu2d_partial off) and `evidence/run-1213-partial-on.log`, plus `evidence/settings.ini`.
Medians per window unless said otherwise. "ms/frame" is the GPU's own time per frame.
Budget at 30 fps: 33.3 ms/frame.

## Where the frame's GPU work goes (median per frame)

| Pass | ms | max ms | log line it comes from |
|---|---|---|---|
| 3D native total | 10.35 | 23.94 | `gpu3d: the GPU's own time: native ...` |
| — of that: draw calls ("draws") | 6.02 | — | same line |
| — of that: vertex pack ("pack", native − draws) | 4.21 | — | same line |
| — of that: compute (raster3d.comp HUD sequences) | 1.14 | 5.15 | same line + `raster3d.comp with the HUD's 3D sequences` |
| — of that: finish/readback | 0.20 | — | same line |
| skinning dispatch (skin*.comp, once a frame) | 0.56 | 0.75 | `gpu_skinning: N meshes, V vertices, GPU ... ms` |
| picture pass (onescreen.comp, 3x to 1280x720) | 10.80 | 23.35 | `pic: the GPU's own time for the picture ...` |
| tiles / upload / wait / back (3D prep overhead) | 1.78 / 0.64 / 0.71 / 0.08 | — | `gpu3d: tiles ...` |
| 2D compose (other lever, for the frame's total) | ~8.9 | — | `evidence/2d-ms-per-window.txt` (13 Dec) |

Total 3D + skinning + picture pass ≈ **21.7 ms/frame** of GPU work, alone over the 33.3 budget
before the 2D compose. The 2D lever (gpu2d_partial, merged) took 2D from 18.6 to ~8.9.
`overlap 27.99 ms` on the tiles line is the CPU's own work that ran *beside* the GPU draw —
not GPU cost, but it bounds how much the CPU can hide.

## Draw counts and what the 3D pass submits (median per frame)

| Counter | Median | Max | Meaning |
|---|---|---|---|
| polys | 3815 | 4865 | DS polygons submitted |
| native polys | 3818 | — | polys kept on the native (GPU) path |
| draws | 94 | 265 | native draw calls per frame |
| "two-pass drawn once" | ~0 of ~2800 | — | of the polys eligible for the draw-once path, how many got it (1879 of 1.52M over the whole log) |
| drew-twice reasons /frame | mod-alpha 0.8, replacement-not-opaque 68.1, DS-in-between-alpha 21.8, big/no-tex 0, cache-full 0 | | why a poly is still drawn twice (hd_3d_once) |
| slim polys /frame | HD 2777, DS 302; not slimmed: shadow 52.3 | | hd_3d_slim census |
| skinning | 23 meshes, ~3924 verts, 1 dispatch/frame | | gpu_skinning; gpu_skin_needed says 300/300 frames |
| raster3d.comp groups dispatched | 42.9% (busy windows) | | the cull already skips empty groups |
| HUD 3D sequences (reticles, reaction marks) | in 19/300 frames: 3.73 ms those frames | 14.10 | raster3d.comp extra when the HUD's 3D is up |
| pictures skipped by frame_skip | 32% of steps (32041/99900) | run 2 | `frameskip: ... skipped` lines |

## Picture pass (onescreen.comp) — what it re-does when nothing changed

`pic:` windows show the same work every shown picture regardless of change: per picture
~1032 tiles split into lean 530 / walk 210 / rest 292 buckets, "300 split, 0 unsplit
(off 0, no lean 0, no lists 0, animated 0..1)". There is **no counter that a picture with
identical input pixels was re-run** — nothing in the log distinguishes "the screen changed"
from "the screen is the same as last picture but the pass ran anyway". Counter
`gpu3d_trim_pic_same` (added behind gpu3d_trim) will count exactly that: shown pictures whose
input to the picture pass is byte-identical to the previous shown picture's (exact-equality
guard over the pass's input buffer). If it is often > 0, skipping the pass on identical input
is the cheapest safe cut (reuse the previous output; GHOST LESSON applies only to paths that
compose a *part* of an area — a whole-output reuse with an exact-equality guard cannot leave
stale pixels, and the guard makes it byte-identical by construction).

## Ranked candidate safe cuts (step 1; all behind gpu3d_trim, default off)

1. **Picture-pass skip on identical input** (exact-equality guard): up to 10.8 ms/frame in
   still windows (dialogue boxes, fades, "game: N ms without a wait" scenes) if the counter
   shows the input often repeats. Needs the counter first — measured, not guessed.
2. **3D reuse when its inputs are identical** (same guard over the submitted polys + state):
   the whole 10.35 + 0.56 ms when the 3D scene has not moved a single value. Again gated by a
   `gpu3d_trim_3d_same` counter. The danger: anything animating (texture scroll, matrix
   changes, fog) must invalidate — the guard compares *everything* the pass reads.
3. **Draw-call reduction**: 94 draws/frame median, 6.02 ms in draw cost. Merging draws needs
   identical pipeline state; risky without a build. Barrier/state-bind cuts are unmeasured —
   no counter for binds exists in the log; a `gpu3d_trim_bind` counter would be needed first.

Cut 3 is the least evidenced (no bind counter in the 11 Dec log), so it is last: no guessing.

## What the counters (behind gpu3d_trim) will add

- `gpu3d_trim_pic_same`: pictures whose input is byte-identical to the previous shown one.
- `gpu3d_trim_3d_same`: frames whose 3D inputs (submitted geometry + state) are unchanged.
- `gpu3d_trim_bind`: state binds per frame (pipeline/descriptor/matrix) — evidence for cut 3.

They log only (300-frame windows, labelled with the gpu3d_trim mode); nothing changes while
gpu3d_trim = off.

## Numbers to quote when judging the cut later

- Before (11 Dec): 3D native 10.35 ms, skinning 0.56 ms, picture pass 10.80 ms per frame.
- Success (PLAN.md): >= 2 ms saved per frame in ab windows, resolution unchanged.
- Read: `gpu3d: the GPU's own time`, `pic: the GPU's own time for the picture`, and the
  new `gpu3d_trim:` line, one line per 300-frame window.
