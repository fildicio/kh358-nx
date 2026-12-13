# Plan: cutting the GPU frame without lowering the picture (written by the architect, 13 Dec 2026)

Goal: a GPU frame well under 33.3 ms at the stock 460 MHz clock, hd_scale 3 / hd_2d_scale 2 unchanged
(the user rejected hd_scale 2 + FSR on hardware: the HP-bar face goes blocky).

## What is measured (not guessed)
| Pass | Median | Notes | Source |
|---|---|---|---|
| 3D | 8.5 ms (p95 25) | raster, heavy scenes dominate the tail | run15/run21 `gpu frame` |
| Picture | 10.8-11.3 ms | ~1032 tiles: lean 530 / walk 210 / rest 292 | picture-pass-profile.md |
| 2D | 9.8 ms with gpu2d_partial on, 22 ms off | spikes 25-50 ms on whole composes | tail2d-profile.md |
| Sum | ~30 ms median | p95 38-66 ms | |
The same picture drew in **4.8 ms** when the slim rest shader took the piece-free rest tiles, against
9-11 ms on the generated walk shader (PIC_REPORT.md fix 3, recorded): **4-6 ms** of the picture pass
is the generated shader on the "rest" tiles. That is the one measured, large, shader-level saving.

## Options, in the order I would do them
1. **Widen the slim shader's coverage (pic_fast).** The saving is measured (4-6 ms). It is limited by
   correctness, not by code: KOF_LOWER / KOF_3D / unnamed-flag / KOF_IMAGE tiles, animated pictures and
   any tile a piece can reach stay on the generated shader (the 9-11 Dec ghost/missing-HUD bug classes).
   Method: one tile class per step, each behind `pic_fast = ab`, proven by a bit-for-bit host test
   against the generated walk (the compose.h CPU gate) and a hardware A/B. Needs shader work.
   Risk: medium (ghosts, missing HUD pieces). Gain: up to ~4-6 ms, every frame.
2. **Fix gpu2d_partial so it stays on.** Worth ~12 ms on every compose frame and it removes the 25-50 ms
   whole-compose spikes (the tail). Blocked right now: with it on, the mission gauge / INFORMATION text
   is not redrawn (agent "panel" is on it). Risk: low once the missing mark/rect is found. This is the
   biggest and cheapest item and goes first.
3. **2D as GPU quads** (docs/ai-tasks/L2-quads-campaign.md: the quads' measured 10.87 ms toward ~7).
   Partly built (hd_2d_quads on). Gain ~3 ms on the 2D, mostly when partial is not enough. Risk: medium.
4. **Merge the picture pass into the 3D/2D passes: NOT recommended.** The picture pass is where the HD tiles,
   the KH2 HUD shapes, keyed/faded pieces and the 3D meet; merging it means re-deriving all of that in
   other shaders at once, with every bug class above able to return, and the ghost bugs only show on the
   console. The gain (3-6 ms) is a guess; option 1 reaches a similar number with a measured basis.

## Order and gates
1. Finish 2 (gauge fix), deploy with partial on, read the log: expect the sum median to drop ~10 ms.
2. Then 1, one tile class at a time, each deployed as `ab` and kept only if the picture ms drops and no
   ghost/missing piece is reported. Stop when the sum median is <= 26 ms and p95 <= 36.
3. 3 only if 1+2 are not enough. 4 only if everything else fails and the profile names the pass.
Each step: lever off by default, ab with the label of the window that just ran, bit-for-bit host test with
a sabotage build, no shader rebuild unless the step declares a shader edit.

## Honest limits
- A stable 30 in the heaviest scenes may still need an occasional dynamic-resolution drop (dyn_res, 3D only).
- Twilight Town (world mod) adds 12-19 ms to the game thread (CPU census 13 Dec): out of scope here, parked.
