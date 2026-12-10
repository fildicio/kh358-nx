# dyn_res_sharp report (branch lever-dynres, on 718bec23)

## What changed (one new shader, the proven ones untouched)
- `port/switch/shaders/native3d_pack_dyn_sharp.comp.glsl` (new): `native3d_pack_dyn.comp.glsl` copied (uam takes
  no defines; edit both alike) + `sharp()`: the pack's bilinear sharpened by a 5-tap contrast-adaptive unsharp
  (RCAS's idea) -- the four drawn corners the pack already loads are the taps (no more image loads), pushed toward
  their centroid, less where the block's contrast is high (no halos on hard edges), clamped to the corners' own
  range (bounded). Fused in the same pack pass: no extra pass, no barrier, no per-pixel EASU 12-tap; the colours
  alone in mediump (half precision where uam allows). ~20 FLOPs over bilinear, the budget's +1.5 ms.
- `dyn_res_fsr = sharp` (settings.ini): off = bilinear (default, unchanged), on = EASU as before, sharp = the new
  one. profile_switch.c `read_fsr` (0/1/2), switch_sys.h's field doc, native3d's `pack_dyn[3]`, raster3d's frame
  field and the log's ` (sharp)` marker like ` (fsr)`.
- `dynres.c` `khdays_dynres_sharp`: the same sum in plain C -- the shader's proved reference.

## Tests (host, tools/tests/dyn_res_sharp_test.c; no GPU)
- PASS: identity on flat areas; every colour bounded inside the four corners' own range (and 0..1); the 2.0x-
  from-3.0x test image's step edge comes out less blurry and steeper than bilinear with the plateaus untouched;
  the same centre is corrected less on the higher-contrast block (contrast-adaptive, the shader's gain).
- `-DDYN_RES_SHARP_SABOTAGE` (drops the clamp) FAILs (4937 failures, exit 1). dynres_test and dyn_res_min_test
  still PASS against the changed dynres.c.

## settings.ini A/B (against sd-1210-1903-dynres.log and sd-1210-1907-fsr-nopicfast.log)
- A: `dyn_res = on`, `dyn_res_target = 31`, `dyn_res_min = 2.0`, `dyn_res_fsr = sharp`
- B: the same with `dyn_res_fsr = off` (the bilinear pack, ~3 ms) and `dyn_res_fsr = on` (EASU, 10.1 ms)

## Log lines to read
- `settings:` line's `dyn_res_fsr=sharp` (the parse) and the `dyn_res:` line's `pack %.2f (sharp)` (the pack's
  ms): the win keeps the 3D's ~16 ms at 2.0x with the pack near bilinear's 3 ms (budget: <= 4.5), not EASU's 10.1.

## Risks
- mediump can shift a colour 1/255 against the CPU reference (invisibly; the clamp holds either way).
- The budget is by instruction count; the hardware A/B above is the measurement.
- Per-channel gain: an extreme colour-only edge sharpens per channel (bounded; seen only on synthetic edges).
