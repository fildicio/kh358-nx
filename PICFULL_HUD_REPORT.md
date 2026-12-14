# pic_full_fast: HUD images vanish in the ON windows (run49)

## Cause
No definite cause found. Compared resource by resource (source only, no hardware):
- Bindings: all storage buffers, 8 image descriptors, 2 text textures and the sampler are bound ONCE before the dispatches
  (onescreen_deko3d.c ~1196-1206). The li block (~1344-1350) rebinds only the uniform buffer (AT_PARAMS_LI, 0x800, 0x100
  bytes, 256-aligned, no overlap with 0x700/0x1000) and the shader. Same as the slim's and rest_full's dispatches.
- GLSL: onescreen_rest*.comp.glsl declares shapes(0), keys(1), hd(3) identically to onescreen.comp.glsl (lines 8-26 vs 7-26);
  `nx_texel` is byte-identical, `image_at` reads the same slots (image*4 +0/+1/+2, then first+y*w+x) as the generated
  (onescreen.comp.glsl ~17404-17438); image word 14, offsets words 1/2, group word 15, alpha word 19 the same.
- Params: AT_PARAMS_LI is a memcpy of AT_PARAMS (or the flat copy) with split_full += split_slim; list order
  [lean][walk][slim][li][full], full shifted by slim+li. All consistent (split_tiles, ~960-1100).
- Run49 ON windows: pic_block shows image 101-168 tiles in li (li 207-228 tiles, 1.1-1.6 ms), so the vanished items
  are exactly the KOF_IMAGE tiles the slim walk drew. Host math is bit-equal (fuzz), so the failure is something the host
  cannot model (driver/compiler on the slim's image loop, as on 11 Dec), not a missing binding.

## Fix (fallback)
li is restricted to KOF_LOWER-only tiles: `KHDAYS_PIC_LI_BITS` 0x10001 -> 0x1 (pic_fast.h). Tiles holding an image go back
to the generated shader (11 Dec ban stands). No shader changed.
Expected saving left: li was ~1.1-1.6 ms (139-228 tiles). Lower-only share is roughly the lower count over lower+image
(run49: lower 51-123 vs image 101-168), i.e. about a third to a half: ~0.4-0.7 ms of the 1.1-1.6 ms; exact split is not
logged (pic_block counts overlap). The next run's li count says it.

## Tests
- pic_full_fast_test.c: oracle now 0x26dcd (no image); asserts no KOF_IMAGE tile is ever li; sabotage build still caught.
- pic_full_fast_test.sh step (5): source-level binding audit (slim declarations subset of generated's, buffers 0/1/3 present,
  li block rebinds only uniforms/shader and binds AT_PARAMS_LI) for rest and rest_na; sabotage (hd moved to binding 4) caught;
  guard that LI_BITS stays 0x1.
- pic_rest_test.cpp: li coverage thresholds now lower-only (image walk still fuzzed).
- Note: pic_fast_test.sh prints FAIL lines from its own sabotage builds; its summary line is PASS (same before this change).

## Shader changes
None.

## Risks
- If KOF_LOWER-only tiles also fail on hardware (HUD in the lower screen), the ON window will show it: set pic_full_fast=off.
- Saving is smaller than the original lever's.

Commit: see git log (branch fix-picfull-hud).
