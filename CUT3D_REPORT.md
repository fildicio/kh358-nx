# CUT3D report -- the `gpu3d_trim` lever (3D + picture-pass GPU cost)

Branch `lever-3d-cut`, six commits (`ee6089ec` .. `4c132148`), per `evidence/TASK.md` +
`evidence/PLAN.md`. The lever: `gpu3d_trim = off|on|ab` in settings.ini. A frame whose 3D inputs
(or picture inputs) are **byte for byte** the kept frame's skips its pass and keeps the last
pixels; anything that cannot be proven equal runs exactly as before. **Off is byte-for-byte today**:
the guard is only consulted when the lever is on, and the counters it always keeps cannot touch a
pixel.

## Measured before (step 0, `docs/ai-tasks/3d-profile.md`, committed alone)

11 Dec, 460 MHz, 543 windows x 300 frames (`evidence/run-1211-baseline-460mhz.log`):

| pass | GPU cost per frame |
|---|---|
| 3D native (draws 6.02 + pack 4.21 + compute 1.14 + finish 0.20) | **10.35 ms** |
| skinning (23 meshes, ~3924 verts) | 0.56 ms |
| picture pass | **10.80 ms** (median) |

3815 polys in 94 draws per frame; `frame_skip` evidence says ~32% of pictures are whole-frame
repeats. The success bar (PLAN.md): **>= 2 ms saved per frame in ab windows**.

## Expected gain and how to read it

A kept frame saves the whole 3D pass **and** the whole picture pass: **~21 ms** minus the guard's
memcmps (~0.2-0.5 ms on a large list). The bar is met when ~10% or more of the frames in a window
are kept (menus, dialogue, still cameras: the list and the picture are then identical for many
frames at a time; a moving scene keeps little and costs nothing extra).

Run with `gpu3d_trim = ab` (settings.ini line below), then read, per 300-frame window:

```
gpu3d_trim: on, 3D kept 214 of 298 frames, picture kept 231 of 288 (CUT3D)
gpu3d_trim: off, 3D kept 0 of 300 frames, picture kept 0 of 300 (CUT3D)
gpu3d: the GPU's own time: native ... compute ... finish ... ms each
pic: the GPU's own time for the picture ... ms each
```

