# 2D raster design — GPU-drawn quads/tiles for a full 2D redraw (step 0: measurement + design)

Task: evidence/PLAN.md — rewrite the 2D compose as GPU-drawn quads/tiles (rasterised
triangles) so a FULL 2D redraw is cheap and no skip logic is needed. Lever:
`gpu2d_raster = off|on|ab` (default OFF, byte-for-byte today when off). This document is
step 0 only: logging/analysis, no code. All numbers are from `evidence/run-1213*.log`
(13 Dec runs) and the campaign docs.

## 1. Why (the decision, 13 Dec)

Every 2D bug this week came from skipping redraws (gpu2d_partial bounded composes,
HUD-probe compares, kept pixels): a missed change = a missing/ghost HUD piece. The full
compute compose costs ~22 ms (PLAN.md); partial cut it to ~9.8 ms but breaks the HUD.
Goal: a full 2D redraw EVERY frame in <= ~7-8 ms, by drawing it the way GPUs draw
sprites, so gpu2d_partial and the HUD skips can stay off for good.

## 2. What the compute compose does per pixel today

The ground truth is the CPU reference `port/gfx/compose.h`; `port/switch/shaders/compose2d*.comp.glsl`
is the GPU port of the same algebra, driven by `port/host/switch/compose2d_deko3d.c`.

Per **output dot**, the compose walks **every element** and keeps a colour chain:

- `kd_element_texel(e, x, row)` — port/gfx/compose.h:1078 — per element per dot:
  the KDF_SPLIT picture skip (:1081), the whole-DS-pixel bounds test (:1087),
  the KD_EMPTY_MAP precheck (:1092), the KD_SCREEN_ROW per-row element mask
  (gpu2d_screen_rows, :1098), then the sample itself: tile/map lookup, 16/256-colour
  palette, flips, wrap, mosaic (KDL_MOSAIC, :1590) and the extended-palette slot
  (KDL_EXT_SLOT_SHIFT, :1607).
- `kd_compose(color, spr, mask, alpha3d, fine3d)` — port/gfx/compose.h:833 — per dot:
  picks the topmost layers/sprites by DS priority (KDS_PRIO_SHIFT) and OAM order,
  then applies the windows (`kd_window_x` :663, `kd_window_y` :678 — per-row bitmaps),
  blending (`kd_blend` :687) and brightness (`kd_brighten` :698).
