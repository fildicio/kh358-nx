# PICFULL_REPORT -- `pic_full_fast = off|on|ab`: the picture's lower-screen and image tiles leave the generated shader

14 Dec 2026, branch lever-picture-full. Evidence: `sd-1214-run48.log` (hardware). No hardware claims below.

## Where the 7.2 ms goes (evidence)
- Gameplay windows (about 40 of the 75 `picture_fast` windows): **full = 178-200 tiles a picture, 7.0-7.6 ms (about
  0.039 ms a tile)**; lean 0.9 ms, walk 2.3 ms, slim 0.0 ms. Their `pic_block` line is always `animated 0, pieces 0,
  flag 0, lower 90, image 130-170`. The full tiles are held by **only** KOF_LOWER (0x1) and/or KOF_IMAGE (0x10000).
  The 3D and unnamed flag bits never block in gameplay; the animated-picture windows (pieces = all 1032 tiles) are a
  different case and stay as they are.
- What the full shader does per texel that the slim does not: nothing in the maths. `onescreen.comp` pays ~10 KB of
  shared memory a group (tile shape/piece/key caches), barriers and spills, so few groups are resident (PIC_REPORT:
  the same tiles took 4.8 ms on the slim shader and 9-11 ms on the generated one). The piece walk it exists for is
  empty on these tiles (`pieces 0`).
- Why the tiles were blocked: rule (3) was added blind on 10 Dec ("when unsure, route to the generated shader"). The
  wrong-screen bug it chased was in fact the animated ground (rule 2, PIC_REPORT fix 3), so the lower-screen ban is
  conservative. The image ban (11 Dec, HP gauge drew as nothing on hardware) is a hardware observation; I found no
  difference in the code (see Risks).
- Code check, slim vs generated for these two features: `image_at` is `nx_texel` slot reads on both, the image-group
  flush, native fade, `source_at`'s lower pick and `text_over` are the same text or the same maths (below).

## Changes (host side only; no shader touched)
- `port/host/switch/pic_fast.h`: the **li class** (`khdays_pic_li_tile`, `khdays_pic_li_needs_full`,
  `khdays_pic_full_fast_active`): a rest tile with no piece, not an animated picture's blocked tile, a readable list,
  every flag bit in (slim bits | lower | image) and at least one of lower/image. It is carved out of the old generated
  set; the slim's own set is unchanged (checked).
- `port/host/switch/onescreen_deko3d.c`: `split_tiles` stages li tiles and orders the rest as
  lean | walk | slim | **li** | full. The li tiles get their own dispatch of the **existing slim binary**
  (`rest` / `rest_na`, so no new shader), last, with params `AT_PARAMS_LI` (0x800: copy of AT_PARAMS, or of the flat
  copy for a folded animated picture, `split_full += split_slim`); the generated dispatch's `AT_PARAMS_SLIM` shift now
  includes li. The guard fact is re-derived from the tile (as the slim's): a bad li tile sends the whole rest back to
  the generated shader. Stamps: li is bucket 4 (+96 bytes), the "stamps read" bit moved to bit 5; stamps are taken when
  `picture_fast` or `pic_full_fast` is set. Needs `pic_fast` on (it is the slim's own sub-bucket).
- Setting `pic_full_fast = off|on|ab` (default off): `include/switch_sys.h` (field appended last), `profile_switch.c`
  (default appended last, template line, `settings: pic_raster=.. picture_fast=.. pic_full_fast=..` log line, parse),
  `compose2d_deko3d.c` (`khdays_switch_pic_full_fast_on`, `pic_full_fast == 2` in the `++lever_turn` gate list, ab line
  `khdays_onescreen_nx_pfull_log(khdays_pic_fast_ab_says(...))` naming the window that just ran).
- Log (every 300 pictures when `on`, every ab turn when `ab`):
  `pic_full_fast <on|off>: picture X ms each (N timed; lean a walk b slim c full d li e ms), tiles a picture: lean .. walk .. slim .. full .. li ..`.
- `tools/tests/picture_fast_test.sh`: its "last field/last entry" check now allows `pic_full_fast` after `picture_fast`.

## Expected saving (reasoning, not measured)
Nearly all ~185 full tiles of a gameplay frame become li tiles. The same tiles measured 4.8 ms on the slim against
9-11 ms on the generated shader (PIC_REPORT), roughly 0.5x, so the full pass should go from about 7.2 ms to about
3.5 ms: **about 3-4 ms a frame**, and the `li` column is the number to read. The ab windows (`pic_full_fast on/off`
pairs) will show the truth.

## Tests (host)
```
pic_full_fast_test.sh: PASS routing over every flag word, the sabotage build is caught
pic_full_fast_test.sh: PASS li-class math equals the generated shader's, the sabotage build is caught
pic_full_fast_test.sh: PASS nx_texel and text_over are the generated shader's text, source_at's pick the same
pic_full_fast_test.sh: PASS the ab gate, the just-ran label, the setting's place and log lines
picture_fast_test.sh: PASS the ab gate, the just-ran label and the settings' place
pic_fast_test.sh: PASS (plain passes, both sabotages caught)
shown2d_test.sh: PASS (plain passes, sabotage caught, the ab gate and the ab line wired)
```
`pic_full_fast_test.c`: every 18-bit flag word x pieces x animated x slim_anim x unreadable against a literal oracle
(6.3 M cases), li never touches the slim's set. `pic_rest_test.cpp -DPIC_FULL_FAST_CLASS`: the slim walk's own text
(compiled as C++) vs `port/gfx/onescreen.h` (the generated shader's source), 262 589 li-class texels (lower only
31 971, image only 49 896, both 32 729), 0 differences, both `ko_pixel_fast` and eager `ko_pixel`; sabotage
(`-DPIC_REST_SABOTAGE`, `-DPIC_FULL_FAST_SABOTAGE`) fails. The default `pic_rest_test` still passes.

## Shaders
**None new, none changed** (the reviewer need not rebuild shaders). The li dispatch reuses `onescreen_rest` /
`onescreen_rest_na`.

## Risks
- The 11 Dec hardware failure (slim drew the HP gauge/portrait images as nothing) is **not explained** by anything I
  could find: the math, the slot reads and the group flush match and are fuzzed. If it is a GPU/compiler effect in the
  slim binary, the li windows will show it (images missing in the `on` windows) and `off` is the old picture. Check
  the HP gauge and portraits first. The fuzz stubs the 3D and backdrop reads (both sides take the same stubs); the
  lower pick/text are covered by text comparison, not by pixels.
- ab windows of 300 frames move with the scene (the usual noise floor).
- Could not compile the Switch objects here (no devkitPro); `onescreen_deko3d.c`, `profile_switch.c` and
  `compose2d_deko3d.c` were checked by reading only. The reviewer's build is the first compile.

## Settings to try
`pic_fast = on`, `hd_pic_split = on`, `pic_full_fast = ab` (do not run several ab levers at once).

Commit: see `git log -1` on lever-picture-full.
