# FSRMASK — masked EASU grow (fsr_mask = off | on | ab)

One lever: the picture pass marks every output pixel whose final colour came from the 3D
layer; the present's final grow to the screen takes FSR 1's EASU + a light contrast-adaptive
sharpen on the marked pixels and the plain bilinear (what the present always used) on the
rest. FSR-sharp 3D, no ringing on the 2D, HUD or text. One pass, one method all frame — no
per-frame method switching, no flicker when an `ab` turn flips the lever. Sizes are today's
(hd_scale 3 handheld / 4 docked); the failed `fsr3d` lever's code is left in place, unused.

## Design

**The mark (the picture side).** `port/gfx/onescreen.h` grows a `KO_MARK3D(v)` seam (default
`((void)0)`, so the C tests and every consumer of the header are unchanged) and marks:
- the ground where the 3D shows (`x3d` bit 24), the backdrop elsewhere;
- a `KOF_3D` shape showing the 3D (a dimmed 3D still counts as the 3D's);
- an `over2d` 3D covering the texel whole (alpha 31) where the 3D shows;
- 0 for every 2D shape texel, every see-through/weight mix, every image-group composite
  (`through < 1`), and **all** `ko_over3d` K-mixes (a refinement marking the colour-0/dim
  K-mix cases was tried and reverted: `ko_pixel_at`'s tap-average path marks 0 for the same
  pixel, and passes must agree or the mark would flicker as tiles move between passes).

The rule is identical in every pass that can draw the pixel: `onescreen.comp` (generated),
`lean`, `lean_na`, `piece`, `walk`, `walk_na`, `rest`, `rest_na` (hit-kind rule), `ovrec` and
`ovrep` (`ov_texel`: bit 24 and `t0==t1==t2==0` and kx/ku the plain way — safe exact compares,
0/1 survive the 13-bit pack round trip), and `picquad.frag` (pic_raster: ground quad marks
bit 24, shape quad marks 0 — its replace blend makes alpha final).

**The carrier (why alpha).** The picture is RGBA8 and its alpha was always a constant 1.0;
every downstream present shader discards alpha. So the alpha byte carries the mark — no
extra image, no extra pass, ~zero cost.

**The masked grow (the present side).** `present_fsr_mask.frag.glsl` (new, modelled on
`present_easu.frag.glsl`): per output pixel it reads the mark at the nearest source texel
(`floor(uv * textureSize)`), takes EASU + a light RCAS where marked and the plain
`texture()` bilinear (the same linear sampler) elsewhere. The light RCAS is the
`native3d_pack_dyn_sharp.comp.glsl` 5-tap contrast-adaptive unsharp (RCAS's idea), bounded
to the four source texels' own min/max — it cannot ring either. The host binds it in place
of EASU only where the picture is grown (the `upscale = fsr` gate), when
`khdays_switch_fsr_mask_on()`, the picture carries marks (`khdays_onescreen_nx_picture_marks`:
a pic_quads picture's alpha is the over blend's coverage and cannot carry marks — its grow
falls back to plain), and the staging slot is not 4 (frame_gen's generated frames: their
alpha is LSFG's output, not marks — forced plain).

**Fallbacks and caveats (documented at the sources):**
- pic_quads pictures: plain grow (above). `picquads.frag`/`picquads_bright.comp` keep alpha 1.
- frame_gen LSFG feed: the raw `dkCmdBufCopyImage` now copies marked alpha into LSFG's input.
  Reasoned safe (games ship garbage alpha; the generated frame's alpha is discarded at
  present and slot 4 forces plain grow) — **unverified on hardware**.

**Timing.** The present's existing `reportCounter` pair wraps exactly the picture draw; its
delta (/614400 → ms) is bucketed per staging slot by the way that draw grew (`grow_masked`),
so `khdays_present_fsr_mask_take` gives the upscale pass GPU ms mean on vs off for the
window line. The frame's total is the existing timeline span (2D start → picture end),
accumulated alongside.

**ab + the window line.** `fsr_mask = ab` flips with `lever_turn` bit 0 like the other ab
levers (the `++lever_turn` gate in `compose2d_deko3d.c`), and before each flip logs:
`fsr_mask: <on|off> window, upscale pass GPU ms mean <on> vs <off>, the frame's total GPU ms mean <n>`.

## Files

- `port/gfx/onescreen.h` — `KO_MARK3D` seam + the marks (the shared model, source of truth)
- `port/shaders/onescreen.hlsl` + generated `onescreen_cs.h` / `onescreen.comp.glsl` (regenerated,
  byte-stable roundtrip validated) — the generate-shader route's marks
- `port/switch/shaders/onescreen_{lean,lean_na,walk,walk_na,rest,rest_na,ovrec,ovrep,piece}.comp.glsl` —
  the hand-written variants' marks (same rule, line for line)
- `port/switch/shaders/picquad.frag.glsl` — pic_raster's marks; `picquads.frag.glsl` — comment
  (no marks possible; alpha stays 1)
- `port/switch/shaders/present_fsr_mask.frag.glsl` — NEW: the masked grow (EASU + light RCAS | bilinear)
- `port/switch/CMakeLists.txt` — the new dksh rule
- `port/host/switch/present_deko3d.cpp/.h` — shader load/bind, the masked block + gates, the
  per-slot timing buckets, `khdays_present_fsr_mask_take`
- `port/host/switch/onescreen_deko3d.c/.h` — `khdays_onescreen_nx_picture_marks` (the pic_quads fallback)
- `port/host/switch/onescreen_switch.c` — the frame's total accumulator + `khdays_fsr_mask_window_say`
- `port/host/switch/compose2d_deko3d.c` — `khdays_switch_fsr_mask_on`, the ab gate, the window call
- `port/host/switch/include/switch_sys.h` + `profile_switch.c` — `fsr_mask` appended after
  `hd_pool_mb` (struct, initializer, `off|on|ab` parse, ini template, settings log)
- `tools/tests/fsr_mask_test.c` / `tools/tests/fsr_mask_test.sh` — NEW tests (below)

## Tests

`tools/tests/fsr_mask_test.sh` (PASS):
1. **CPU model** (`fsr_mask_test.c`): the mark on a picture with a 3D region and a 2D HUD
   region (ground 3D / backdrop / plain shape / KOF_3D / dim KOF_3D / over2d 31-16 / image
   composite), and the masked grow: on a checkerboard-3D + striped-HUD picture every output
   pixel equals EASU + the light RCAS on the 3D region and the plain bilinear on the 2D
   region (a vacuity check: EASU must differ from bilinear somewhere on the 3D region).
   The **"mask ignored" and "mask inverted" sabotages both FAIL the check** (run inside).
2. **Wiring**: struct field after `hd_pool_mb`, initializer, `off|on|ab` parse, ini template,
   settings log, `fsr_mask == 2` in the `++lever_turn` gate, the ab reader on `lever_turn & 1`,
   the window line's format, the take API.
3. **Binding audit** (the prior failure mode — GPU levers that passed CPU tests but drew
   nothing): every changed shader against what the host binds — image bindings and formats
   against the host's `describe()` order (r32ui/rgba8 per slot 0-7), buffer/sampler slots in
   the bound ranges, one `local_size` across the compute passes, the mark reaching the
   `out_picture` store's alpha in every marked pass (the generated shader's SSA store
   included), `present_fsr_mask.frag`'s bindings identical to `present_easu.frag`'s, and the
   host's masked block (shader pair, pushed Grow uniforms, `slot != 4` frame_gen gate, marks
   getter, per-slot timing buckets, the dksh rule).
4. **Audit sabotages** in tree copies, all caught: a moved sampler binding, the `slot != 4`
   gate removed, a changed image format.

Existing tests — **all PASS** on the committed state (the "proven shader" guards read
HEAD; this lever is the change they guard against, so they run on the new HEAD):
`pic_overlay_test`, `pic_fast_test`, `pic_piece_test`, `fsr3d_test`, `hitch_vram_test`.

## Build

`bash scripts/build-switch.sh` — **exit 0**:

```
tls-check: PASS, 305 thread-pointer call sites, the probe's pair present
dksh-check: PASS, 94 modules, all headers sane, no unproven driver constbufs (...)
bindings-check: PASS, 7 shader stages audited, every declared binding has its emitter call
diag-hooks-check: PASS
```

Build-environment note (not a repo fault): `dksh: compose2d_split_empty.comp` first failed
with `uam` dying silently — it was OOM-killed (exit 137) in the 7.75 GB Docker VM under
full-build parallel load, aggravated by an orphaned test container left inside the VM.
The shader source is byte-identical to one that built in another worktree the same day;
with the VM cleared the build passes clean.

## Unverified on hardware

- The masked grow's picture quality and its GPU ms (handheld must keep 30 fps; the shader
  is EASU's 12 taps + a 5-tap sharpen on marked pixels only).
- The mark's fidelity on real game frames (the model's shapes are synthetic).
- LSFG input alpha carrying marks (reasoned safe, above) — the frame_gen caveat.
- The ab window line's numbers (`upscale pass GPU ms mean ... (on) vs ... (off)`).
