# hd_hw_tex report (branch wip-hwtex2, on test-tex 386d506c)

## Built
- `hd_hw_tex = off|on|ab` (default off). On: native 3D HD polygons whose picture has an image read it with the
  texture unit (bindless `texelFetch`), instead of native3d_hd.frag's software fetch and BC decode.
- hd_deko3d.c: HD pictures as tiled DkImages (RGBA8/BC1/BC3 + mips), GPU-copied from the HD buffer;
  reusable API `khdays_hd_nx_image`, `khdays_hd_nx_images_record`, `khdays_hd_nx_image_handles`.
- New shaders only: native3d_hd_hw.vert, native3d_hd_hw.frag, native3d_hd_hw_early.frag.
- Commits: 8b9ee23d (images + plan + test), 5fcdc61b (shaders), 73b776a6 (flag + integration), then docs.

## Proof
- `tools/tests/hd_hw_tex_test.c`: PASS (0 failures). With `-DHD_IMAGE_PLAN_SABOTAGE`: FAIL (38976), exit 1.
- `tools/tests/native3d_sort_test.c`: PASS (KEY_HW = bit 23 is new).
- Build: `tls-check: PASS`, `dksh-check: PASS, 80 modules`, `Built .../khdays.nro`. The 77 existing .dksh are
  byte-identical to test-tex's (shasum).

## settings.ini
```
hd_3d_slim = on
hd_texcache = on
hd_hw_tex = ab
```
(`hd_3d_cache = on` also works instead of `hd_texcache`; `gpu3d_probe` must be off.)

## What to read in present.log
- `settings: ... hd_hw_tex=ab`
- `hd_hw_tex: the 3D's replacements as images: 256 MB for them` (once; "off" lines mean it gave up)
- every 300 frames: `gpu3d: the GPU's own time (hd_hw_tex ab: on|off): native X (draws Y ...)`; compare draws.
- `hd_hw_tex: N images, X of 256 MB, C copies (M MB) in 300 frames; HD polys H by the texture unit, S by the
  software shader`. S should be small (only hd_rgb16 565 pictures); many restarts = the block thrashes.

## Look differences
- BC1/BC3: hardware interpolation rounding (±1 colour level). Everything else identical (same texel, lod,
  wrap/clamp, alpha-weighted filtering after the fetch). hd_rgb16 565 pictures keep the software path.

## Risks
- Bindless handles proven only in uam's output, not yet on hardware (fallback: per-draw dkCmdBufBindTextures).
- Copy-engine source alignment: BC1 levels start 4-byte aligned.
- New copies cost a full barrier in that frame (none when nothing is copied).
- Working set > 256 MB restarts the block (logged); pictures without room use the software shader that frame.
