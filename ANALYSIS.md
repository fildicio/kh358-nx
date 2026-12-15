# Busy scenes: where the GPU time goes (sd-1215-run65.log, 293 windows of 300 frames)

GPU timeline per drawn frame (`hd: the GPU's own timeline`), grouped by `pic_block` (animated tiles a picture):

| group | windows | 2D ms | 3D ms | picture ms | 2D start to picture end |
|---|---|---|---|---|---|
| animated picture (>500 tiles reached by pieces) | 22 | 28.1 | 3.9 | **20.3** | **49.5** |
| animated, few tiles (1-500) | 7 | 18.5 | 12.1 | 11.6 | 33.1 |
| not animated, picture >= 9 ms (gameplay / HUD, image + unreadable tiles) | 195 | 13.1 | 14.1 | 11.0 | 31.4 |
| not animated, picture < 9 ms | 69 | 11.8 | 12.5 | 5.1 | 24.4 |

(4658 of 60050 logged frames are in the animated group; they are the only ones far over the 33.3 ms budget, 49-60 ms.)

## Animated windows (the worst)
- 1032 of 1032 tiles are reached by a piece (`pieces 1032`), `0 shapes` in the picture, 0% plain tiles, `rest 1032`:
  the whole picture is the generated shader (onescreen.comp, ~42000 lines, every piece walk inlined 7 times).
- Picture 23.0-23.2 ms every frame, flat across 9 windows (the pieces change; pic_overlay says `animated 1032.0`
  fallback, replayed 0.0%). With no shape in the picture every texel is: flat word, the tile's pieces over it
  (animated_at), the 3D over that, the brightness rule -- exactly onescreen_lean.comp's work with a different ground.
- 2D at the same time is 22-37 ms (the compose ran 26 of 300 frames, reuse2d skipped the rest), not this task's.
- Pieces change but the picture is a pure function of (pieces, 3D, global): a per-tile cache would need a "3D unchanged"
  proof the port does not have (no 3D serial), so the lever is the cheaper pass, not a cache.

## Non-animated busy windows (the 32.4 ms ones)
- `pic: lean 537 walk 203-293 rest 292-492 tiles`, picture 8.8 (overlay on) vs 11.6 (off): the overlay already takes
  ~2.8 ms. What is left: `unreadable 120-152` tiles a picture, `flags 40-72`, recorded because `2d_whole 100-157`.
- "unreadable" was mislabeled: ov_plan read an image shape's words 14/15 (KO_KEYS = replacement id, KO_KEY_COUNT = group,
  gfx/onescreen.h KOF_IMAGE / KOF_NATIVE_FADE) as colour keys, found them out of the key buffer, and called the tile
  unreadable BEFORE the flag test. pic_block says `image 154-202` tiles: the same tiles. They are KOF_IMAGE tiles
  (KH2 HUD HD images), blocked by the flag, ~15-20% of the picture. Fixed in the census (see REPORT.md); not a speed change.
- `2d_whole` (compose wrote an unknown place): engine A `whole because: other 102` of 248 composes, engine B `other 105`.
  Those are 2D-side (gpu2d_dirty's classification), outside this task and the pic_quads/fsr3d work.

## Ranking
1. Animated picture pass: 20-23 ms x 4658 frames -> the lever (pic_piece_lean).
2. Image-flag tiles in busy non-animated frames: ~150 tiles a picture on the generated shader; needs the image fetch in
   the overlay passes (a shader change measured on hardware first); census fixed so the next log names them.
3. 2D `other` whole composes: not touched.