- The five element walks merged: gpu2d_split's fold, `KdFoldSlot` port/gfx/compose.h:1330
  (one chain per slot, bit-identical to each walk's). gpu2d_hoists does the walks' per-dot
  prelude once per dot (port/gfx/compose.h:1508-1554, the plan words + `g_fhere` bitmasks).
- The C side builds the descriptors (`write_desc`), dispatches the compute up to 4x
  (Nx scale), and the dispatches are sliced per rectangle/band for gpu2d_dirty /
  gpu2d_partial (compose2d_deko3d.c:1905, 2088-2263).

**The cost shape:** every output dot costs O(elements) even where the element does not
reach. The raster rewrite inverts this: each tile run / sprite is rasterised only over
its own pixels, so cost becomes O(pixels actually drawn × layers overlapped).

## 3. Which DS features each element type needs

Layer kinds (port/gfx/frame.h:53-70):

| kind | needs in a raster path |
|---|---|
| KDK_TEXT (1) | tile map + chars lookup in the fragment, 16-colour palettes, flips (16-bit entries in AFFINE_EXT), KDL_WRAP scroll wrap |
| KDK_AFFINE (2) | 2x2 8.8 matrix + ref point (`kd_affine` port/gfx/compose.h:383, `kd_affine_sub` :321), 256-colour, wrap, no flips |
| KDK_AFFINE_EXT (3) | as AFFINE + 16-bit map entries (flips, per-tile palettes) |
| KDK_BITMAP256 (4) / KDK_BITMAP_DIRECT (5) / KDK_LARGE_BITMAP (6) | one bitmap texture, no tile lookup; LARGE is windowed by the DS's large-bitmap bounds |
| KDK_3D (7) | stays the 3D layer input (the picture pass's), blended by its alpha as `kd_compose` does (:984) |

Common flags: KDL_256COLOURS (0x1000), extended palette slot (+1 in bits 13-15),
KDL_WRAP (0x10000), KDL_MOSAIC (0x20000). Sprites (KdSprite, port/gfx/compose.h:499):
per-sprite affine/rotscale, flips, 16/256-colour + extended palettes, priority
(KDS_PRIO_SHIFT), mode (KDS_MODE_SHIFT — semi-transparent OBJ). Windows, blending and
brightness are per-dot global effects (compose.h:660-700).

## 4. What hd_2d_quads already draws (and what blocks the rest)

hd_2d_quads (Fix 4, compose2d_deko3d.c:597-603 QUAD_AT list; submit ~:1335-1400;
shaders `quads2d.vert.glsl` / `quads2d.frag.glsl` / `quads2d_fix.comp.glsl`) draws the
"quad-safe" elements as quads the fragment reads the palette for, then
`quads2d_fix.comp` folds their blending into the compute compose's result.

Measured census (evidence/run-1213-partial.log, `gpu2d: quads:` lines):

- elements per frame 25.5-32.4; quad-safe 4.8-7.2 (direct 2.3-3.1, indexed 2.5-4.1);
- **not quad-safe:** layer above 6.3-10.4, sprite above 0.0-2.5, blend 9.2-12.9,
  window 0.0-0.9, brightness 0.0-0.8, sprite slot 0.0.
- `hd_2d_quads: 4.9 quads and 13.6 elements kept in the compose a frame` (415 frames);
  other runs 0.0-6.9 quads.

So today's quads path covers only the easy quarter of the elements; the blocked
categories are exactly what the raster path must make legal: **draw order instead of
"layer above"**, **fragment-shader blend rules instead of "blend"**, **window masks as
stencil/scissor instead of "window"**.

## 5. The raster design

Draw into the same 2D target the compute compose writes (the picture pass and the HD
scales stay untouched). One draw per **tile run** (a maximal horizontal run of tiles in
a map row) or per layer where the fragment does the map lookup — whichever measures
cheaper — and one instanced quad per OBJ sprite.

**Textures / buffers**

1. Per BG layer: the map as a texture (tile index, flips, palette per texel) + the chars
   as a texture; the fragment does map→char→palette (the "indexed" path quads2d.frag
   already proves). Alternatively bake per-tile-run quads with the chars sampled in the
   vertex path — decided by measurement in step 1+.
2. Sprites: chars texture + an OAM instance buffer (x, y, size, tile, flips, palette,
   priority, mode), one instanced quad each.
3. Palettes: 256-entry palette texture + extended slots (KDL_EXT_SLOT_SHIFT).

**Order, priority, windows, blending**

- **Priority = draw order** (painter's algorithm): DS order is priority bands 0-3 with
  BGs and OBJs interleaved by their registers/OAM order; draw in exactly that order with
  standard alpha blending and `discard` on texel alpha 0. No depth buffer needed; the
  order is already computed by `kd_compose`'s ordering algebra and must match it
  bit-for-bit (the host test in step 2 proves it).
- **Windows = stencil** (or scissor where the window is a plain rectangle): a tiny
  compute pass renders the four window masks once per frame from the registers with
  `kd_window_x`/`kd_window_y` semantics (compose.h:663-678, incl. KDW_WRAPS and the
  per-row y bitmaps); the layer/sprite draws stencil-test against the masks per the
  DS's WININ/WINOUT "layer enabled" bits. Mosaic: applied in the fragment (compose.h:473).
- **Blending/brightness = fragment rules**: semi-transparent OBJ, alpha blend and
  brightness (kd_blend :687, kd_brighten :698) done in the fragment shader with the
  compose's exact rounding. The L2 lesson (rgba8 per-draw rounding, worst 3/255 a
  channel) says do NOT rely on fixed-function per-draw quantisation; compute the blend
  in-shader from the same integer algebra.

**Passes per frame:** (1) window-mask compute (tiny), (2) texture uploads of changed
map/char/palette pages (the existing BG-pages-change census already tracks them), (3) the
ordered draws per layer/run/sprite. The hybrid (step 1) additionally lets the compute
compose draw the non-rasterised remainder and the raster draws on top **only where they
replace** the compose's output for those layers — no kept pixels anywhere (GHOST LESSON).

## 6. Expected cost (evidence)

GPU frame lines (evidence/run-1213.log, the composes that ran): `gpu2d med 11.01 / 16.23 /
11.52 ms` (p95 37-44), vs reuse2d-skipped frames `gpu2d med 0.14-10.53`. The compose's own
GPU time (`gpu2d: the GPU's own time ... at Nx`): **7.17-17.30 ms** (run-1213-partial.log),
of which the dots pass is 1.25-7.76 ms and the pixels pass the rest. The task/PLAN's
numbers: full compute compose ~22 ms, gpu2d_partial ~9.8 ms (median 8.9 ms per compose,
evidence/2d-ms-per-window.txt), L2's quads measured 10.87 ms in the heavy field with
target ~7 (docs/ai-tasks/L2-quads-campaign.md:10).

The raster path's cost is bounded by fill: a full 2D redraw writes each output pixel
once per visible layer (typical depth 2-4 at 2x-3x scale) instead of reading every
element per dot. Target: **<= 7-8 ms a full redraw** at the stock 460 MHz GPU (33.3 ms
frame; 2D budget from the 11 Dec baseline 18.6 ms). Step 1's log line gives the measured
ms and pixels drawn per window so the fill hypothesis is checked on hardware before
step 3+ invests in the blocked categories.

## 7. Risks

- **Bit-exactness** vs `compose.h`'s chain (ordering, rounding, sub-pixel algebra):
  mitigated by step 2's host test (scripted DS states → identical pixels) and the
  -DRASTER2D_SABOTAGE build it must catch.
- **GHOST LESSON**: any path that keeps pixels can leave dark ghost boxes (gpu2d_bgpart).
  The raster path is a full redraw by construction; the hybrid must replace exactly the
  rasterised layers' contribution and the vanishing/moving box scenario is part of the
  host test. Tutorial/movie scenes (p->situation.tutorial/.movie) keep today's behaviour.
- **Fill-rate spike** at Nx scales or large blended sprites: measure in step 1; fall back
  to per-tile-run draws (less overdraw) if the fragment map lookup is the cost.
- **deko3d quirks**: uniform pages must be 0x100-aligned (AT_BAND lesson,
  compose2d_deko3d.c:620-631), Base uniforms over firstVertex semantics, explicit
  barriers (L2 campaign fixes). New shaders only (RULES: no editing existing shaders);
  the architect rebuilds shaders ONCE per step.
- **Texture memory** for map+chars+palettes at HD: check docs/ai-tasks/ram-plan.md before
  sizing; no resolution/scale lowering.
- **AB lever discipline**: `gpu2d_raster == 2` must be in the `++lever_turn` gate list
  (compose2d_deko3d.c:102-283), the log line prints AFTER the flip naming the window that
  JUST ran; grep-check test (tools/tests/raster2d_ab_check.sh, the file_cache_ab_check.sh
  pattern). Settings textually conflict with parallel agents: keep additions small.

## 8. Build steps (each shippable behind the lever)

0. **This document** (measurement + design, committed alone).
1. **Smallest slice on hardware**: engine B's text BG layers (KDK_TEXT) as quads/tiles —
   one textured quad per layer with the map+chars lookup in a fragment shader — and
   everything else still by the compute compose. Lever `gpu2d_raster = off|on|ab`
   (off = byte-for-byte today), the `++lever_turn` gate entry, and the log line
   `gpu2d_raster: ...` after the flip: ms and pixels drawn per window (label = the window
   that JUST ran). Grep-check test tools/tests/raster2d_ab_check.sh.
2. **Bit-exactness**: host test — port/gfx/compose.h's reference compose vs the raster
   path's CPU model on scripted DS states (text layers, scroll wrap, 16/256 colours,
   flips, OBJs with priority, a window, alpha blending) → identical pixels; the
   -DRASTER2D_SABOTAGE build must be caught. Ghost scenario (vanishing/moving box)
   included.
3. **OBJ sprites** as one instanced quad each, blended in priority order (the
   "sprite above"/"blend" categories).
4. **Affine/rotscale layers and bitmaps** (KDK_AFFINE, KDK_AFFINE_EXT, KDK_BITMAP*).
5. **Windows + blending + brightness** in the fragment/stencil rules (the last blocked
   categories).
6. **Full raster**: every window every frame with gpu2d_partial and the HUD skips off;
   measure <= 7-8 ms full redraw; report.

Files to read first (PLAN.md "Existing pieces"): docs/ai-tasks/L2-quads-campaign.md,
PARTIAL2D_REPORT.md, PARTIALFIX_REPORT.md, TAIL2D_REPORT.md,
docs/ai-tasks/tail2d-profile.md, port/host/switch/compose2d_deko3d.c,
port/gfx/compose.h, port/switch/shaders/*2d*.
