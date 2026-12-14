# PICSLIM_REPORT -- `pic_slim_anim = off|on|ab`: the slim picture shader draws an animated picture's piece-free tiles

13 Dec 2026. Task: the slim rest shader (onescreen_rest.comp, 4.8 ms vs 9-11 ms for the same picture on the
generated walk: PIC_REPORT.md fix 3) drew ZERO tiles in play (evidence/run-1213: "rest 1022 tiles a picture
(slim 0 of them), ..., animated 1") because pic_fast.h's rule (2) sends every rest tile of an animated
picture to the generated shader. This lands the routing change behind a new lever, byte-identical off.

## Files changed

| File | What |
|---|---|
| `docs/ai-tasks/pic-slim-anim.md` | step 0: which rule blocks the tiles, the past bug classes, the safety argument |
| `port/host/switch/pic_fast.h` | `khdays_pic_slim_anim_active`, `khdays_pic_rest_full_anim` (rule (2) as a lever, `-DPIC_SLIM_ANIM_SABOTAGE`) |
| `port/host/switch/onescreen_deko3d.c` | `split_tiles` routes by the lever (and its `*slim_needs_full` guard agrees), the slim dispatch binds `AT_PARAMS_FLAT` for an animated picture, the `pic_block:` counter line (step 0, default ON), the `pic_slim_anim` window line, the state in the `pic:` line |
| `port/host/switch/compose2d_deko3d.c` | `khdays_switch_pic_slim_anim_on()`, the `pic_slim_anim == 2` entry in the `++lever_turn` gate (the ab lesson), the post-flip window line |
| `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c` | the `pic_slim_anim` setting: default 0, `off\|on\|ab` parse, the settings.ini text, the settings log |
| `tools/tests/pic_fast_test.c`, `tools/tests/pic_fast_test.sh` | the host test + runner (plain PASS, both sabotages FAIL) |
| `tools/tests/pic_rest_test.cpp` | the routed class counted on its own in the fuzz |
| `tools/tests/pic_ab_check.sh` | the ab greps for this lever |

No shader source was touched (RULES): the slim draws these tiles **without a shader edit**, because on a
piece-free tile the generated shader's animated ground is the flat `Params.backdrop` word (animated_at's
piece loop is the only thing drawn over it) and that is exactly what the slim's `backdrop_at` returns with
`backdrop_w = 0` -- the `AT_PARAMS_FLAT` copy pic_fold already binds for the lean/walk tiles of animated
pictures. The 10 Dec clamp-smear cannot happen: the slim never samples the picture bitmap on these frames.
No new port/ .c/.cpp file, so `port/switch/CMakeLists.txt` is untouched (verified: no test file is listed
there; `tools/tests/*.c` are host-only like their 40 siblings).

## Tests (host, no game data, no GPU)

- `tools/tests/pic_fast_test.sh` -- **plain PASS** (`PASS: ... pic_slim_anim's routing (scripted tile/list sets) and its animated ground's flat-word safety`), **sabotage FAIL**: `-DPIC_FAST_SABOTAGE` exit 1 and the new `-DPIC_SLIM_ANIM_SABOTAGE` (the ab never turns, piece/animated tiles into the slim's slice even off) exit 1.
- `tools/tests/pic_rest_test.cpp` -- PASS: 200 000 fuzzed texels, **31931 of the routed class (the tiles this lever routes) with 0 differences** between the slim walk and `port/gfx/onescreen.h`'s generated walk on the same tile; its own `-DPIC_REST_SABOTAGE` still FAIL.
- `tools/tests/pic_ab_check.sh` -- PASS (the `== 2` gate entry, the label printed after the flip naming the window that JUST ran, the `settings.pic_slim_anim = 2` parse).
- The ground model (`test_animated_ground`): fuzzed pictures (scale 2-3, the field's screen) with piece
  windows through the shader's containment (`px >= x0 && px < x1`) and the CPU's placement (bin_tiles'
  bin_range, the 1/64-dot margin): a placed-0 tile's ground is the flat word at **every** texel (0 misses),
  and pieces do cover texels of placed tiles (the piece guard is load-bearing, not vacuous).

## settings.ini line to enable (hardware A/B)

```
pic_fast = on
pic_slim_anim = ab
```
(also `hd_pic_split = on`, `pic_fold = on` as in the evidence runs; `pic_buckets = on` for the full `pic:`
line. Do not set `pic_fast = ab` and `pic_slim_anim = ab` at once -- the windows would mix levers.)

## How to read the hardware result

1. **First the `pic_block (tiles a picture): animated A (animated-only P: the pic_slim_anim prize), pieces, lower, image, flag` line** (default ON, prints every 300 pictures with no lever): `animated-only P` is how many of the rest tiles the lever can actually move (the 13 Dec inference "~860 of 1022" becomes a measurement); `pieces/lower/image/flag` are what stays on the generated shader. If P is small the gain is small -- stop there.
2. **Then the `pic_slim_anim on|off: the picture X ms each (N pictures), the slim drew Y of the rest tiles a picture` lines** (ab windows, the label names the window that JUST ran): expect the on windows' ms to drop from ~9.7 toward **~5-6 ms** and Y to approach P; pair the windows two by two.
3. **The `pic:` line** shows the state (`, pic_slim_anim ab (its windows below name each mode)`) and, with `pic_buckets = on`, `slim Y of them` per 300 pictures.

Expected gain: the plan's measured basis is 4-6 ms of the picture pass spent on the generated shader over
the rest tiles (PLAN-gpu-passes.md; 4.8 ms vs 9-11 ms same picture). With P of the ~1022 rest tiles moving,
the realistic expectation is **picture pass 10-11 ms -> ~5-7 ms**, every frame, no resolution change.

## Ghosts to look for (kill the lever if any appear; each is a past class)

- **Missing HUD pieces / a flat-colour box where artwork belongs** (9 Dec): a piece window misclassified as
  piece-free -- the slim would draw the flat ground instead of the piece. The placement margin test says no,
  but hardware is the proof.
- **A wrong-screen smear, a panel where it is not, text overlapping** (10 Dec): the animated ground drawn
  wrong. The slim cannot clamp-smear the bitmap here (no backdrop to sample), so any such symptom means the
  flat copy was not bound -- check the `pic_slim_anim` state in the `pic:` line.
- **The HP gauge's / portrait's images as nothing** (11 Dec): KOF_IMAGE tiles are still routed to the
  generated shader (`image` in the pic_block line), so this must NOT return; if it does, the flag routing
  broke.
- **Dark ghost boxes / dotted remnants** (gpu2d_bgpart's class): not expected -- every tile is still drawn
  whole, exactly once -- but a vanishing text box / mission panel is the scenario to watch.

## Risks

- The piece placement margin (1/64 dot) is the only thing between a piece window and a slim tile; the model
  fuzz proves the formulas, hardware proves the frame.
- The `pic_block` counters average over 300 pictures like the neighbouring lines (a picture the split did
  not run on contributes 0) -- read them with the `split/unsplit` counts.
- `ab` windows are 300 frames; a scene change mid-window moves ms on its own (the noise floor the pic_fast
  line already documents).
