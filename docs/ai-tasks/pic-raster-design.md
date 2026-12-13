# PICTURE PASS as GPU quads (rasterised) -- lever `pic_raster = off|on|ab` -- step 0: measurement + design

Task: evidence/PLAN.md. The picture pass (onescreen_switch.c / onescreen_deko3d.c, shaders
onescreen*.comp.glsl, the walk in port/gfx/onescreen.h `ko_pixel`) costs ~11 ms/frame at hd_scale 3
(~1278x576): every output texel walks its tile's shape list. This document is step 0 only
(measurement + design, no code). All numbers are from `evidence/run-1213-latest.log` (13 Dec).

## 1. What the picture pass computes per texel today

Ground truth: `port/gfx/onescreen.h`, plain C included by the shaders (KO_STEPS). The output is one
picture of C x 192 DS dots x scale (1278x576 texels at scale 3; the log's tiles are 8x8 DS dots).

Per output texel, `ko_pixel_at` (port/gfx/onescreen.h:209-388):

1. Walk the shape list **in list order**; the **first** shape whose destination rectangle holds the
   texel (`:230`, repeat flags widen it) and whose source texel is *shown* gives the texel and the
   walk **breaks** (`:370`). Later shapes are never seen at that texel.
2. "Shown" (`:316-321`): the source alpha != 0 unless `KOF_FORCE`; a `KO_KEY_AT` colour (BGR555,
   `ko_bgr555` `:126`) makes it hidden. Hidden source texels of a taken shape average in `under` --
   the ground (`:337-339`); a shape with nothing shown is skipped (`:345`).
3. The ground `under` (`:204`): the 3D's colour where `KO_X3D`'s word bit 24 is set, else the
   frame's backdrop `KO_BACKDROP` -- read lazily (`KO_ENSURE_*` `:189-207`, hd_pic_fast's rule).
4. Per-shape effects, in this order: KOF_3D (`:234-241`, the ground itself (dimmed with `dim`),
   breaks), KOF_IMAGE (`:244-267`, see 3.), taps/box filter when shrinking (`:297-351`),
   KOF_ROUND (`:272-278`), repeat (`:280-288`), mirror (`:289-296`), KOF_DIM (`:353-355`),
   KOF_WEIGHT (`:356-360`), the over-3D blend `K + F x X` (`:323-325` `ko_over3d` `:115` when the
   shape is on the 3D's own screen), KOF_SEE_THROUGH (`:329-334`), then the over2d blend (x3d word
   bits 25-30, `:364-369`).
