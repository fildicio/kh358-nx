# pic_quads: the whole picture pass as GPU-rasterised quads -- design (step 1)

Lever `pic_quads = off|on|ab` (default off). Goal: the onescreen pass ("the picture", today a compute
shader whose per-texel walk costs 10-22 ms on hardware, sd-1215-run63.log's `pic: the GPU's own time
for the picture`) is drawn like a normal game when **every** shape of the frame maps to quads: the
ground (3D/backdrop) first, then one textured quad per shape in the walk's priority, fixed-function
blending where the walk blends, and a cheap brightness step. A frame that carries anything the quad
path cannot express keeps today's compute pass **whole** (the reason is logged). Ground truth is
`port/gfx/onescreen.h` (`ko_pixel_at`, lines 209-388) -- every mapping below cites it.

## 0. What differs from pic_raster (the deleted 13 Dec attempt, restored here as machinery)

pic_raster (commit 6faccccf, still in this tree: `picquad.vert/frag.glsl`, `onescreen_raster.h`,
`pic_raster_test.sh`) only moved the **lean** tiles (0-1 plain shapes, no keys, no effects -- already
the cheap ~50-64% of tiles) to quads, kept the walk/rest/image tiles on compute dispatches drawn
*over* the quads, and was never switched on on hardware. The money is in the **rest/walk/image
(lower-screen) tiles** (pic_fast.h: "the picture's costliest tiles", 4-6 ms of the picture in the
generated shader). pic_quads:

* decides **per frame**: every shape class (a)/(b) -> the whole picture is quads and **no compute
  dispatch runs**; anything else -> the whole frame is today's path, reason logged;
* covers the full walk's flag set: colour keys, shrinking (box-filter taps), repeat, round,
  see-through, weight/fade, dim, KOF_3D, KOF_IMAGE HD images, KOF_LOWER, mirrors;
* adds the **image layer** (premultiplied quads over the walk result) and the **brightness rule**
  (folded per fragment, or one final full-screen compute pass);
* keeps the reuse: the ground quad, the records discipline (list backwards = "replace or discard,
  later records standing"), the vertex/fragment plumbing, AT_QUAD_BASE, the ab-gate pattern and
  `khdays_pic_fast_ab_says` all come from pic_raster's step 1.

## 1. The two laws the mapping rests on

1. **The break law** (onescreen.h:370): at most one non-image shape shows a texel -- the first in list
   order whose source texel is *shown*. Drawing the list **backwards** with replace-writes and
   discard-where-hidden makes the last replace standing the walk's winner (pic_raster's rule).
2. **The ground law** (onescreen.h:204, 332, 338, 358): every blend inside the walk mixes against
   `under`/`x3d` -- **the ground** (3D where its word shows it, else the backdrop), *never* against
   another shape's result (the break makes that impossible). So fixed-function blending against the
   framebuffer is only correct (i) for pure replaces and (ii) for the image layer, whose reference IS
   the walk result below it. Where the walk mixes against the ground (see-through, weight/fade, hidden
   taps, ko_over3d's X), the fragment recomputes the mix against a ground read (KO_X3D/KO_BACKDROP,
   the same descriptors the compute shaders imageLoad) and **replaces**: a SRC_ALPHA blend would mix
   against the wrong reference wherever a lower-priority shape already wrote (the test's overlapping
   cases prove this class). Fixed-function blend is used exactly once: the image layer's
   premultiplied over (SRC_ONE / DST_INV_SRC_ALPHA, separate alpha factors keeping dst alpha).

## 2. Classification: every shape feature of ko_pixel_at

| feature (onescreen.h) | class | quad mapping |
|---|---|---|
| dst rect, src rect, scale (:242) | (a) | one quad per shape index; UV = src + dst-local / scale; point sampling (ko_taps is 1 when scale >= 1) |
| KOF_LOWER (:299) | (a) | fragment picks lower2d vs upper2d in source_at; sets the brightness `from` |
| KOF_MIRROR_X/Y (:289-296) | (a) | UV flip (`fx = w - fx`, tap axes negated) |
| KOF_REPEAT_X/Y (:280-288) | (a) | in-fragment `mod` with floor, period `lx = (x2-x1)/sx` (the quirk: NOT the source width); the quad's rect extends over the repeated strip (the walk's reach test :230) |
| KOF_FORCE (:316) | (a) | no alpha test |
| colour keys (:317-321) | (a) | fragment discard on `ko_bgr555(got) == KO_KEY_AT(i,k)` |
| KOF_DIM (:353, :237, :258) | (a) | fragment colour x opacity toward black (replace write; the walk mixes vs **black**, so no blend state) |
| KOF_ROUND (:272-278) | (a) | fragment SDF discard outside the quarter circle |
| KOF_IMAGE (:244-267) | (a) | quad sampling the HD image (KO_IMAGE/nx_texel, the hd buffer) at fx+src; premultiplied contribution (see 3.) |
| ko_over3d `K + F x X` (:323-325) | (b) | fragment reads the x3d word (the 3D under the shape) and evaluates `ko_over3d`; theoretically SRC_ONE/DST_FACTOR blend vs a 3D-only framebuffer, in practice a fragment mix + replace (law 2) |
| KOF_SEE_THROUGH (:329-334) | (b) | fragment mixes the ground in at the shape's constant opacity (blend vs the fb would use the wrong reference on overlaps) |
| KOF_WEIGHT + KO_FADE x4 (:356-360, ko_weight :141) | (b) | fragment computes ko_weight from px,py and mixes vs the ground (replace) |
| shrinking, box filter (:161, :297-351) | (b) | fragment runs the same tap loop; hidden taps contribute `under` (the ground), `shown_count == 0` -> discard |
| KOF_3D + dim (:234-241) | (b) | a quad writing the ground itself (dimmed with KO_OPACITY), whole dst, replace; it "breaks" the walk, so as a replace in the reverse order it blocks later shapes exactly |
| brightness rule ko_rule (:168-185) | (a*) | **folded per fragment** when the frame has no image shapes (`from` is per shape / -1 for the ground, KOB_OWN included); with images: one final cheap full-screen compute pass (the image layer must composite over *unbrightened* pixels: ko_bright's integer divides do not commute with the mix) -- skipped when the rule+masters are identity. KOB_OWN + images -> fallback (the pass cannot know `from`) |
| **first shown wins** (:221-370) | (a) | draw list backwards, replace where shown, discard where not |
| KOF_NATIVE_FADE, one image per group (:245-255) | (a) | the group alpha folds into the quad's alpha (`mix(B, over(B), a)` with one shape = one layer at `a x alpha`) |
| KOF_NATIVE_FADE, a group of >1 images with alpha < 1 | (c) | per-draw blending cannot express `mix(B, over_chain(B), alpha)`; the frame falls back ("native fade"). Alpha 1 groups are plain over chains and stay (a) |
| over2d, 3D over all the 2D (x3d bits 25-30, :364-369) | (c) | per the task's classification the **frame** falls back ("over2d"). (The algebra itself is per-fragment expressible -- each winner's fragment can mix its result with x3d -- future work.) |
| animated pieces (piece walk, atlas windows; pic_fast.h rule (1)) | (c) | the frame falls back ("pieces"): the piece placement is its own walk the picture shaders add per tile |
| unnamed flag bits (0x2, 0x10, 0x20, 0x200, 0x1000) | (c) | unknown semantics ("when unsure, the proven shader draws it", pic_fast.h rule (3)); the frame falls back ("flags") |

The 2D layers upper2d/lower2d need no pass of their own: they are the shapes' *source* (already
composed 256x192xN images); a frame whose shapes tile the two screens is just one or two textured
quads per screen, sampled through source_at's floor+clamp (the smear lesson) and its text overlay.

## 3. The image layer

Images are not "first shown wins": every KOF_IMAGE shape accumulates regardless of the break
(:244-267), grouped by KOF_NATIVE_FADE runs, and the premultiplied chain composites over the whole
walk result at the end (:372-386) with **one rounding**. The quad path: after the walk quads, the
image shapes draw in reverse list order with premultiplied over (SRC_ONE / DST_INV_SRC_ALPHA), each
fragment outputting `alpha x colour` and `alpha` (dim and weight folded in, group alpha folded for
single-image groups and alpha-1 groups). The per-draw RGBA8 rounding is the only inexactness of the
whole path: tools/tests/pic_quads_test.c measures it against ko_pixel (expect <= 1 level a channel;
the REPORT states the measured bound and the fuzz's worst chain).

## 4. Frame qualification (whole frame or nothing)

`pic_quads` on and the shaders loaded, and:
* not a tutorial/movie scene (one->no_quads, pic_raster's guard);
* `params->over2d == 0` (reason "over2d");
* no pieces: `piece_count == 0` or none animated (reason "pieces");
* every shape's flags within the named set above (reason "flags");
* no multi-image native-fade group with alpha < 1 (reason "native fade");
* rule != KOB_OWN when the frame has image shapes (reason "own rule");
* shapes/keys readable, records fit (reasons "unreadable", "no memory").

Else the frame runs today's path byte-for-byte and the reason is counted (`pic_quads: ... fallbacks
by reason ...`). ab flips on `lever_turn & 1` every 300 frames (added to compose2d_deko3d.c's
++lever_turn gate -- the ab-lever lesson) and the 300-frame line names the window that JUST ran
(khdays_pic_fast_ab_says' inversion):

    pic_quads: <on|off> window, frames by quads X of Y, fallbacks by reason ..., picture GPU ms mean A (on) vs B (off)

## 5. Draw pipeline for a qualifying frame (into the picture the compute writes today)

1. ground quad (record 0, whole picture): x3d where bit 24 else backdrop (backdrop_at; animated
   no-piece frames: the flat word), brightness per 2. Coverage = no kept pixels (the GHOST lesson).
2. non-image shape quads, list backwards: fragment = ko_pixel_at's per-shape body (tap loop, keys,
   round, repeat, mirror, over3d, see-through, weight, dim, over2d mix), replace where shown.
3. image quads, list backwards: premultiplied over (blend state).
4. brightness compute pass (only when the frame has images and the rule is not identity):
   `out = ko_bright(out, master(px, rule))`, in place, one dispatch.
No lean/walk/rest dispatch runs; the picture's stamps bracket the same region as today, so the
`pic:` and `pic_quads:` lines measure comparable GPU time. Off is byte-for-byte today (the lever
only gates 2-4; pic_raster's own path is untouched and can be left where it is).

## 6. Expected cost

The qualifying gameplay windows' picture is 8-11 ms today (run63), of which the walk/rest/image
tiles carry most (pic_fast.h; the lean tiles are already cheap). A qualifying frame becomes: one
ground fill (1280x720) + ~50-200 small quads + image quads + optional brightness pass -- i.e. fill
and bandwidth, no per-texel shape walks: the 1-2 ms target. The cutscene windows (animated pieces)
fall back and stay at today's cost -- the log's `fallbacks by reason` says exactly which.

## 7. Estimate: what % of gameplay frames qualify (sd-1215-run63.log)

Ten `pic:` windows (300 pictures each) with their `pic_block` lines (tiles a picture):

| window (line) | animated/pieces | lower | image | verdict |
|---|---|---|---|---|
| 521 / 834 / 2831 / 4754 / 6065 | 822 / 1032 / 182 / 533 / 72 | 0-234 | 0-89 | fallback ("pieces") |
| 7556 | 0 | 213 | 0 | **quads** |
| 8420 | 0 | 59 | 105 | **quads** |
| 8804 / 9168 / 9519 | 0 | 90 | 131-136 | **quads** |

So 5 of 10 timed windows -- every field/HUD gameplay window (animated 0, pieces 0) -- should qualify
whole; the story/cutscene windows (animated pictures' pieces) fall back. Within the qualifying
windows the expensive lower-screen and image tiles (~150-350 of ~1033 tiles a picture) plus every
walk tile become quads; nothing in those windows' `pic_block` lines blocks (flag 0 throughout).
Residual unknowns the log cannot rule out: over2d frames and KOB_OWN rules inside a window (both
fall back per-frame, counted in the line).

## 8. Test (step 3) and sabotage

tools/tests/pic_quads_test.c compiles the shader's own math text (`port/switch/shaders/picquads_math.glsl`,
the pic_rest_host pattern) against onescreen.h's `ko_pixel` and fuzzes random shape sets: opaque,
keyed, see-through, dim, mirrored, repeat, round, shrinking, KOF_3D, over3d, weight/fade, images,
overlapping, over the 3D. Verdict per case: identical (replace-written cases) or within 1 level a
channel (the image layer's per-draw rounding; the measured bound is in REPORT.md). A
`-DPIC_QUADS_SABOTAGE` build (records forwards instead of backwards / the colour key ignored) must
make the test FAIL.

## 9. Risks (the 9-15 Dec hardware bug classes)

Wrong screen (KOF_LOWER/from taken from the same words), smear (source_at's floor+clamp kept),
images as nothing (image quads never hidden behind a dispatch guard; group alpha handled or the
frame falls back), ghost boxes (the ground quad covers the picture first), piece tiles (fall back,
pic_fast.h rule (1) kept), bit-exactness (shared code text + the fuzz), ab discipline (gate entry +
inverted label + grep-check test).