The `gpu3d_trim:` line prints **after** the flip with the label of the window that **just ran**
(the inverted-label idiom, `file_cache`'s rule). The gain = the `on` window's kept counts x the
`off` window's `gpu3d:`/`pic:` per-frame ms, and the same two lines in the `on` window should
show the per-frame ms down by the same. Windows alternate `on`/`off` every 300 frames and compare
pair by pair (`lever_turn`'s bit 0).

## Files changed

| file | what |
|---|---|
| `docs/ai-tasks/3d-profile.md` | step 0: the measured "before" (commit `ee6089ec`, alone) |
| `port/host/switch/include/switch_sys.h` | `gpu3d_trim` field (0/1/2) beside `gpu2d_bgpart` |
| `port/host/switch/profile_switch.c` | default 0, `off\|on\|ab` parse (`ab` = 2), ini template line, boot echo |
| `port/host/switch/gpu3d_trim.c`, `.h` | **new**: the exact-equality guard, kept snapshots, counters, the window line |
| `port/switch/CMakeLists.txt` | `../host/switch/gpu3d_trim.c` in the Switch build list (grep-proven; see below) |
| `port/host/switch/raster3d_deko3d.c`, `.h` | cut 1: the skip in `submit`, the kept pixels in `collect`, `draw` hands them back, `khdays_raster3d_nx_kept` |
| `port/host/switch/skin_deko3d.c`, `.h` | `khdays_skin_nx_batch_bytes`: the batch the record would dispatch, as bytes (the guard's input) |
| `port/host/switch/onescreen_switch.c` | cut 2: the skip before `khdays_onescreen_nx_draw`, the kept picture re-presented |
| `port/host/switch/compose2d_deko3d.c` | the `gpu3d_trim == 2` ab-gate line, `khdays_switch_gpu3d_trim_on`/`_ab_turn` helpers, the window line (all beside `file_cache`'s, its pattern) |
| `tools/tests/gpu3d_trim_test.c`, `gpu3d_trim_test.sh` | the host test (plain PASS / sabotage FAIL) |
| `tools/tests/gpu3d_trim_ab_check.sh` | the ab lesson's grep-check |

The build list proof (the last agent's lesson -- `port/switch/CMakeLists.txt`, not
`port/CMakeLists.txt`):

```
$ grep -n 'gpu3d_trim' port/switch/CMakeLists.txt
690:    ../host/switch/gpu3d_trim.c
```

## The guard's compared sets (the completeness claim)

`gpu3d_trim.c` keeps one snapshot per pass and compares **every byte the pass reads**; any failed
proof says "different" and the pass runs:

* **3D** (`khdays_gpu3d_trim_3d_same`): the list's scalars and its polys/verts/pre/pre_info/pre_verts
  bytes, `io3d` (the 0x300-0x3ff registers), `disp3dcnt`, `tex_version`/`texpal_version` (the pages'
  own change counts), `sequence3d_images`, the skin batch's bytes + placement
  (`khdays_skin_nx_batch_bytes`), the replacement ids' versions **as kept** (the async DDS hole), the
  placement columns/origin/scale, the ab window, the whole settings struct's bytes.
* **picture** (`khdays_gpu3d_trim_pic_same`): the params (pre-draw) and the draw lists (shapes, keys,
  pieces, backdrop pixels), every package section the 2D composes read (`composition`, `wide`,
  `wide_piece`, `elements`' records, `desc2d`, `palette2d`, `mem2d_version`, `hd2d_version`,
  `layer3d`, `left_out_*`, `info`, `situation`, `wants`, `upper`), `largest`, whether the 3D's images
  are given at all, the ab window, the settings bytes, the replacements' versions, and the veto: a
  3D that **drew** since the picture was kept (its sampled images moved on).
* The 2D compose's equal-inputs => equal-images argument rests on the 2D levers' own exactness
  contracts (the partial compose is proven bit-for-bit the whole one by `partial2d_test`).
* **Tutorials and the game's movie always run** (`p->situation.tutorial`/`.movie`): today's
  behaviour, per the ghost lesson.

## Tests

```
$ tools/tests/gpu3d_trim_test.sh
gpu3d_trim_test: PASS (same is bit-for-bit, every changed input caught)
FAIL 3D: pre_verts: the guard kept the 3D after this input changed (a stale draw would follow)
gpu3d_trim_test.sh: PASS (plain passes, sabotage caught)
$ tools/tests/gpu3d_trim_ab_check.sh
gpu3d_trim_ab_check.sh: PASS (the turn advances, the label is the window that ran, tutorial/movie as before)
```

* **plain PASS**: "same" only when a model redraw comes out **bit for bit** the kept pixels; a
  vanishing and a moving box/piece must be caught (the test also proves those pixels really
  differ -- the check's teeth); a one-byte mutation of **each** compared input is caught.
* **sabotage FAIL** (as required): `-DGPU3D_TRIM_SABOTAGE` weakens one compare (the pre vertices
  treated as equal) and the test catches it at exactly that input.
* Not broken: `file_cache_test.sh`, `file_cache_ab_check.sh`, `partial2d_test.sh` still PASS.

## Risks

1. **No Switch build here** (the task forbids it). `gpu3d_trim.c` compiles clean on the host
   (`cc -fsyntax-only`, and the test links it); the deko3d-side files are grep-checked and careful,
   but the first Switch build may find compile nits in `raster3d_deko3d.c`/`onescreen_switch.c`.
2. **Struct padding**: the list/pre arrays are compared by their bytes; if the builder leaves
   padding between fields uninitialised, two identical frames may read "different" -- safe (the
   pass runs), only less reuse.
3. **Skinned models' CPU request build still runs** on kept frames (the 0.56 ms skinning is its
   CPU side; only the GPU dispatch is skipped) -- counted but not cut.
4. **hd_timeline/dynres** see kept frames carrying the kept draw's span (observability skew, no
   pixels; conservative for dynres).
5. **The re-present contract**: the kept picture goes back through `khdays_present_one_gpu` with
   its own image/slot/fences -- the same operation `present60` performs every VBlank by design
   ("a re-present re-signals it"), but it is a second caller of that contract.
6. The guard's cost on a frame that looks kept but is not: ~0.2-0.5 ms of memcmps (a large list's
   bytes) -- it can never make such a frame slower than the ~21 ms it is about to spend anyway.

## The settings.ini line

```
gpu3d_trim = off       # on (CUT3D): a frame whose 3D inputs and picture inputs are byte for byte the frame before's (the list, the 3D's registers, the texture pages' counts, the replacements' versions, the skin batch, the picture's own state, all exact-equal) skips its 3D draw and its picture pass and keeps their last pixels; ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's gpu3d_trim line; off: as before, every pass runs
```

`gpu3d_trim = ab` is the line to time with. `off` (the default) is byte-for-byte today.

## Fix 1 (13 Dec, architect review): HD pictures refilled in place
The picture-skip guard compared the package bytes and versions but not the HD pictures' own state. A picture refilled in place (mission panel tiles, text canvases, the heart counter) leaves every package record byte-identical while the 2D and the picture read new texels, so a kept picture would have frozen the HUD (same class as the gpu2d_partial mission-panel bug). Fix: `hd_changes` (khdays_hd_nx_changes) and `hd_layout` (khdays_hd_nx_layout) are inputs of the picture guard and the kept snapshot, wired in onescreen_switch.c. Test: gpu3d_trim_test.c has a control case plus the two counters; without the fix the test fails on both ("hd changes", "hd layout"). The 3D guard needs no counter: the 3D reads textures through tex_version/texpal_version (already compared, the replacements' async loads bump them). Cost: a frame where any HD picture changed remakes the picture (honest: fewer kept frames while the HUD animates).