5. **Images are a layer of their own**: every KOF_IMAGE shape accumulates regardless of the break
   (`:244-267`), grouped by KOF_NATIVE_FADE (`:245-255`, group alpha applied at the group's end),
   and the accumulation composites **over the whole result** at the end (`:372-386`) -- premultiplied
   "over" in list order (earlier images sit on later ones), one rounding at the end.
6. Nothing shown anywhere: the ground (`:376-379`). Finally `ko_rule` (`:168-185`, `:387`): the
   master brightness of the screen the texel came from (KOB_*; `from` = the shape's KOF_LOWER, -1 for
   the ground; KOB_DEFAULT brightens the lower's only while it is dark).

The four shaders (all `port/switch/shaders/`, all include the same algebra):

| shader | per texel | notes |
|---|---|---|
| onescreen.comp.glsl (generated, main :129) | ko_pixel_at, all flags | the proven full walk; ~10 KB shared memory a group, barriers, spills |
| onescreen_lean.comp.glsl (main :437, ko_pixel_lean :409, ko_ground :403) | 0 or 1 plain shape, else ground | few registers; tile lists read at `lists + tile` |
| onescreen_walk.comp.glsl (main :631, ko_pixel_walk :462) | KO_WALK_FLAGS' shapes, any count | onescreen.h:457-608, line for line |
| onescreen_rest.comp.glsl (main :760, :514-636) | ko_pixel_at, all flags | pic_fast's slim full walk; "the picture's costliest tiles" |

Resources (onescreen_lean.comp.glsl:62-73): `color3d`/`attr3d` (r32ui, the 3D's colour/attr -- the
finish is inlined per read, finish3d.hlsli), `upper2d`/`lower2d` (rgba8, the composed 2D screens,
`source_at` :336 with the text overlay `text_over`), `backdrop_image`, `hud_color3d`/`hud_attr3d`,
`out_picture`. The CPU driver: port/host/switch/onescreen_deko3d.c -- `split_tiles` :626 classifies
every tile into buckets (lean = no shape or one shape with no flag but KOF_LOWER, no keys, not
shrunk, over2d 0 :657-663; walk = every listed shape in KO_WALK_FLAGS :665-670; rest split into the
generated sub-bucket and the slim's), `khdays_onescreen_nx_draw` :741 dispatches; the pic: line
:394-405, the pic_block/pic_flags histograms :380-393.

## 2. The measurement (evidence/run-1213-latest.log, 300-picture windows)

`pic: the GPU's own time for the picture ... ms each` (lines 2579-9651), buckets per picture:

| window (log line) | picture ms | lean | walk | rest | pic_block lower / image |
|---|---|---|---|---|---|
| 2579 | 9.29 | 654 | 165 | 213 | - |
| 4826 | 8.66 | 663 | 171 | 198 (slim 33) | - |
| 6483 | 11.38 | 537 | 293 | 203 | - |
| 8523 | 10.15 | 591 | 265 | 176 | 74 / 158 |
| 8957 | 10.94 | 600 | 217 | 214 | 129 / 199 |
| 9297 | 11.70 | 552 | 258 | 222 | 120 / 216 |
| 9651 | 12.01 | 528 | 284 | 221 | 109 / 211 |

So: picture 8.7-12 ms, ~1033 tiles a picture of which lean ~53-64%, walk ~16-28%, rest ~17-22%.
The rest tiles are blocked from the slim mostly by KOF_IMAGE and KOF_LOWER (pic_block: line) and are
"the picture's costliest tiles" (onescreen_rest.comp.glsl:3); PLAN-gpu-passes.md's measured basis
puts 4-6 ms of the picture in the generated shader over the rest tiles. The lean bucket is the
texel bulk but the cheapest walk; the win of rasterising it is modest -- step 1 is the machinery
slice, the money is walk+rest (steps after).

## 3. Every shape kind and flag -> a quad draw

KO_WORDS words a shape (onescreen.h:8-48). The quad mapping relies on one structural fact: for every
**non-image** shape the written colour is a pure function of (its source texel, the ground word at
the texel, its own words) -- never of another shape. Cross-shape interaction is only "first shown
wins" (reverse list order + replace writes + discard where hidden) and the image layer.

| kind / flag | semantics today | quad mapping |
|---|---|---|
| dst rect, src rect, scale | fx = (px-x1)/sx (onescreen.h:242) | one quad per shape; UV = src + dst-local/scale; point sampling (ko_taps is 1 when scale >= 1) |
| KOF_LOWER | source is the lower screen (:299) | vertex attribute -> sample lower2d vs upper2d |
| KOF_MIRROR_X/Y | fx = w - fx (:289-296) | UV flip |
| KOF_REPEAT_X/Y | fx mod lx, lx = dst/scale (:280-288) | in-fragment `mod` with floor; **quirk**: the period is lx in source dots, NOT the source width -- hardware REPEAT addressing only matches when lx == w, so the mod stays in the shader |
| KOF_FORCE | alpha 0 shown too (:316) | no alpha test |
| keys (KO_KEYS, KO_KEY_COUNT) | bgr555 match hides (:317-321) | fragment discard on match (0-2 keys typical) |
| KOF_WEIGHT (KO_OPACITY + KO_FADE x4) | mix vs **the ground**, not the framebuffer (:356-360, ko_weight :141) | fragment computes ko_weight from px,py and mixes vs the ground texture; **replace write** -- fixed-function alpha blend would blend against the wrong reference |
| KOF_DIM | colour x opacity toward black (:353) | fragment mix vs black |
| KOF_SEE_THROUGH | one colour mixed vs ground at an opacity (:329) | fragment test + mix vs ground texture |
| KOF_3D | the ground itself (dimmed), breaks (:234) | a quad writing the ground word's colour (dimmed): replace write; it blocks later shapes because earlier shapes draw last (below) |
| KOF_ROUND (KO_ROUND) | quarter-circle corner cutout in source dots (:272) | fragment SDF discard (dx*dx+dy*dy > r*r) |
| over3d (from_a, ko_over3d :115) | K + F x X over the 3D (:323) | fragment mix with the x3d word |
| over2d (x3d bits 25-30) | result mixed with the 3D over all 2D (:364) | fragment mix (frames with over2d stay compute in step 1) |
| ko_rule (:168) | final master brightness per screen | folded into every fragment (`from` = KOF_LOWER or -1) |
| **order: first shown wins** | break at :370 | draw shapes in **reverse list order**, replace writes, discard hidden: the earliest listed shape draws last and wins. (Step 1's lean tiles have at most one shape per texel; the order is moot there but this is the general rule.) |
| KOF_IMAGE + KOF_NATIVE_FADE (:244-267, :372-386) | accumulate over everything, group alpha, one end rounding | premultiplied "over" quads in reverse order into an fp accumulation, groups pre-composited; **RGBA8 per-draw rounding is not bit-exact** (the L2 lesson, worst 3/255) -> stays on compute for now |
| shrinking (ko_taps :161, box filter :297-351) | nx*ny source texels averaged, hidden taps count `under`, +0.5 rounding | not a plain quad (per-fragment tap loop is possible but exactness-risky) -> **fallback** |

**Fallback (the rule for everything not mapped): those tiles stay on today's compute pass for that
frame.** In step 1 exactly the lean bucket moves (0 or 1 plain shape: no flag but KOF_LOWER, no
keys, not shrunk -- split_tiles' own test, onescreen_deko3d.c:657-663); tiles with shrinking,
images, pieces (KHDAYS_PIC_BUCKET_PLACED), over2d frames, animated pictures' flags, or unreadable
lists keep today's shaders byte-for-byte.

## 4. Step 1's slice (the smallest that runs on hardware)

1. `pic_raster = off|on|ab` in switch_sys.h / profile_switch.c, **default OFF** (byte-for-byte today
   when off: the lean dispatch runs exactly as now). ab turns with `++lever_turn` bit 0 like
   pic_fast (compose2d_deko3d.c:4485-4508 gate list -- **added there**, the AB lesson) and its own
   window counters; the `pic_raster on|off: picture X ms, quads N, compute tiles M` line prints at
   the flip naming the window that JUST ran (khdays_pic_fast_ab_says' inversion).
2. When active and the bucketing ran: **the ground (3D image + backdrop + ko_rule) as one quad over
   the whole picture**, then **each lean tile's single shape as one quad** (ko_pixel_lean's algebra
   in the fragment: source_at + over3d + rule), then today's compute dispatches for walk / rest /
   generated tiles **after** them overwriting their tiles. New shaders only:
   port/switch/shaders/picquad.vert.glsl + picquad.frag.glsl, registered in
   port/switch/CMakeLists.txt's KHDAYS_GPU_SHADERS (the architect rebuilds shaders).
3. **Coverage = no kept pixels (GHOST lesson)**: the ground quad writes every texel of the picture
   before any compute tile runs, so even a wrong bucket leaves a fresh (wrong) texel, never a stale
   one; every texel is written every picture. Tutorial/movie scenes (p->situation.tutorial/.movie)
   keep today's behaviour (the file_cache guard's pattern).
4. Grep-check tools/tests/pic_raster_ab_check.sh (file_cache_ab_check.sh's pattern): the `== 2` in
   the ++lever_turn gate, the inverted label, the settings.ini parse, the tutorial/movie guard.
5. Log line per 300 pictures at the flip: `pic_raster on|off: picture X ms, quads N, compute tiles
   M` (label = the window that JUST ran). N = shapes drawn as quads, M = compute-dispatched tiles.

## 5. Expected cost (from section 2's numbers)

Step 1 removes the lean bucket's per-texel walk (~53-64% of the tiles) and the ground's per-texel
list read, and adds one ground quad's fill (1278x576 fragments) plus a few dozen shape quads. The
lean compute pass is already the cheapest one, so this slice is **the machinery + a modest win**:
expect picture 11-12 ms -> ~9-10 ms in the heaviest windows (the ab line will say exactly). The
target (<= 3-5 ms) comes when walk+rest follow: the rest tiles alone carry PLAN-gpu-passes.md's
4-6 ms and each becomes one quad instead of a full ko_pixel_at walk per texel. Risks to watch in
the numbers: fill waste on non-lean tiles (the ground quad covers them and compute overwrites --
if that costs >1 ms, the next slice adds the tile-coverage discard mask) and draw overhead if the
lean shapes are not deduplicated per shape (they must be: one quad per unique shape).

## 6. Risks (the 9-11 Dec hardware bug classes -- read PIC_REPORT.md, PIC2_REPORT.md, PICSLIM_REPORT.md)

- **Wrong screen** (PIC_REPORT.md:114-115: the tutorial panel on the wrong screen, text
  overlapping, mission details missing): the shape's KOF_LOWER selects the source screen and
  `from`/`a_upper` select the brightness and over3d path. The frag shader must take these from the
  same words; tutorial/movie scenes keep today's behaviour.
- **Smear** (PIC_REPORT.md:132: backdrop_at clamped -- panel artwork smeared over a whole tile):
  sampling must keep source_at's floor + clamp semantics (onescreen_lean.comp.glsl:336-345) exactly;
  a shape's UVs must never leave its source rect (the taps' clamp :311-312).
- **Images drawn as nothing** (onescreen_deko3d.c:612: "the slim drew image tiles as nothing (11
  Dec hardware)"): KOF_IMAGE tiles never enter the quad path in step 1 -- they stay compute, whole.
- **Missing HUD pieces / a flat-colour box where artwork belongs** (PICSLIM_REPORT.md:60: a piece
  window misclassified): tiles any piece can reach stay the generated shader's (the bucketing
  already guarantees this; the quads take only KHDAYS_PIC_BUCKET_LEAN tiles).
- **Dark ghost boxes / dotted remnants** (PICSLIM_REPORT.md:69, gpu2d_bgpart's class): see 4.3 --
  the ground quad covers the whole picture first; no path keeps pixels.
- **Bit-exactness** vs ko_pixel: the frag algebra must be the same integer/float steps in the same
  order (ko_mix's +0.5, ko_bright's integer divide, ko_over3d's clamp). Step 2's host test
  (onescreen.h's CPU walk vs the quad path's CPU model, every KOF kind taken, overlaps, mirror,
  repeat, fades; the -DPICRASTER_SABOTAGE build it must catch) proves it before this is trusted.
  PIC2_REPORT.md:83-84: wrong screen / images as nothing / smear are exactly what a host fuzz
  cannot exonerate -- hardware eyes on the first run.
- **AB lever discipline**: pic_raster == 2 in the ++lever_turn gate list, label after the flip,
  grep-check test (4.4). Settings textually conflict with parallel agents: keep additions small.
- deko3d quirks (the quads2d/gl2d campaigns' lessons): uniform pages 0x100-aligned
  (compose2d_deko3d.c:620-631), explicit barriers between compute dispatches and draws, Base
  uniforms over firstVertex semantics. New shaders only; the architect rebuilds shaders once per
  step. No resolution/scale change anywhere.

## 7. The pack pass's removal (PLAN ADDENDUM, architect 13 Dec) -- design only, NOT step 1

native3d_deko3d.c:1695-1705: after the native 3D's draws, `native3d_pack` / `pack_dyn` (compute)
reads the 6 render targets (colour RGBA8, first, fog, ids, alpha, R32F depth -- `formats[]` at
:111-114) and writes raster3d's two images (out_color, out_attr -- the r32ui words the picture
pass's KO_X3D/KO_SOURCE x3d reads and finish3d read). Hardware: 3.1-6.5 ms a frame (`gpu3d:
... native X (draws Y, pack Z)`). Can the picture-as-quads sample the native targets directly so
the pack disappears?

**Yes in principle -- as the quads' fragment algebra, not as "sampling" in the sampler sense.**
The pack is a per-texel pure function of the 6 targets' words (native3d_pack.hlsl): each fragment
of a picture quad could imageLoad the 6 native targets at its texel and evaluate the same algebra
(the frag already imageLoads color3d/attr3d; the pack's would replace those two reads with six
plus its per-fragment math, verbatim-extracted the way picquad.frag took the lean's). The two
packed words would then never be written for the picture's sake.

**What stops it being a pure win (the cost/risk):**
1. **finish3d still needs the words.** The two packed images are shared: finish3d reads them too.
   Killing the pack means either finish3d re-evaluates the same algebra from the 6 targets (its
   own cost moves, not disappears) or the native draws write the words themselves -- and the
   native draws are raster3d's existing shaders, which the rules forbid editing (new sources
   could replace them: a whole new native 3D shader family = the 6-target MRT layout and every
   draw's output rewritten, far beyond a picture-pass step).
2. **A slimmer 2-target output** (the ADDENDUM's alternative) is the same edit: the native draws
   would write the packed words as MRT outputs. R32UI colour targets are renderable on Tegra, but
   the words are *computed from* the 6 targets per pixel (fog mix, id merge, alpha, depth-first
   arbitration) -- that is the pack's algebra moved into every native draw's fragment shader.
3. **Per-fragment repetition**: overlapping shape quads each re-evaluate the pack at their pixels
   (today the walk reads x3d once a texel through the words; the quads would redo the 6-read +
   algebra per covering quad). Typical overlaps are small; the win is still the whole 3.1-6.5 ms.
4. **Exactness risk**: the words' bit packing (ids, alpha, fog, first-vs-depth arbitration) must
   be reproduced verbatim; any drift shows as wrong KO_X3D sides, keys or native-fade colours and
   the pack's own tests do not cover a second evaluator. The vanishing-box/host-fuzz harness would
   need a pack-model twin -- doable (same KO_* model trick) but a real step of its own.

**Recommendation**: a later step (its own lever), not step 1. The cheapest safe shape: keep the
pack but *only* for finish3d's sake is not possible (it writes one shared pair), so the real
option is "the picture quads re-evaluate the pack from the 6 targets AND finish3d gains its own
6-target read" -- measure first: if pack is at the 3.1 ms end and the picture is already at 3-5
ms, the sum still meets the budget and the pack removal is a separate ~6 ms prize with a
shader-family-sized blast radius. Step 1 keeps the packed words exactly as they are.

## 8. Reuse (the parallel lever-quads agent, ~/Desktop/khdays-port-quads/docs/ai-tasks/2d-raster-design.md)

Read for ideas only (do not edit its files): vertex-buffer quad lists (this repo's own QUAD_AT
pattern, compose2d_deko3d.c:606-612 + quads2d.vert.glsl/frag.glsl), draw ordering discipline, and
"draw into the same target the compute writes". This port's quad list is its own small one (one
shape words block already exists: the shapes buffer), and the fragment algebra comes from
onescreen_lean.comp.glsl, not from quads2d.frag.
