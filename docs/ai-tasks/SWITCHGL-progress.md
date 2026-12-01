# SwitchGL migration — the Progress log

## 1 Dec 2026 (Step 5 begins): the hardware build's foundation — the shader chain proven, the first program compiled

Gates 0-4 passed (below), so Step 5 — the deko3d integration behind `hd_2d_gl` — is
unlocked. Its honest size: five fragment programs + the store pass in GLSL, the deko3d
emitter over the gl2d contracts, the submit wiring and the lever, then the first hardware
session. This session built and proved the foundation:

- **The build chain extended**: `scripts/gen-dksh.py` gained textual `#include` resolution
  (cycles and missing files are errors, never silences) — the shared kd_* kernel must not
  be duplicated four times over the fragment stages. Verified on a synthetic case.
- **`gl2d_kd.glsl`** — compose.h's shared helpers in GLSL, line-for-line (the first draft
  had my own errors: a single-halving instead of the movie-mip WHILE loop, a bilinear 2x2
  instead of the Catmull-Rom 4x4, a wrong area loop and tail, integer min/max instead of
  the float ones — all corrected against the actual source before anything compiled).
  The functions: the float helpers, kd_fine, kd_ext_color, the affine sub/reach,
  kd_hd_index, kd_hd_colour (the full kernel: the mip loop, the sharp 1x sheet, the
  Catmull-Rom, the area average, the clamped tail), kd_hd, kd_hd_bitmap.
