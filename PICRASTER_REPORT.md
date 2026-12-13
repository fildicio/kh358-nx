# PICRASTER_REPORT -- `pic_raster = off|on|ab`: the picture pass's lean tiles drawn as GPU quads (step 1)

13 Dec 2026. Task (evidence/PLAN.md step 1): replace the picture pass's per-texel shape-list walk (11.6 ms a
picture at scale 3 on hardware, evidence/run-1213-latest.log) with GPU rasterised quads behind a new lever,
byte-identical off, targeting 3-5 ms. This step lands the plain class end to end: the **ground quad** over the
whole picture plus **one quad per unique plain shape of the lean tiles** (no flag but KOF_LOWER, no keys, not
shrunk, over2d 0 -- `split_tiles`' lean class), then today's compute dispatches run after and overwrite the
walk/rest/generated tiles. Every pixel is quad-covered before the compute runs (the ground first), so no kept
pixels (the GHOST lesson). Tutorial and movie scenes keep today's pass whole (`KhdaysOneScreenDraw.no_quads`,
set at the `onescreen_switch.c` call site from `p->situation.tutorial || movie`).

## New shader sources (RULES: declared here, registered in `port/switch/CMakeLists.txt` `KHDAYS_GPU_SHADERS`)

| Shader | What |
|---|---|
| `port/switch/shaders/picquad.vert.glsl` | one 6-vertex quad a record: reads the records (shape index + rect) from the lists buffer through the `Base` uniform (quads2d.vert's pattern), outputs `flat out uint shape` + the destination texel `ds` (clip math in output texels, the pre-inverted y quads2d/native3d prove) |
| `port/switch/shaders/picquad.frag.glsl` | the lean compute's per-pixel algebra **verbatim** (onescreen_lean.comp's lines 73-407: div_pow2, ko_round, ko_taps, source_at/keyed/image, ko_rule, ko_ground) with a quad `main`: `imageLoad` on the SAME image descriptors as the compute (bit-identical reads), `discard` outside the rect or at alpha 0, `ko_rule(result, lower?1:0, ...)`; ground record = `ko_ground`'s `under` (over2d 0: `under == got & 0xffffff` at alpha 1, pinned in the design doc) |

No existing shader source was touched. The architect rebuilds shaders once per step (the .dksh headers the C
includes are `scripts/gen-dksh.py` output). No new port/ .c/.cpp file; `port/switch/CMakeLists.txt` changes by
one line (the two stages' registration).

## Files changed

| File | What |
|---|---|
| `docs/ai-tasks/pic-raster-design.md` | step 0 (committed) + section 7: the PLAN ADDENDUM's pack-removal answer (design only, not implemented) |
| `port/gfx/onescreen_raster.h` | NEW: `khdays_onescreen_raster_records` (ground + unique lean shapes, the list backwards -- "the last replace standing" IS the walk's first-shown break), the quad path's CPU model `ko_raster_pixel_at`, `-DPIC_RASTER_SABOTAGE` hooks |
| `port/switch/shaders/picquad.vert.glsl`, `picquad.frag.glsl` | NEW: the two stages above |
| `port/host/switch/onescreen_deko3d.c` | the records' build after the split words (the shapes' SSBO covers them, `shape_bytes` grows), the quad draw (render target = `nx.picture[slot]` with `UsageRender` layout, quads2d's draw state, `DkQueueFlags_Graphics`, TILED barrier before the compute overwrites), the lean dispatch skipped when the quads drew, `picquad` load at `open_nx`, `pic_raster` window counters + `khdays_onescreen_nx_raster_log` |
| `port/host/switch/compose2d_deko3d.c` | `khdays_switch_pic_raster_on()`, `pic_raster == 2` in the `++lever_turn` gate (the ab lesson), the post-flip line |
| `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c` | the `pic_raster` setting: default 0, `off\|on\|ab` parse, the settings.ini text, the settings log |
| `port/host/render/gfx_render.h`, `port/host/switch/onescreen_switch.c` | `no_quads` field + its tutorial/movie assignment |
| `tools/tests/pic_raster_test.c/.sh`, `tools/tests/pic_raster_ab_check.sh` | the host tests below |

## Tests (host, no game data, no GPU)

- `tools/tests/pic_raster_test.sh` -- **plain PASS**: the walk (`port/gfx/onescreen.h` `ko_pixel_at`) and the
  quad model agree at **440,320 fuzzed texels** (every KOF kind that may enter the records: KOF_LOWER on/off,
  the 3D's shown/hidden word, all five `ko_rule` forms, both masters, both `KO_X3D`/`KO_BACKDROP` laziness
  modes), the edges inclusive at 8 pinned texels, and the **GHOST scenario** (a plain box moving over frames
  then vanishing -- rebuilt records each frame, 38,528 texels, bit-for-bit: the box's texels fall to the
  ground the frame it goes). **Sabotage caught**: `-DPIC_RASTER_SABOTAGE` (the records forwards instead of
  backwards; an invisible texel drawn instead of the discard) FAILs exit 1.
- `tools/tests/pic_raster_test.c` `test_records`: the build itself -- ground first, the lean tiles' plain
  shapes once each (a shape over two tiles dedupes), piece ids never, room-too-small answers 0.
- `tools/tests/pic_raster_ab_check.sh` -- PASS: `pic_raster == 2` in the `++lever_turn` gate, the post-flip
  line labels the window that JUST ran (`khdays_pic_fast_ab_says`'s inversion), the tutorial/movie guard both
  sides, `settings.pic_raster = 2` parsed.

## The ab line (PLAN step 1's log)

`pic_raster on|off: picture X ms, quads N, compute tiles M` per 300-picture window, printed after the flip
(the window that just ran's label): `picture` is the stamps' own GPU time a picture (the ab pair's whole
comparison), `quads` the records drawn, `compute tiles` the walk/rest tiles the compute dispatched over them.

## settings.ini line to enable (hardware A/B)

```
pic_raster = ab
```

## What is NOT in step 1 (by design)

- The walk and generated classes stay on today's compute (the records' class is the lean tile's plain shape
  only); `test_walk_parity`'s model proves the semantics before the next step widens the class.
- Shrunk (ko_taps), keyed, flagged, KOF_IMAGE, KOF_NATIVE_FADE, mirror/repeat shapes never enter the records.
- The PLAN ADDENDUM's pack removal (native3d_deko3d.c:1695-1705, 3.1-6.5 ms): answered in design doc section
  7 -- feasible as per-fragment algebra from the 6 native targets, but finish3d shares the packed words and
  the rules forbid editing the native draws' shaders, so it is a separate lever-sized step, not this one.
