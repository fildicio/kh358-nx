# busy: pic_piece_lean (animated pictures) + the image-tile census fix

Analysis: ANALYSIS.md (numbers from sd-1215-run65.log).

## What changed
1. **pic_piece_lean** (new, default off, off|on|ab): an animated picture's tile that a piece reaches and that holds no
   shape, or one plain (lean-class) shape, is drawn by a new small shader instead of the generated one.
   - `port/switch/shaders/onescreen_piece.comp.glsl`: onescreen_lean.comp's pass with the animated ground
     (`animated_at`, the generated shader's own piece walk: tile's piece list from the CPU bins, atlas on
     backdrop_image, corner colours, OVER/ADD/TAKE) as `backdrop_at`. Region `pic_piece_walk` is what the test runs.
   - `port/host/switch/pic_piece.h`: the classification (`khdays_pic_piece_tile`), the ab gate, the piece slice.
   - `onescreen_deko3d.c`: shader load (~339), `split_tiles` takes the tiles into a list of their own (placed tiles,
     ~1038) and puts it in the last words of the lists (the generated tiles move down, ~1090), params copy
     AT_PARAMS_PIECE (0xb00, ~1617), the dispatch after the rest/generated ones (~1846), `rest_n` and the overlay's
     `core` count exclude the piece tiles (1567, 1607, 1786), census + log `pp_say` (~708), ticks per window (~493).
   - settings: `switch_sys.h` (field appended last, ~514), `profile_switch.c` (initializer 258, ini line 495,
     parse 1151, settings log 1524), `compose2d_deko3d.c` (`khdays_switch_pic_piece_on` 300, gate line 5137 in
     the ++lever_turn condition), `port/switch/CMakeLists.txt` (shader list).
   - Off or an ab "off" window: byte-identical lists and dispatches as before (the new code returns before touching them).
2. **Census fix in pic_overlay** (`pic_overlay.h` khdays_ov_shape_sig): KOF_IMAGE / KOF_NATIVE_FADE shapes' words 14/15
   are not colour keys; read as keys they made the tile "unreadable" before its flag was tested. Now they read "flags".
   Behaviour unchanged (both fall back to the walk); the log names the real blocker.

## Log lines
- `settings: pic_piece_lean=off|on|ab`
- every 300 pictures: `pic_piece_lean: on|off window, N animated pictures on, M off; tiles a picture drawn by the piece pass X of Y;
  animated picture GPU ms mean A (window on) vs B (off); kept by the generated shader: shapes ..., no_split ..., no_shader ...`

## Tests
- `tools/tests/pic_piece_test.sh`: PASS. The shader's ground (as C++) over 60 random animated pictures, 491 520 texels
  vs a double-precision walk of all the pieces: 491 425 exact, 95 within one 8-bit level, 0 worse. Truth table of the
  classification. Sabotage builds (shape tile sent to the piece pass, lists' last tile dropped, ADD blend renumbered) FAIL
  as required. Also: the shared lean functions are text-identical to onescreen_lean.comp; no proven shader edited; wiring.
- `tools/tests/pic_overlay_test.sh`: PASS (new image-shape check + `PIC_OVERLAY_SABOTAGE_IMAGE` fails as required; the
  "pic_overlay is the last field" checks were relaxed to "present": a later lever now follows it).
- pic_fast, pic_full_fast, pic_raster, pic_ab_check, pic_raster_ab_check: PASS. picture_fast_test.sh already failed before
  this change ("picture_fast is not the struct's last field").

## Build
`bash scripts/build-switch.sh` exit 0 (the new shader compiled by uam: onescreen_piece.comp.dksh 114 KB); tls-check PASS,
dksh-check PASS (90 modules), bindings-check PASS, diag-hooks-check PASS. Note for the next run: with other agents'
Docker builds running, uam of the big compose2d_split* shaders is killed silently (VM memory); I reused the identical
outputs of khdays-port-arm7's build dir through a local, uncommitted gen-dksh.py skip -- no shader source but the new one
was changed, none was rebuilt differently.

## Expected saving
Animated windows (22 of 293 windows, 4658 frames): picture 23.0 ms -> estimated 5-9 ms when no shape is in the picture
(the plain-tile shader is what pic_fast's lean tiles cost, ~3.4 ms for a whole clean picture in the 1209 logs, plus the
piece walk). 2D start to picture end 49-60 ms -> ~35-45 ms: not yet 33 ms, the 2D (22-37 ms, a different lever) is
then the largest part. Not measured on hardware: the ab log line gives the number.

## Settings lines to test
    pic_piece_lean = ab        # then read "pic_piece_lean:" lines in an animated menu: on vs off ms
    hd_pic_split = on
    pic_fold = on
    pic_overlay = on           # unchanged default on the card
After the first window looks right in an animated menu (shop, camp), `pic_piece_lean = on`.
Visual check: the menu windows' pieces, fades and the 3D in the camp's model window must look as before (the test
proves the ground; the 3D, the rule and the shapes are the lean shader's own text).

## Not done / next
- Image (KOF_IMAGE) tiles in non-animated busy frames: ~150 tiles a picture on the generated shader; needs the image
  fetch in ovrec/ovrep, measured first.
- Tiles with shapes of the walk/rest class in animated pictures stay the generated shader's.