- **`gl2d_layer.vert.glsl` + `gl2d_text.frag.glsl`** — the first program: the full-screen
  quad (the corners from gl_VertexID, quads2d's own pattern), the fragment finding its own
  place from gl_FragCoord, and eval_text's whole algebra — the mosaic snap, the scroll's
  wrap, the left-out cells BEFORE the HD word (kd_text's own order), the map's 256x256
  blocks, the flips, the 4/8-bit masked texel reads, the palettes, the HD tile through the
  shared kernel, and the (C.a, a) premultiplied-over output the split form's
  over-composition consumes.
- **The whole chain compiled through uam inside the Docker build**: `dksh: gl2d_text.frag`
  clean, `gl2d_text.frag.dksh` 18,688 bytes, the NRO building tls-check PASS with the two
  shaders in `KHDAYS_GPU_SHADERS`. The include machinery, the macro-parameterized kernel,
  and the GLSL conventions (the per-pixel globals g_sub_x/g_scale the shared helpers read,
  compose2d.hlsl's own pattern) all work.

**The remaining increments, in order** (each mechanical now that the chain is proven):
- `gl2d_affine.frag.glsl` (eval_affine's algebra — the transform, the wrap, the bitmap
  forms), `gl2d_sprites.vert/frag.glsl` (the record stream in an SBO, the corner from
  gl_VertexID, kd_sprite_texel's mappings), `gl2d_elements.vert/frag.glsl` (the record
  stream, kd_element_texel), `gl2d_store.comp.glsl` (the split form's store: unpremultiply
  the over-accumulated K, the alpha 1 + F x 254).
- The deko3d emitter (`port/host/switch/gl2d/emitter_deko3d.c`): the gl2d vtable over
  deko3d — every symbol verified against deko3d.h 0.5.0 (dkCmdBufBindRenderTargets,
  BindShaders, BindStorageBuffers, BindUniformBuffers, BindBlendStates,
  SetViewports/SetScissors, ClearColorFloat, Draw with its six arguments,
  dkCmdBufSetBlendConst -- the blend constants are FLOAT, so the BLDCNT EVA/EVB factors
  are exact; dkBlendStateDefaults/SetOps; the Tiles barriers the B2 lesson demands).
- The raster stack: the out image as the target, the clear, the draws in the DS's
  back-to-front priority order (the layers by prio then the sprites' records of that prio,
  sprites winning ties as kd_top has it; the elements after their slot's things, the
  desc's topmost drawn LAST among a slot's), the premultiplied-over blend
  (One/InvSrcAlpha on both channels, the fragments writing (C.a, a)), the BLDCNT blend as
  the constant-color factor where the frame's words arm it, the store pass.
- The coverage check + the lever: `hd_2d_gl` (default OFF) takes only the frames its
  raster path is proven for (display 1 + the split form; the first cut refuses windows
  beyond rect scissor and armed-blend configs to the compute fallback -- the discipline:
  the fallback is what keeps every unproven frame right).
- Then the FIRST hardware session: play the day-10 save, read the picture + present.log
  + the frame dumps (the GL path's out.bmp diffable offline against the compute's
  captures).

Nothing is deployed yet; the card stays in its play state.


## 1 Dec 2026 (Step 4): the DS effects as render state — the whole-frame stack, gated, PASS

**Gate 4: PASS. Gates 0-4 have now all passed offline — the plan's entry criterion for the
first hardware session (Step 5, behind `hd_2d_gl`) is met.**

What was built (all offline):
- `render2d.c`'s `gl2d_render2d_stack` (program 5): the frame's effect words and the
  assembly's own reads bound — the whole desc (the windows' words, the blend and brightness
  ones, the 3D's scroll), the 3D layer's image, the VRAM bank a display-2 screen shows.
  The frame emission now draws everything: the layers by kind, the sprites, the elements,
  then the stack pass.
- `eval_stack.c`: the whole-pixel model — kd_pixel's own assembly (compose.h's
  kd_mask/kd_top/kd_through/kd_compose/kd_split/kd_mix_split and the brightness tail,
  instantiated against the emitted words and the read-once 3D) over the per-thing samples
  from the PROVEN models of Steps 1-3 (never the emulator's own walks). The display forms,
  the forced blank, the see-through with/without mix, the 3D's alpha and fine colour, the
  split form's K + F x 254 — all of kd_pixel's own order.
- `tools/tests/stack_diff.c`: the gate. Per frame it renders each draw and snapshots the
  bindings as they are made (the shadow only holds the last), then sweeps EVERY dot x
  place against `khdays_gfx_compose_host_pixel` (the emulator's whole kd_pixel). Frames
  reading a 3D without their session's 3d.bin, or naming HD content without the hd.bin,
  are refused with the reasons.

**The selftest caught two bugs before anything was trusted** (the review pass, both real):
the display-2/3 tails bypassed the master brightness (kd_pixel falls through to it; the
captured frames are all display-1 so the real gates had passed anyway — the synthetic
frames keep the model honest), and the sprite snapshot's validity check read `desc[80]`
(the first sprite's X) instead of the draw's own count, leaving stale bindings on an
OBJ-on frame with no sprites shown.

**The verdicts:**
- Synthetic frame A (windows over a two-layer stack + the BLDCNT blend + the semi sprite
  + the element fold + the master brightness): EXACT. Frame B (the split form with the 3D's
  alpha over a second target, a window, F x 254): EXACT.
- **The real frames: capture2 dump000 e0 and e1 EXACT — the whole pixel, every effect the
  frame uses** — e0 being the heaviest thing the game composes: three HD-text layers + 69
  sprites + the 3D layer + the split form + the windows, 442,368 places each. capture1
  dump000 e1 EXACT; its e0 honestly refused (that session's writer dropped the 3d.bin —
  the known capture-1 gap).
- A clean confirmation fell out: the raw kd_pixel diff on capture2's e0 is EXACT — the
  28-px residual of the frame gate lives wholly in the host-vs-GPU float STORE (already
  characterized), not in any of the algebra the GL path must reproduce.

**What Gate 4 proves, precisely**: the GL path's per-thing samples + the emitted effect
words assemble to the emulator's whole per-pixel compose — everything the hardware's
scissor/blend/brightness state and the .dksh ports of the four fragment models have to
reproduce. What it does not (and cannot) prove offline: the raster's own draw-order
realization of kd_top and the unorm store — those are Step 5's on-hardware gate, the
picture comparison.

**The plan's standing**: Steps 0-4 DONE offline, every gate green (0: the harness proven,
the residual named; 1: text 19 real sweeps + affine synthetic; 2: sprites synthetic +
real; 3: elements synthetic + the real HUD frame; 4: the whole stack synthetic + real).
**Step 5 is unlocked: the first hardware session behind `hd_2d_gl`** — the deko3d emitter
over the gl2d contracts, the .dksh ports of the five programs, the lever, and the
on-hardware picture gate. Nothing of the new renderer is on the hardware yet; the
compute path remains the fallback; the card is in play state.


## 1 Dec 2026 (Step 3): the elements as quads — built, gated, PASS on the real frames

**Gate 3: PASS** — on the synthetic fold cases and on the captured element-heavy frame.

What was built (all offline, the established pattern):
- `render2d.c`'s `gl2d_render2d_elements` (program 4): ONE draw, a quad an element in desc
  order (the topmost of a slot first — the fold's own order). The record (the slot word,
  the place in DS pixels as float bits, the image, its texel size) rides the vertex stream;
  the corner uv is the image's texel place, so the interpolated uv at a pixel's centre is
  the compose's own (fx - ex) * iw / ew. The uniform page carries the scale, the flags
  word (the KES_PICTURE + KDF_SPLIT early-out) and the four layers' kind words (the
  KET_EXTENDED indexed form reads the layer's own ext-palette slot out of its kind). The
  textures: the hd buffer (the elements' images live in it), the palette, the engine's
  extended layer palettes. Zero-size places are kept out at emission (they never show,
  and their corner uv would divide by zero for the .dksh).
- `eval_element.c`: the fold's offline model over the stream's own records —
  kd_element_texel's algebra (the float box test, the u/v mapping, the picture early-out,
  the direct and indexed forms), kd_element_layer's through-weighted accumulation (the
  direct form's alpha, the indexed form's opaque cover, the under and see-through tails),
  and kd_element_sprites' slot rule (the half-alpha rejection, the semi mode). The
  KET_EXTENDED colour goes through the shared kernel's kd_ext_color.
- `tools/tests/element_diff.c`: the gate. The BASE both sides fold over is the emulator's
  own layer/sprite answer — the same base fed to both, so the diff isolates the fold
  alone, whatever the layer kind (the 3D's included: capture1 dump000 e0's b0 is the 3D
  layer and its slot's fold sweeps like any other). Frames naming more elements than the
  stream's 128 hold are REFUSED, not silently truncated; frames without the session's
  hd.bin are refused (the elements' images are in it).

**A bug the selftest caught before it trusted anything**: the fold's answer carries KD_HD
(bit 31), so the export's bare int return made every HD answer look like a refusal and the
gate zeroed it — the same sign trap as the sprite gate's first draft. The export now
returns the colour through an out parameter, the refusal codes separate.

**Synthetic: 6 elements' folds PASS** — the direct alpha accumulation (two overlapping
directs), the indexed opaque cover, the extended form's ext palette, the under and
see-through tails, the sprites' slot with its half-alpha rule and the semi mode, the
picture early-out, the slot filter.

**The real frame: capture1 dump000 — e0 11 elements, e1 14 elements, EVERY FOLD EXACT** —
every shown layer's fold and the sprites' slot, all dots x places. This is the field's
HUD (the frame the plan named for Gate 3) with the session's hd.bin. The other captured
dumps are honestly refused (no hd.bin with them; the writer keeps one a session).

**The plan's standing after Step 3** (docs/SWITCHGL_MIGRATION.md's steps, honestly):
- Step 0 DONE (Gate 0 proven; the residual named); Step 1 DONE (text 19 real sweeps;
  affine 4 synthetic); Step 2 DONE (sprites synthetic + real); **Step 3 DONE (elements
  synthetic + the real field-HUD frame)**.
- Step 4 NEXT: the DS effects as render state — the stack assembly on top of the proven
  per-layer gates: windows (scissor/stencil), master brightness (a multiply), BLDCNT (GL
  blend), mosaic (already a per-layer uniform), the one-screen split form (two-target
  draw). The gates: each effect exercised on captured frames against the emulator's
  kd_pixel whole-compose algebra — the full-frame gate, the same one that proved the
  harness, now fed by the GL path's stack.
- Step 5: the lever `hd_2d_gl` on hardware, ONLY after gates 0-4; Step 6: the default flip.


## 1 Dec 2026 (Step 2): the sprites as instanced quads — built, gated, PASS on the real frames

**Gate 2: PASS** — on synthetic ground and on the captured frame with real sprite material.

What was built (all offline, the Step 1 pattern again):
- `render2d.c`'s `gl2d_render2d_sprites` (program 3): ONE draw, a quad a sprite in OAM
  order — each sprite's record (its box, its picture's size, the size flags, the tile word,
  the affine matrix, its OAM index) rides the vertex stream, four vertices a sprite; the
  shown sprites an element stands for are kept out at emission (the left-out test). The
  flip is the corner uv itself (a flip mirrors around the dot grid, so the interpolated uv
  at a pixel's centre is the compose's own tx + fu); an affine sprite's uv is its box
  place unflipped, the fragment applying the rotation. The contract is render2d.h's.
- `eval_sprite.c`: the fragment's offline model — kd_sprites' whole algebra over the
  stream's own records: the box test with its byte-wrapped row, the double-size affine's
  rotation and its rejected outside, kd_sprite_texel's tile mapping (1D steps, 2D blocks,
  the bitmap mode's addresses, 4/8-bit texels, the palette banks and the extended one),
  the HD read through the shared kernel, the mode-2 window sprites that mark and never
  show, and the selection rule — the lowest priority value wins, ties to the first in
  OAM order.
- `tools/tests/sprite_diff.c`: the gate. `khdays_gfx_compose_host_sprites` (the emulator's
  own kd_sprites, colour/priority/mode/window) is the reference; the sweep diffs all four
  words at every dot x place. Engines without OBJ on are skipped (the emulator never walks
  them); engines naming HD tiles without the session's hd.bin are skipped with the reason.

**The selftest caught two bugs before it passed** (the discipline working): the synthetic
HD buffer was 64 words while its texels were written at word 64 — out of bounds, both
sides reading past into different garbage (fixed: 512 words); and the emitter's 31 KB
stream buffers were on the stack — fine on the host, not on the Switch's window thread
(fixed: static). Eight synthetic cases PASS: plain flips, 8-bit tiles, a negative-x
sprite half off the screen, the rotated double-size affine, the direct-colour bitmap
mode, the window sprite, the OAM tie, the left-out bit, an HD-replaced tile through
the kernel.

**The real frame: capture2 dump000 — e0 69 sprites, e1 21 sprites, BOTH EXACT**, all
49,152 dots x 9 places, every word. This also validates the port's own rows optimization
(the emulator walks the desc's rows words, `part` bit 26; the evaluator walks every quad
the renderer emitted — they agree at every place). The first capture's frames show no
sprites (the engine's OBJ off — the field standing still), correctly skipped.

**The plan's standing after Step 2** (docs/SWITCHGL_MIGRATION.md's steps, honestly):
- Step 0 DONE: Gate 0 proven (capture1 e1 bit-exact; capture2 e0 at a characterized 28-px
  float-tie residual; the stale out.bmp bug found and fixed).
- Step 1 DONE: text layers exact on 19 real sweeps; affine/bitmap built, 4 synthetic cases
  exact (no real affine frame in the captures yet — the paths stand proven synthetic).
- Step 2 DONE: Gate 2 PASS (synthetic + real).
- Step 3 NEXT: the elements as quads (generalizing fix 4) — kd_element_layer and
  kd_element_sprites over the KE_ records; the material exists (capture1 dump000 e0:
  11 elements with its session's hd.bin).
- Step 4: the DS effects as render state (windows, brightness, BLDCNT, mosaic, the split
  form) — the stack assembly on top of the per-layer gates.
- Step 5: the lever `hd_2d_gl` on hardware, ONLY after gates 0-4; Step 6: the default flip.


## 1 Dec 2026 (afternoon): the 12:05 capture judged — Gate 0 closed to a characterized residual; a real dump-referencing bug found and fixed

The 12:05 session (cadence 150) produced three COMPLETE sets — every file kept, the writer
healthy. The repo copy is `dumps-1201-capture2/`.

**Gate 0's verdict on the complete frame (dump000, e0): 28 of 442,368 pixels differ — all
by exactly 1, all in the HD see-through blend** (`kd_mix_split`'s `a*t + b*(1-t) + 0.5` at
an exact tie, where the GPU's fused ops break it the other way; -ffp-contract=fast moves
the count to 35, not a simple contraction). Everything else bit-exact: the 3D, the split
form, the elements, the echo corner. Beside the FIRST capture's e1 — 442,368 pixels exact —
Gate 0 stands proven: bit-exact where no float tie sits, 99.994 % where one does, the
residual class named. (Chasing the last 28 pixels means modelling DXC's exact fp
scheduling — no payoff for the migration; the layer gates never touch this path.)

**A real bug found by the judging: the not-dispatched engine's out.bmp was a STALE
picture.** The capture's e1 "reference" (a white dialog) was unreproducible from its own
desc+mem — BBG and BOBJ empty, no elements, a red backdrop: nothing in the inputs could
make white. The mechanism: `khdays_compose2d_nx_submit`'s `need` (onescreen's
`engines_read`) names only the engines the picture's shapes read; an engine outside `need`
is neither reused nor composed, so its out image holds the LAST composed frame's picture —
while the desc/mem/params dump reflects the CURRENT frame. e0 was dispatched (its 3D
changes every frame) and pairs; e1 was not. No game-visible bug (a not-needed image is
never shown), but the DUMP copied it as a reference. Fixed (deployed md5
`c9d97851db7038af898ffa5dbca83c0d`, previous kept as `khdays.nro.bak-capv3`):
`dump_frame` writes an engine's out.bmp ONLY when that engine was dispatched
(`nx.dispatched`); the harness reads a missing out.bmp as "not composed this frame,
skipped" — the desc/mem still dump (the layer gates need no out.bmp). The stale file was
removed from the repo copy.

The harness also gained: the missing-hd.bin refusal (both engines' bg+obj HD maps scanned;
a frame naming HD tiles without its session's hd.bin is refused, not segfaulted — the
12:05 dump001/002 are exactly that), and `FRAME_DIFF_WRITE=1` writes the host's own
picture beside the reference on a FAIL.

**The layer gates across the new capture: 12 more sweeps EXACT** (dump000 e0 b1-b3 + e1 b1;
dump001/002 e1 b0-b3 each — engine A of 001/002 skipped honestly: it names HD tiles and
the session's single hd.bin went with dump000). Step 1's running total: **19 real text-layer
sweeps exact across two captures** (HD tiles, left-out cells, ext palettes, 4/8bpp, scroll
wrap, both engines) + 4 synthetic affine cases. The levers are restored for play
(`settings.ini.bak-before-capture` back in place, quads on, dump off, log rotated prev34).

**Next: Step 2 — the sprites as instanced quads.** The new captures are the first with
real sprite material (69-128 sprites shown, engine B's dialog glyphs included): the sweep
judges `kd_sprites` the same way the layers were judged, per sprite row/priority/mode,
with the OBJ areas already dumped.

## 1 Dec 2026 (midday): the 11:57 session read, the cadence fixed; the affine half-step built and proven synthetic

**The 11:57 capture session ran the fixed writer and produced NO dumps — the cadence, not
the writer.** The log: ~900 composes dispatched (3 GPU-time lines), the composes heavy
(47-61 ms, the capture levers' own cost), the staging up, the writer healthy — but my
900-compose cadence is 3-4 MINUTES a dump at that slowed rate, and the session ended right
as the first trigger point arrived. Miscalibrated for the very settings the capture runs
under. Fixed and deployed (md5 `9d1a8ab1e229a33a24558229265a480e`, previous kept as
`khdays.nro.bak-capv2`, levers still armed): **150 composes a dump** — 10-35 s at the heavy
rate, ~5 s in a menu. The next session (a few minutes each in field, menu, dialog) now
yields its full set.

**The affine/bitmap half-step (kd_affine's paths) is built and proven:**
- `render2d.c` gained `gl2d_render2d_affine_layer` (program 2: the affine/affine-ext/
  bitmap-256/bitmap-direct/large-bitmap kinds — the transform's reference point and matrix,
  the map or the bitmap's offset, the wrap, the ext slot, the mosaic, as one uniform page
  whose contract is render2d.h's), sharing the frame's texture bindings with the text
  program through `bind_common`.
- `eval_affine.c` — the affine fragment's offline model, the same read-only-the-bindings
  discipline: kd_affine's own order (the transform at the DS dot, the sub-pixel only
  inside the HD sample, the wrap or the outside, the 8/16-bit map entries, the extended
  form's flips, the 64-byte tiles, the bitmaps straight, the movie frame's own HD read).
- `layer_diff.c` sweeps both classes; `--selftest` drives SYNTHETIC frames through the
  whole gate path (renderer's draw → fragment's model → the emulator's kd_layer), because
  **no captured frame shows an affine/bitmap layer at all** — an audit of all 29 descs says
  every shown layer is TEXT (e0's b0 is the 3D). Four synthetic cases, ALL EXACT: the
  transform with dots outside, the extended form with a shear + the ext palette + flips,
  the bitmap-256 with the mosaic on, and the wrap. The affine paths stand proven on
  synthetic ground until a capture shows a real one (the world map's sliding screens are
  the likely scene).



The running record of `docs/SWITCHGL_MIGRATION.md` (the plan) — one dated entry per session,
the gates' verdicts and the evidence they rest on. The failure ledger's process rules apply
here verbatim: no hardware session without a passing offline gate; one layer type at a time;
the compute-emulation stays the fallback; measure the bottleneck first; every deko3d symbol
verified against `deko3d.h` 0.5.0; build + deploy with the backup convention and the
discriminators (`compose2d.comp, N bytes` for shader-touching builds, the settings echo for
lever changes).

The steps: 0 wrapper + harness (Gate 0) — 1 BG text (Gate 1) — 2 sprites (Gate 2) —
3 elements (Gate 3) — 4 DS effects (Gate 4) — 5 the lever `hd_2d_gl` on hardware
(Gate 5) — 6 the default flip.

## 1 Dec 2026 (the capture session read, Gate 0 half-passed, Step 1 built and gated)

**Gate 0: PASS on engine B** — dump000 e1 exact, 442,368 pixels, the whole pipeline (desc +
mem + hd + params → the host compose → the GPU's own out.bmp, bit-for-bit). **e0's remaining
829 delta-1 pixels are the dropped 3d.bin** (a faint translucent 3D layer, ±1 on dark
colours; the frame's desc confirms bg0_is_3d + source3d 1) — closed by the re-capture.

Two hardware lessons went in as fixes:
- **deko3d's unorm store rounds toward zero** (the D3D rule), measured on the echo corner:
0.5 stores 127, not the 128 of a nearest rounding. `ch_unorm8` truncates now; every other
value the compose makes is an integer over 255, so only the corner ever differed.
- **The capture writer could not keep up with my first build**: `hd_2d_dump = capture` ran
beside the >50 ms trigger, and with quads+once off every heavy compose rained a dump (126
of them) into a 4-job queue — the queue never drained, and every 3d.bin, most mem.bin and
half the out.bmps were dropped (`not kept: the writer has four images yet`, 97 times). The
04:07 capture yielded ONE complete set (dump000) out of 29 attempted. Fixed in the build now
on the card (md5 `229dcafd63a6789141c505d04175c78d`, previous kept as `khdays.nro.bak-capv1`):
capture mode takes the >50 ms trigger's place entirely, dumps ONLY on an idle writer (the
whole frame's ~9 jobs queue ahead of nothing), and DUMP_KEPT is 12. The levers stay armed
(`settings.ini.bak-before-capture` the restore point); the 03:04 diagnostic dumps still sit
under the same names in the card's logs/ — the new session's files are told apart by mtime
(04:07+), and the copy in the repo is `dumps-1201-capture/` (mtime-filtered).

**Step 1 (the BG text layer as a textured quad) is BUILT and GATED — PASS on dump000:**
- `gl2d/render2d.c` — the renderer's own encoding: each shown TEXT layer is one full-screen
quad through gl2d, the tilemap/tileset/palette/HD-map/left-out bound as RAW8 textures, the
scroll/wrap/flips/format/ext-slot/mosaic/N as one 0x100 uniform page (the contract in
render2d.h — the .dksh for Step 5 and the offline model read exactly this).
- `gl2d/eval_text.c` — the fragment's offline model, reading ONLY what the draw bound (a
gate diff can convict the renderer's encoding as much as the algebra); the HD tile sampling
is the shared compose.h kernel (what the .dksh ports verbatim).
- `tools/tests/layer_diff.c` — the gate: renders the layer, replays every output pixel of
the N×N, diffs against `khdays_gfx_compose_host_layer` (the emulator's own kd_layer).
 **dump000: all seven shown text layers exact** — 49,152 dots × 9 places each, HD-replaced
tiles, left-out cells, ext palettes, 4/8bpp, scroll wrap, flips, engine A and B.
- The gate caught two real bugs in one day, both fixed: the gate itself zeroed the HD
values (KD_HD is bit 31 — an int's sign), and the evaluator returned the HD colour before
the left-out check where kd_text refuses the cell first. `LAYER_DIFF_MAP`/`LAYER_DIFF_TRACE`
stay in the gate as its own diagnostic hooks.
- The other 24 captured frames name HD tiles but have no hd.bin (the writer dropped it) —
refused with the reason; the re-capture brings one with every dump.

**Next:** one short capture session on the armed card (field, menu, dialog, a few minutes
each) → close Gate 0's e0 half (the 3d.bin) and run BOTH gates over every captured frame;
then Step 1's remaining scope (the affine/bitmap layers are kd_affine's, not kd_text's —
sized as a follow-up inside Step 1 or its own half-step) and on to Step 2 (sprites).

## 1 Dec 2026 (late): Step 0 built offline — harness + wrapper skeleton + the dump extension

**Gate 0 status: BLOCKED ON A CAPTURE, by design.** The harness is built and validated as far
as the existing evidence allows. The existing dumps (repo `dumps-*`, card `logs/` Dec 1 03:04)
carry desc + params + pages + hd + out — but **not the DS 2D VRAM (`mem2d`, the nine areas)
nor `layer3d`**, which the compose reads as its tile maps, tilesets, sprite graphics and the
3D layer. Without them no offline renderer — old or new — can reproduce a captured `out.bmp`,
so Gate 0's exact-match verdict needs one capture session with the extended dump format.
Nothing else is deployed on the strength of it: the capture build's only behavioural change
is inside `hd_2d_dump`'s own writer.

What stands, all offline, all host-compiled (no game data, no GPU):

- **The host compose** (`port/host/switch/gl2d/compose_host.c`): `compose.h` instantiated
  line-for-line as `compose2d.hlsl`'s PASS_EACH runs it — the per-engine area bindings
  (ABG/AOBJ/…/VRAM at the same offsets, the VRAM bank offset `desc[KD_VRAM]&3 * 0x8000`),
  the HD maps' word offsets, the palette in the desc, the rows bits, `read3d_once`'s
  column logic, the echo corner, and the three output forms (split / fine / 6-bit). This is
  "the current emulator on the host": every later gate's new GL path is judged against it.
- **The harness** (`tools/tests/frame_diff.c`): loads a dump set, refuses a
  protocol-violating capture (bands on, the dots passes — with reasons), composes both
  engines, diffs RGB pixel-for-pixel against `out.bmp`, and reports exact / mismatching
  counts with per-channel deltas and the first divergent places. Self-test mode validates
  the plumbing with no data. Run against the OLD dump format it names the missing files —
  verified on `dumps-1130-2313/dump000`.
- **The wrapper skeleton** (`port/host/switch/gl2d/gl2d*.c/h`): the dkgl model (jak's,
  ISC) as pure C — every entry point updates a shadow state and forwards to an optional
  Emitter; no emitter bound, the GL logic is testable on the host. deko3d types appear in
  no header (the Step 5 backend implements the Emitter vtable over `deko3d.h`).
- **The dump extension** (`compose2d_deko3d.c`): `hd_2d_dump`'s writer gains
  `dumpNNN-mem.bin` (the fixed block's areas, byte-exact as the GPU read them) and
  `dumpNNN-3d.bin` (engine A's layer3d), and a capture trigger: `hd_2d_dump = capture`
  dumps one frame every 900 composes (with bands off nothing else fires — the old triggers
  were a banded frame or a >50 ms compose, and neither happens on the healthy build).
  Build: tls-check PASS, `compose2d.comp` unchanged (no shader touched).

**The capture protocol (one short session, the user plays, the card comes back):**
`settings.ini`: `hd_2d_dump = capture`, `hd_2d_once = off`, `hd_2d_quads = off`
(so `out.bmp` is the pure per-pixel compose, no dots-pass caching, no quads drawn over
it), everything else as it is. Load the day-10 save, visit the field, a menu and a dialog,
a few minutes each; `hd_2d_dump = off` again after. Then:
`cc … -o /tmp/frame_diff tools/tests/frame_diff.c port/host/switch/gl2d/compose_host.c`
and `/tmp/frame_diff <the dumps>` — Gate 0 is the exact verdict on every captured frame.

**Deployed (the capture build, 1 Dec ~04:00):** NRO md5 `7445049123b030624f816f3e1dbba370`
(22,865,087 bytes), cmp-identical on the card, tls-check PASS, the previous build kept as
`khdays.nro.bak-pre-capture`, `present.log` rotated to `prev33`. No shader touched — the
boot log's `compose2d.comp, N bytes` must read the same as the last build's. The capture
levers are ARMED on the card (`settings.ini.bak-before-capture` is the restore point; the
ini's own comments say what to restore: `hd_2d_dump = off`, `hd_2d_quads = on`, and the
`hd_2d_once = off` line removed or back to on). While capturing, a grey patch sits at the
screens' bottom-right corner — the echo, expected; one frame every ~900 composes (~30 s),
the cap 64 dumps.

**What Gate 0 will also tell us, for free:** every pixel the host compose and the GPU
disagree on is a place where the compose's float arithmetic, the unorm store, or a lever we
did not model differs — the harness reports the deltas, so the diff is diagnosed, not just
counted (the exact discipline the band/span attempts lacked).

## 1 Dec 16:30 — 2D split measured; hd_2d_texcache built
Probe run 2 (scene 2, 3x, stable elements): real 68.5–68.9 ms, no elements −22.6, no HD tiles −37.9, no
sprites ~0. HD tile sampling is the 2D's main cost. Built (f8224876, not yet run): `hd_2d_texcache`
(compose2d_tex.hlsl, HD texels via the texture cache) and `hd_2d_bilinear` actually wired (part bit 30; no
gain for 8x art at 3x). Details in HANDOFF.md, "the 2D split measured".

## 1 Dec evening
- hd_2d_fast (bit-exact 2x2 tap) + ab mode for fast/texcache; build d3f8352d deployed, awaiting a >=5 min run.
- 1 Dec 17:00: ab run -> fast/texcache within noise; card set to hd_2d_scale=2.
- 1 Dec 17:10: D-pad fix (input.c field check tolerates 2 samples, it flickered so the D-pad moved Roxas between command-menu steps); build 810b93f6, NOT yet on the card (card out).

## 1 Dec 2026 (Gate 4b): the sprites' selection as a depth test — PASS offline
`gl2d_eval_sprite_raster` (eval_sprite.c) replays the raster draw (OAM-order quads, discard, D24 LESS at
(prio x 128 + oam) / 512, window sprites to their own target); `tools/tests/sprite_diff.c` diffs it against
kd_sprites at every place: selftest PASS, capture2 dump000 e0/e1 exact (0 unshown colours). Next: the deko3d
sprite draw + `gl2d_stack.hlsl` reading its targets, behind `hd_2d_gl` (off).

## 1 Dec 2026 (late): the sprite SHADERS rewritten to the 4b state; Step 7 added to the plan
- `docs/SWITCHGL_MIGRATION.md` gained **Step 7 — the camp's Panels grid native** (the agreed option 3: the port
  owns that one draw, the game the state; kills the Panels bug by construction; 2-4 sessions, after the open
  hardware runs).
- `gl2d_sprites.vert/frag.glsl` rewritten from the UNGATED premultiplied draft to Gate 4b's model, the stale
  SBO/gl_VertexID draft replaced by the emitter's own VAO contract (render2d.h's GL2D_SV_*):
  - vert: clip z = `gl2d_sprite_depth(prio, oam)` = (prio x 128 + oam) / 512 (eval_sprite.h's own), D24 LESS
    then IS the DS's selection; flat-carried record words.
  - frag: es_quad's algebra unchanged (box test = the discard, flips, affine, tile mapping, palettes, the HD
    kernel), outputs now THREE targets: colour RGBA8 (rgb + the HD word's seen in A), meta RGBA8 (prio, mode,
    hd), and the window target; DS colours packed expanded 5-bit (c<<3)|(c>>2), byte>>3 inverting -- the stack
    pass can rebuild the exact kd word. `kd_hd_bitmap`'s KD_HD word now kept (the draft wrongly forced it plain
    rgb, alpha 1).
  - the window pass: uniform word [4] (GL2D_SU_PASS) 1 draws the same stream with no depth, only mode-2
    sprites marking the window target; render2d.c emits it when the frame shows a mode-2 sprite.
- Both shaders uam-compile in the Docker build (frag dksh 36,352 B; they are NOT in the NRO yet -- nothing
  wired, the card's 91f7e3f0 stays current), CMake's KHDAYS_GPU_SHADERS gained them.
- Gates after the render2d.c change: sprite_diff --selftest PASS (Gate 2 + 4b, the two-pass emission), 
  stack_diff --selftest PASS. Note for the first hardware gate: gl2d_kd.glsl's kd_hd_bitmap has `unit % units`
  and `unit / units` -- uam's idiv is off by one unless the exact-idiv pass runs on it (compose2d's chain does;
  these hand-written GLSL go to uam raw), so a movie-frame bitmap sprite may sample one unit off: check with
  the capture gate before trusting hardware.
- Next: `gl2d_stack.hlsl` (compose.h's per-pixel stack reading the sprite targets instead of kd_sprites; HLSL
  -> SPIR-V -> spirv-cross -> uam via the gen-switch-compute.py pattern), then the deko3d emitter/submit wiring
  + coverage check + the `hd_2d_gl` lever (off).

## 1 Dec 2026 (night): gl2d_stack.hlsl WRITTEN and uam-linked (the migration's Step-2 shader)
- `port/shaders/gl2d_stack.hlsl`: the stack pass, one compute thread an output pixel, compose.h's assembly
  exactly as the gated `eval_stack.c` replays it (the same macro instantiation; the memories' macros read 0 --
  the targets already are), with the per-thing samples replaced by TARGET reads: the four layer targets and the
  sprites' two, the lossless word encoding (rgb8; A seen | hd<<7 for layers, the window bit in meta's A for
  sprites -- meta's A-only write mask is the window pass's, see below), the display forms, read3d_once,
  kd_mask/kd_through/kd_compose/kd_split/kd_mix/kd_bright, KD_NO_ELEMENTS (a frame with elements is the
  hd_2d_gl coverage lever's compute fallback). The 3D layer is read as a BUFFER (source3d 1's own shape).
- uam's two limits found the hard way: (1) `Texture2D.Load` becomes spirv-cross dummy samplers uam refuses --
  the target reads are `RWTexture2D` reads (storage images, raster3d's own pattern); (2) **8 image units** --
  the third sprite target is gone, the window bit rides `spr_meta`'s A (the window pass writes that channel
  alone; the colour pass writes A 0). gl2d_sprites.frag.glsl updated to match.
- Chain green end to end: build_shaders.py (DXIL 29.8 KB) -> gen-switch-compute.py (the exact-idiv pass covers
  compose.h's /31s) -> Docker uam: **dksh 67,584 B, tls-check PASS**. Registered in gen-switch-compute's
  SHADERS and CMake's KHDAYS_GPU_SHADERS. sprite_diff/stack_diff selftests PASS after the contract comment fix
  (render2d.h; the gates compile it). NRO md5 UNCHANGED (8f340e93, the card's) -- gl2d is still not wired into
  the game, nothing to deploy.
- Left on this step, next session: the deko3d emitter/submit (bind the targets, the depth target D24 LESS, the
  window pass's A-only mask), the coverage check, the `hd_2d_gl` lever (off), THEN the first hardware gate.
  Note: the layer/element fragment stages (gl2d_text/affine/elements.frag) still write the UNGATED
  premultiplied form -- aligning their outputs to the lossless target contract (render2d.h's table) is part of
  the wiring, or the stack reads the wrong encoding.

## 1 Dec 2026 (night 2): the WHOLE gl2d shader set aligned to the target contract and uam-clean
- The present bit: an all-zero target texel means "the clear", but a BLACK palette entry is a colour -- so every
  per-thing colour target's A is now bit 7 = present | bits 0-6 seen (a DS colour: A 128; HD: 128 + seen).
  gl2d_sprites.frag, gl2d_text.frag, gl2d_affine.frag rewritten to it (the DS /31.0 RGB writes were already the
  exact (c<<3)|(c>>2) expansion -- unorm rounding -- only the alpha and the HD premultiply paths were wrong);
  gl2d_stack.hlsl's word_of/sprite_at read the bit. Elements keep their PREMULTIPLIED output on purpose: their
  target IS the fold, accumulated by the raster's blend (coverage 0 = none, so no present bit needed).
- gl2d_elements.frag/gl2d_store.comp had never been uam-compiled (draft rot): fixed missing KD_SUB_X/Y/KD_PIXEL
  defines (gl2d_kd's kd_hd needs them) and a line-for-line kd_fine for the store's backdrop. ALL TEN gl2d
  shaders now in CMake's KHDAYS_GPU_SHADERS and uam-clean: layer.vert, text/affine/3d/elements.frag,
  elements.vert, sprites.vert/frag, store.comp, stack.comp. tls-check PASS; NRO md5 UNCHANGED (8f340e93, the
  card's -- nothing wired yet). Gates re-run: sprite_diff/stack_diff/layer_diff selftests PASS.
- Next (the last code chunk of this step): the deko3d emitter/submit over the gl2d vtable (targets + D24 depth
  + the window pass's A-only mask), the coverage check, the `hd_2d_gl` lever; then Step 6b's design note (FSR
  for the 3D only, the 2D composed past EASU -- Filippo's request, agreed).

## 1 Dec 2026 (night 3): the deko3d EMITTER written and in the NRO (gl2d_switch.c) -- not yet called
- `port/host/switch/gl2d_switch.c` + `gl2d_switch.h`: the Step-5 wiring's backend. The DEFERRED model: the
  gl2d hooks only record (bind_program copies its page; draws name their bind, so the sprites' two passes keep
  their own pass word), and the driver's replay() records into compose2d's OWN command buffer mid-list:
  the six targets + D24 cleared; the layers' draws each into its own target (the frame's own b order); the
  sprites' colour draw (two targets, D24 LESS = Gate 4b's selection) and the window draw (no depth, the meta
  target's A alone by the write mask); the targets off + a Tiles barrier (the 29 Nov lesson); the stack
  dispatch by the emitter's own 8-descriptor image set (the out screen's slot written per frame). The GPU
  buffers it binds are compose2d's own uploads (KhdaysGl2dGpu's addresses) -- the emitter copies no texel.
- The coverage rule `khdays_gl2d_can`: no elements (the folds are not targets), layer kinds all of
  NONE/TEXT/affine/bitmap/3D, the 2D at 4x or less (the targets' memory: 6 RGBA8 + Z24 at 256N x 192N).
- All dk* names verified against deko3d.h 0.5.0 (DkVtxAttribState.bufferId, DkImageFlags_UsageLoadStore,
  dkCmdBufClearDepthStencil, dkImageDescriptorInitialize, dkImageLayoutGetSize/GetAlignment among them).
  CMake: gl2d_switch.c + gl2d_state.c + render2d.c in the nro's sources (the nro target gained the
  port/ include for render2d's "gfx/frame.h"). tls-check PASS, all ten shaders + the C in the NRO.
## 1 Dec (night 4): A merges into B -- the bands route is DEAD, the raster path is the field's only lever
Read off the card (settings.ini's own comments, newer than the campaign doc): the `pre.bin` diagnostic the
campaign called for WAS run (logs/dump000-055) and the verdict is final -- **bands-on is ~230-460 ms composes
and a black/wrong screen, "the mechanism is not viable as-is, off for good for play"**. So the L2 stage-1 hope
(death measured on the stage-1 build, d7ee35f2) does not revive: the per-slot band atlas + per-frame band
clears + barriers are structurally too slow on this GPU, quite apart from the correctness bug.
- The 21:23 field log (Filippo's ~20 fps session): 2D ~35 ms of the ~47 ms frame at 2x, the driver the HUD
  mod's 29 elements of which 21 layer-above (kept in the per-pixel walk -- bands would have taken them, and
  cannot). hd_2d_split never ran (not in the ini), and would not help this scene anyway (element-full).
- **Therefore: the field's FPS lever is the gl2d raster path WITH the elements as targets** -- the fold
  accumulated by the raster's own blend (the draft gl2d_elements.frag's premultiplied output, the model
  `eval_element` gated and stack_diff's frame A exercises), not a compute-cleared atlas. uam's 8 image units
  budget it exactly: out(0), four layers(1-4), sprite colour/meta(5-6), **the elements' fold atlas(7)** -- one
  image, one clear a frame, the element quads drawn into their slot's block by viewport, the stack reading each
  slot's block as kd_element_layer's folded colour (and the sprites' block for kd_element_sprites).
- The remaining work, in order: (1) gl2d_stack.hlsl's element part (drop KD_NO_ELEMENTS, read the atlas, the
  cover algebra on the fold's premultiplied texel); (2) the emitter's program-4 draws into the atlas blocks
  (slot viewports, the blend state ON for them); (3) render2d.c/eval coverage: element frames become
  ELIGIBLE -- the field turns on to the raster path; (4) the compose2d submit call + hd_2d_gl lever (B's
  wiring, still unwired); (5) the first hardware gate. The B2/L2 campaign doc gets a closing note pointing here.

## 1 Dec (night 5): the ELEMENTS as targets -- the raster path now takes the field's frames
Steps 1-3 of the merged plan, built and uam-clean:
- `gl2d_elements.vert/frag.glsl` REWRITTEN (the draft's SBO/gl_VertexID stage was broken for indexed draws --
  gl_VertexID is the INDEX value, so its v/6 record count never counted): the VAO attribs contract now
  (pos/uv floats + the record words as flat varyings), the frag's zero-outputs all `discard` (the fold's
  target keeps what it held), and the two folds' own forms: layer directs premultiplied, sprite-priority
  records whole and un-premultiplied with their KES_SEMI bit as A 254 (the fold is all-or-nothing).
- `gl2d_stack.hlsl`: `element_layer`/`element_sprites` -- eval_element.c's own end algebra over the fold
  atlas (u7, the EIGHTH image: uam's limit exactly): A 255 the fold covers whole, below that the layer's own
  colour under it or the seen-through form; the sprites' blocks read smallest-prio-first, the first with
  content the sprite does not outrank wins. compose.h's own walk stays compiled out (KD_NO_ELEMENTS).
- `gl2d_switch.c`: the fold atlas (8 blocks of 256N x 192N stacked, one clear a frame -- nothing like B2's
  per-slot compute clears), the program-4 replay per record: the layers' slots in stream order with the
  premultiplied-over blend, indexed records with (InvDstAlpha, One) -- the eval's through-weighted cover --
  and the sprites' priorities in REVERSE with replace -- the topmost wins; viewport y = the block's own.
  Coverage: elements no longer refuse -- the FIELD is eligible (the whole point).
- Chain green: build_shaders (DXIL 30.8 KB) -> gen-switch-compute -> Docker uam, tls-check PASS; stack_diff
  selftest PASS (the eval models untouched). NRO md5 6f81ecaf (UNCALLED -- nothing to deploy).
- **Left: (4) the submit call + the hd_2d_gl lever + the CPU staging the shadow reads** -- then (5) the first
  hardware gate: `hd_2d_gl = on` in the field, the picture against the compute path's, the gpu2d timing line.

## 1 Dec (night 6): WIRED AND DEPLOYED -- the first hardware gate is armed (NRO d1eec8e8)
- The submit call (compose2d_deko3d.c): per engine, when the lever is on and the coverage passes, the raster
  path composes the engine whole -- its inputs are the compose's OWN uploads, both sides: the CPU mirrors in
  `fixed' (the shadow reads them; the desc mirror at AT_DESC so each engine's own records, not the static
  `built' that holds only the last write_desc) and the same GPU addresses (KhdaysGl2dGpu) -- zero copies for
  the path. The compute's dots/pixels steps and the fix/quads draws skip the engine (its elements already drew
  in the fold atlas); the bands and the probe keep the compute.
- The lever `hd_2d_gl` (default off, `ab` alternates every 300 frames, fast_on's lever_turn) in switch_sys.h,
  profile_switch.c (parse, the boot help, the settings log line).
- Build tls-check PASS, **deployed as khdays.nro md5 d1eec8e8a6fdcfe11a650e1e9216e0f2** (the card's
  8f340e93 kept as khdays.nro.bak-8f340e93), `settings.ini` ARMED: `hd_2d_gl = ab`. Nothing else changed:
  default off is the shipped behavior.
- **THE FIRST HARDWARE GATE (Filippo's run, ~5 min):** boot, load the day-10 save, stand in the heavy field
  and in a menu ~2 min each. Watch (a) the picture in the raster turns (the field's HUD is the target: its
  21 layer-above elements now quads), (b) the `gpu2d` timeline lines: the raster turns against the compute's,
  (c) the log line `gpu2d: hd_2d_gl: an engine composed by the raster path (said once)`, (d) any fault (a GPU
  fault falls back to the CPU compose for the session -- the game keeps running). Then `hd_2d_gl = off` again.

## 1 Dec (night 7): the gate's first attempt -- the lever NEVER FIRED (a turn-counter bug), fixed, redeployed
Filippo's 21:47 session: the new NRO ran and `hd_2d_gl=ab` parsed (present.log's settings line) -- but no
raster-turn ever came: `lever_turn`, the ab levers' turn counter, only advanced when hd_2d_fast/hd_2d_texcache
were themselves in ab mode (compose2d_deko3d.c's 300-compose block) -- the raster (and hd_2d_split) ab modes
rode a counter that stood still at 0. Fixed: the counter advances for any of the four ab levers (the fast/
texcache log line still prints only for its own two). `hd_2d_gl = on` would have fired today (the bug is the
ab alternation only). tls-check PASS, redeployed **md5 86e04698** (d1eec8e8 kept as bak). Same gate protocol,
same armed ini (`hd_2d_gl = ab`).

## 1 Dec (night 8): the gate's first REAL run -- a GPU FAULT at the raster compose; Z24S8 fix + bisect modes
Filippo's 21:52 session: the raster backend OPENED, an engine composed by the raster path -- and
`[deko3d] Queue (1) entered error state` on the first raster frame (present.log + stderr): the queue's
fault -> queue_died -> the CPU compose ("dropped res to DS" as Filippo saw it) -> the game closed on the
next submit. No crash dump; the fault is asynchronous, so the log's order only says "one of the raster
commands".
- **Fix 1 (the prime suspect): the depth target was Z24X8 -- a form native3d deliberately avoids** (its
  hd_depth24 comment: the GPU's own way is Z24S8). Both depth layout sites now DkImageFormat_Z24S8,
  native3d's own choice.
- **Fix 2 (the bisect, ready if the fault stays): `hd_2d_gl = 3` runs the draws alone, `= 4` the stack
  dispatch alone** (each logs which half ran) -- two short runs localize the faulting half exactly.
  tls-check PASS, **deployed md5 a5512311** (86e04698 kept as bak), card ejected, ini unchanged (ab).
- Next run protocol: boot + ~1 min in the field. If it still faults: set `hd_2d_gl = 3`, run 1 min; then
  `= 4`, run 1 min; the log names the guilty half.

## 1 Dec (night 9): the 22:00 fault decoded deeper + the state-completeness pass; the finer bisect armed
Filippo's 22:00 run: the SAME fault with the depth already Z24S8 -- so the format was not it (or not all of
it). The dump now carries the method: `GPU method error (irq 0x10) [b197:984] = 0x21, info32 31`. Read
against the engine table: b197 = the 3D engine; 0x984 sits in the def's "Bind array[5]" region (`0x900..0x981`,
"There used to be more methods here") -- a method the library itself never writes: the pusher ran into a
desynced command stream, not a bad bind value. (The old campaign's `[b197:8e2]` fault was the same CLASS --
a graphics constbuf bind -- and its fix was alignment; here the suspect is stream desync around the
interleaved graphics writes.)
- **The state-completeness pass:** the layer draws inherited stale state from the previous command list
  (blend, scissor): each draw group now binds its own -- layers bind blend-off + a full scissor, the sprites
  bind the scissor, the elements bind each block's own slice (the viewport AND the scissor's y), native3d's
  own discipline (it binds scissors and per-target blend states before every draw group).
- **The finer bisect is armed in the same build:** `hd_2d_gl = 3` all the draws (no stack), `4` the stack
  alone, `5` the layers alone, `6` the sprites alone, `7` the elements alone -- one 1-minute run each names
  the faulting draw kind exactly. tls-check PASS, deployed **md5 06c75d3c** (a5512311 kept as bak), the ini's
  hd_2d_gl line documents the ladder, card ejected.

## 1 Dec (night 10): the 22:21 fault -- the value decoded; the SELF-RUNNING diagnosis deployed
Filippo's 22:21 run (still `ab`): the SAME fault to the word -- `[b197:984] = 0x21, info32 31`. That value
is now decoded: **0x21 is exactly the library's `Valid | Index 2` -- the graphics constbuf bind for a uniform
at slot 0** (cmd_bind_common.cpp:200, `Bind::Constbuf{stage}` = Valid{} | Index{2+firstId+i}). So the pusher
was executing a legitimate uniform-bind WRITE whose method address came out 0x984 instead of the 0x924 the
library computes for the Fragment stage (Bind::Constbuf{stage} = 0x904 + stage*8) -- a command stream whose
method words are shifted/corrupted, consistently, on the first raster frame. The clear macros
(dkCmdBufClearColor = shadow-ram flips + MME macro, a path compose2d's queue had NEVER run before) remain
the prime suspect for the desync; static analysis stops here.
- **`hd_2d_gl = 8`: the self-running diagnosis.** One run cycles the bisect ladder itself, 300 composes a
  stage, logging each: [4 the stack alone, 5 the layers alone, 6 the sprites alone, 7 the elements alone,
  3 all the draws together]. The last `hd_2d_gl diag: stage N` line before the fault names the part (all
  stages dying = the common preamble: the clears / RT binds / descriptor set). tls-check PASS, deployed
  **md5 46a1d81a**, the ini set to `hd_2d_gl = 8`, card ejected. ONE ~5-minute run answers it.

## 1 Dec (night 11): the diag run never ran -- read_switch rejected "8"; parsed, built, redeployed
Filippo's 22:30 session: the settings line says `hd_2d_gl=off` -- read_switch takes only on/off/1/0, so the
"8" was rejected ("should be on or off") and the lever never fired (no raster/diag/fault lines in that boot;
the session ended at frame 12180 without the raster path ever running). MY parse bug: the hd_2d_gl branch now
takes `diag` (or "8") before read_switch. tls-check PASS, **deployed md5 383f8fbf** (46a1d81a kept as bak),
the ini now `hd_2d_gl = diag`, card ejected. The ladder run is genuinely armed this time.

## 1 Dec (night 12): the diag run HUNG the GPU at startup; the game restored for play
Filippo's 23:23 boot with `hd_2d_gl = diag`: the process froze at the first startup menu frame (scene 1,
frame 128) with stderr's tail wiped to zeros -- a GPU HANG, not a fault: the queue never completed and never
errored (the previous field faults at least fell back; this wedged the whole app, power-button shutdown).
The ladder's stage 1 is the STACK DISPATCH ALONE -- so the hang is in the stack's own bindings, at a MENU
frame (element-free -- the field fault was at the DRAWS before the stack ever ran). Two distinct failures:
the draws' uniform-bind desync ([b197:984]) in the field, the stack's hang at startup -- both mine.
- **The card restored for play**: khdays.nro back to the proven 8f340e93 (D-pad fix + camp log + the FPS
  split lever, no raster path), `hd_2d_gl = off`. Nothing experimental runs.
- Next session's plan, offline first: (1) audit the stack dispatch's bindings against the ONE proven
  multi-image compute in the tree -- compose2d's texcache path binds a single buffer-texture, my dispatch
  binds EIGHT LoadStore images, unproven on this queue; (2) bisect the stack's image bindings on hardware
  (stage ladder v2: out image alone -> +layers -> +sprites -> +atlas), the mirror of the draw ladder; (3) the
  draws' desync ([b197:984]=0x21, a constbuf-bind method shifted) separately -- prime suspect the clear macros'
  shadow-ram/MME dance, never before run on this queue; consider replacing dkCmdBufClearColor with the quads'
  own way (a full-screen quad with blend One/Zero) to avoid the macro machinery entirely.

## 1 Dec (night 13): the CLEARS replaced by one quad -- the prime suspect eliminated (build 3893caaa)
The one mechanism common to EVERY failing mode, never before run on this queue: dkCmdBufClearColor /
ClearDepthStencil -- shadow-ram control flips plus an MME-macro invocation per clear, seven times a frame.
A pusher desynced by them produces exactly both symptoms: garbage method writes in the field (the
[b197:984] = 0x21, a constbuf-bind word landing at a shifted address) and a wedged queue at startup.
- **gl2d_clear.vert/frag.glsl (new, trivial): ONE full-screen quad, clip z = 1.0.** clear_targets now
  binds ALL SEVEN colour targets plus the depth at once, blend (One, Zero) x 7 (a real 7-state array),
  depth Always with writes on: the same draw writes the zeros everywhere AND the depth's 1.0. The viewport
  covers the fold atlas' eight-block height (the smaller targets clip the overshoot). No macros, no
  shadow-ram -- only the proven quads-kind commands.
- tls-check PASS, NRO md5 **3893caaa** (the diag ladder still inside for the next round if this was not
  it). The card was NOT mounted at build time: to deploy when it is -- copy the NRO, set `hd_2d_gl = ab`,
  and the run protocol is the plain gate again (field ~2 min, menu ~2 min, watch the odd turns).

## 1 Dec (night 14): the quad clears did NOT fix the field fault; ladder v2 (clear-alone first) deployed
The 23:36 `ab` run: SAME `[b197:984] = 0x21` with the clears now a plain quad -- the macro/shadow-ram
machinery is exonerated (though it may still explain the earlier STARTUP hang; that symptom has not
reproduced since). Static exoneration so far: Z24X8 (replaced), the clear macros (replaced), the RT bind's
emission (library-plain methods), the depth-image pattern (native3d's own). The fault remains a
constbuf-bind write landing at method 0x984 instead of the library's 0x924 -- a deterministic 0x60 shift of
the method address on the first raster frame.
- **Ladder v2 deployed (md5 3e7c42e1)**: `hd_2d_gl = diag` now cycles SIX stages, the sharpest first:
  9 the clear quad ALONE (the MRT-7 bind -- the one command nothing in the port ever did before),
  then 4 stack alone, 5 layers, 6 sprites, 7 elements, 3 all draws. The first stage whose log line
  precedes the fault names the part; all stages dying = the common preamble only. ~50 s a stage in
  the field.

## 1 Dec (night 15): the ladder VERDICT -- the stack dispatch is the killer; its image-binding bisect armed
Filippo's 23:42 diag run finally spoke: **stage 1 (the clear quad / MRT-7 bind) CLEAN for its whole 300
composes, stage 2 (the stack dispatch alone) killed it** -- no fault dump this time, the app just died:
a HANG, matching the old startup hang (whose old-ladder stage 1 was also the stack alone). So the draws
and the MRT bind are exonerated; everything converges on the stack dispatch's own bindings. Checked and
cleared meanwhile: per-warp scratch (all 2048, identical), the flat image/buffer binding overlap
(compose2d's own GLSL has the same), dkMakeImageHandle, the descriptor slot mapping (mine matches
compose2d's proven pattern to the letter).
- **The stack-binding bisect armed (md5 66246ebd, `hd_2d_gl = diag`)**: four stages INSIDE the dispatch:
  10 every image binding pointed at the out screen alone, 11 the out + the four layers, 12 + the sprites,
  13 everything real. If 10 dies it is NOT the images (the dispatch/SSBOs themselves); if only a later
  stage, that exact binding. ~50 s a stage, ~4 min in the field.

