# LEVER_REPORT -- the ab levers: why hd_hw_tex2d never fired, and the yardstick that keeps the class dead

Branch `wip-lever`. Scope: the settings.ini `off|on|ab` measurement machinery (the levers), the
trust in their logs, and one shared truth table. This report is the deliverable of the mandate:
"prove it, fix it, and leave me an audit table for every ab flag", plus the architect's acceptance
test (`tools/tests/accept_lever_test.py`, from `wip-tests`) now passing on this source.

## 1. The proven failure (12 Dec card: `hd_hw_tex2d = ab` never turned on)

The 10 Dec hardware log (`logs/sd-1210-1034.log`) ran with `hd_hw_tex2d = ab` and logged
`hd_hw_tex2d off` in every one of the session's gpu2d windows, with `khdays_hwtex_log` reporting
"the variant took 0 composes of the last 300; ...; the lever off or ab's off turn all window" --
while the lever was set to `ab`. The A/B silently never started; the session measured nothing.

Cause: **two code bugs in `compose2d_deko3d.c`, compounded by a log that could not tell the
difference**. All three are proven in code, and now fixed:

1. **Gate omission (the freeze).** The `++lever_turn` advance gate listed nine flags
   (`hd_2d_fast`, `hd_2d_texcache`, `hd_2d_split`, `hd_2d_gl`, `gpu2d_quads`, `gpu2d_split`,
   `gpu2d_screen_rows`, `gpu2d_hoists`, `gpu2d_empty`) but NOT `hd_hw_tex2d` and NOT `gpu2d_pics`.
   With the 12 Dec card's settings (everything else off/on, never `== 2`) the gate was false at
   every boundary, `lever_turn` stayed 0 forever, and `hd_hw_tex2d_on()` -- which reads a bit of
   that word -- returned 0 every window. `gpu2d_pics` was frozen by the same omission (it would
   have failed the same way; the architect's test found both).
2. **Wrong bit (the period).** `hd_hw_tex2d_on()` read bit 3 of the word: an eight-window (2400
   compose) half-period. settings.ini documents the flag as "on and off in turn every 300
   frames", the code's own comment says "odd 300-frame turns", and HANDOFF expects "the same
   300-compose boundary". Even with bug 1 fixed, bit 3 would have kept the variant off for the
   first four windows of any session -- a different lie, same victim.
3. **Log != draw.** The gpu2d summary's `hd_hw_tex2d` field printed
   `nx.psplit_hw && hd_hw_tex2d_on()` -- the ask, not the draw -- and `khdays_hwtex_log`'s suffix
   blamed "the lever off or ab's off turn" whenever the variant's take-count was 0, including
   when the real cause was the frozen turn or a refused ask. On 9 Dec the same class bit through
   `gpu2d_quads`: the summary said `gpu2d_quads off` (line 1554 of `logs/sd-1209-2245.log`) while
   the `gpu2d: hd_2d_quads: 0.4 quads and 1.1 elements kept in the compose a frame (422 frames)`
   line (1556) counted the quad stream that was **built** every frame but only **drawn** in the
   quads' windows.

The chain end to end: `profile_switch.c` maps `hd_hw_tex2d = ab` to `settings.hd_hw_tex2d = 2`
(correct) -> `hd_hw_tex2d_on()` read `(lever_turn >> 3) & 1` of a word the gate never advanced ->
the pick at the dispatch (`empty && nx.psplit_hw && hd_hw_tex2d_on()`) never chose
`compose2d_split_empty_hw` -> the summary logged `off`, the note said "the lever off", and the
measurement lived in the settings file only.

## 2. The fix

### 2.1 One truth table (`port/host/switch/lever.h`, new)

Every flag's `*_active`/`*_on` and turn counter now shares one policy: `khdays_lever_active` (off
0 / on 1 / ab = the turn, modes > 2 pass through as themselves -- hd_2d_gl's bisect ladder is not
an ab), `khdays_lever_next_turn` (flip every period), and the log-truth rules
(`khdays_lever_ran`, `khdays_lever_ran_note`, `khdays_lever_quads_counted`). The five per-flag
headers (`quads2d_plan.h`, `pic_fast.h`, `pic_buckets.h`, `wake_first.h`, `capture_fast.h`)
delegate to it and keep their own signatures and sabotage macros. The pre-fix drift class was
literally N hand-copied `setting == 2 ? ... : ...` bodies plus one hand-copied gate.

### 2.2 The gate is the table's mirror -- and a test owns the mirror

`compose2d_deko3d.c`'s decision sites stay visible (each `*_on()` reads `lever_turn` with its
literal bit through `khdays_lever_active`), and the `++lever_turn` gate lists **every** flag
whose `*_on()` reads the word: all eleven, `hd_hw_tex2d` and `gpu2d_pics` included. `hd_hw_tex2d`
moved to bit 0, the 300-compose flip its settings.ini line promises.

Why the gate is a literal term list rather than a derived call: `tools/tests/accept_lever_test.py`
(the architect's yardstick, copied into this branch verbatim) parses the real source and enforces
exactly the derived property -- L1 every `lever_turn` read's field must be in the gate, L2 every
site must flip over 40 windows, L3 every decision name must be reported in the window's log
before the increment. A flag added tomorrow and forgotten from the gate fails the test, not a
play session. That continuous cross-check is the unification lesson bought and paid for.

### 2.3 Every lever logs the state it RAN at

- The gpu2d summary's mode fields print the window's **ran** state (per-window dispatch tallies:
  `ran2d[]`, marked at the pick, reset at the summary), not the knob: `*_on() && ran` where the
  form can silently fall back (hwtex refused, raster coverage), the pure decision where the form
  always runs (`hd_2d_split`, `gpu2d_pics`).
- Three levers that never reported their window state now do, on the same line: **`hd_2d_split`,
  `hd_2d_gl`, `gpu2d_pics`** (the architect test's L3 violations).
- `khdays_hwtex_log`'s note now distinguishes "the lever was on but no compose ran its form" from
  "the lever off or ab's off turn all window", beside the variant's own take-count.
- `gpu2d: hd_2d_quads:` now counts what the raster path **drew** (and names the frame count),
  with the built-stream numbers held apart; `gpu2d: quads:` says its classification runs whatever
  the mode and points at the drew line.
- `pic_fold`'s `ab: on/off` tag now comes from pictures the fold **took** (`fold_pics`, which
  needs walk readiness and split words), not the pic turn's knob.

## 3. The audit table (every ab flag)

### 3.1 The compose2d window word (`lever_turn`, 300 composes) -- the acceptance-tested family

| flag | bit | flipped before? | window state logged before | after this branch | off-exact |
|---|---|---|---|---|---|
| hd_2d_fast | 0 | yes | yes (`hd_2d ab:` line) | unchanged, truth kept | yes |
| hd_2d_texcache | 1 (2-3 of 4) | yes | yes (same line) | unchanged | yes |
| hd_2d_split | 0 | yes | **never** (L3) | `hd_2d_split` field | yes |
| hd_2d_gl | 0 | yes | **never** (L3) | `hd_2d_gl` field (ran-refined) | yes |
| gpu2d_quads | 0 | yes | summary yes; `hd_2d_quads:` counted **built** streams (9 Dec) | drew-only counts | yes |
| gpu2d_pics | 0 | **never -- gate omission** | **never** (L1+L2+L3) | gate + `gpu2d_pics` field | yes |
| gpu2d_split | 0 | yes | knob, silent fallback invisible | ran-refined | yes |
| gpu2d_screen_rows | 0 | yes | knob | ran-refined | yes |
| gpu2d_hoists | 2 (4-on/4-off) | yes | knob | ran-refined | yes |
| gpu2d_empty | 0 | yes | knob | ran-refined | yes |
| hd_hw_tex2d | **3 -> 0** | **never -- gate omission; wrong period (2400)** | ask, and a note that blamed the lever | gate + bit 0 + ran + honest note | yes |

### 3.2 The other turn machinery

| flag | machinery | flips? | logs its state? | verdict |
|---|---|---|---|---|
| hd_3d_cache (hd_hw_tex) | raster3d `cache_turn` (300 draws) | yes | yes -- but the gpu3d line tags only ONE flag per line (ternary chain) | fine today; tag-chain note for wip-perf |
| hd_3d_slim/early/cutout/slim_ds/ds_* | same `cache_turn` family | yes | only through that chain | same note |
| hd_bc_align | `hd.now / 300 & 1` (hd_deko3d.c) | yes | **never** | follow-up: one tag (location in 5.2) |
| hd_pic_split | `nx.split_turn` (300 pictures) | yes | yes (`hd_pic_split ab:`) | fine |
| hd_pic_fast | `nx.fast_turn` | yes | yes (`fast_mode`) | fine |
| pic_fast | `nx.pic_turn` | yes | yes (turn == ran; shader-load failure named on the line) | fine |
| pic_fold | `nx.pic_turn` + `fast_active` gate | yes | **turn, not ran** (needs walk ready + split words) | **fixed**: `fold_pics` |
| pic_buckets | `pic_turn` | yes | yes (bucket counts) | fine |
| wake_first | `wake_frames`/300 (window_switch.c) | yes | **never** | follow-up: one tag (5.2) |
| capture_fast | token set's turn (display.c) | yes | **never** (publishes `khdays_capture_fast_way`) | follow-up (5.2) |
| gpu_skin_sample | `draws / 300` (skin_sample.h) | yes | **never** | follow-up (5.2) |
| gpu_skin_fast | `fast_active(..., skin_sample_turn)` (models.cpp) | yes | **never** | follow-up (5.2) |
| hd_2d_probe / hd_2d_dump | own ladders (`probe_turn`) | n/a | yes | not abs -- fine |

Off-exactness: every `off` path is the pre-flag path -- the shared table is
`setting == 2 ? turn : setting`, `0` untouched; each test's off leg asserts it (off is off at
every window) and the pre-existing exactness suites (band/bc_decode/element/frame/sprite/stack/
layer diffs, dirty2d) all stay green.

## 4. Tests and sabotages (all run on this tree)

Acceptance (the yardstick, `tools/tests/accept_lever_test.py`, copied from `wip-tests`):

    python3 tools/tests/accept_lever_test.py             -> PASS, exit 0
        "13 ab decisions (... 11 fields ...), gate covers ... hd_hw_tex2d"
        "PASS: every ab lever turns and logs the state it ran at (L1, L2, L3)"
    python3 tools/tests/accept_lever_test.py --selftest  -> PASS (parser soundness)
    python3 tools/tests/accept_lever_test.py --sabotage  -> FAIL, 38 invariants, exit 1

Host tests (each documented build; every fix's test + a sabotage that must FAIL):

| test | result | sabotage build | sabotage result |
|---|---|---|---|
| lever_test (new: truth table, turn rates, the sd-1210 replay, log truth) | PASS | -DLEVER_SABOTAGE | FAILS, exit 1 |
| quads2d_test (delegation + the built-vs-drew rule) | PASS | -DQUADS2D_SABOTAGE | FAILS, exit 1 |
| pic_fast_test | PASS | -DPIC_FAST_SABOTAGE | FAILS, exit 1 |
| pic_buckets_test | PASS | -DPIC_BUCKETS_SABOTAGE | FAILS, exit 1 |
| wake_first_test | PASS | -DWAKE_FIRST_SABOTAGE | FAILS, exit 1 |
| capture_tokens_test | PASS | -DCAPTURE_FAST_SABOTAGE | FAILS, exit 1 |
| capture_wide_test | PASS | -DCAPTURE_FAST_SABOTAGE | FAILS, exit 1 |
| hwtex2d_test (600 cases, links compose2d_hwtex.c) | PASS | -DKHDAYS_HWTEX2D_SABOTAGE | FAILS, exit 1 |

No-regression (run green, none includes a changed header): band_exactness, bc_decode_exactness,
capture_tokens, capture_wide, dirty2d_test, dirty2d_run_test, dynres, gap_split, gpu3d_probe,
hd_copy, hd_hw_tex, hitch_probe, hwtex2d, kbc_adapt, lever, load_boost, native3d_sort, overlap,
pic_buckets, pic_fast, pic_rest (200000 texels; -DPIC_REST_SABOTAGE FAILS), quads2d,
raster3d_work, skin_fast, skin_needed, skin_sample, wake_first, and the gl2d diff tools'
`--selftest` legs (element/frame/sprite/stack/layer: 0 refused or failed; layer_diff 4 layers
judged). Not run here, pre-existing limits, none includes a changed header: the capture-proof
trio `gpu2d_empty_proof`/`gpu2d_split_fuzz`/`gpu2d_split_proof` (need a real capture dump dir),
`fg_prepass_split` (needs `third_party/lsfg-deko3d`), `mod_prep_test` (needs mod data), and the
`$DEPS` group (gtf_defer, gltf_textures, mod_lod, room_cache, room_chunks, room_frustum,
room_preload -- cgltf/stb sources not in the repo).

Switch build (Docker, devkitPro; `scripts/build-switch.sh`, locked under
`/tmp/khdays-build.lock/build.lock`, daemonized): the delivered tree exits 0 -- tls-check PASS,
dksh-check PASS (82 modules, all headers sane, no unproven driver constbufs), bindings-check PASS,
diag-hooks-check PASS, `Built build-switch/khdays.nro`. (An earlier locked build of the interim
state gave the same all-green verdict.)

Shaders and `.dksh`: byte-identical -- zero shader paths in the diff; dksh-check green on the
prebuilt modules.

## 5. Re-running the hd_hw_tex2d A/B (the exact card)

settings.ini (the 10 Dec card, its one measurement):

    gpu2d_split = on
    gpu2d_empty = on
    hd_hw_tex2d = ab

Everything else off or on (never `== 2`) -- and **never both 2D ab flags at once** (`gpu2d_quads`
off): it shares bit 0's boundary, so running both together only measures {on,on} vs {off,off}.

Expected in the log: eight gpu2d windows alternating `hd_hw_tex2d on`/`off` every 300 composes,
each `gpu2d: hd_hw_tex2d: the variant took N composes of the last 300` matching its window's
field, and `hd_2d_quads:`'s "the raster path drew ... (N of M frames ...)" numbers agreeing with
`gpu2d_quads`' field. If the field says on while the take-count says 0, the note now says "the
lever was on but no compose ran its form" -- a real failure to chase, not the lever's knob.

## 6. Merge coordination and follow-ups

6.1 **wip-tests / wip-lever**: `wip-tests` adds only `tools/tests/` files (accept_lever_test.py,
accept_pause_test.c, accept_surface.h, accept_tutorial_test.c) and never touches
`compose2d_deko3d.c`; this branch is that file's only editor and is authoritative there. The
overlapping file is `accept_lever_test.py` itself, copied here verbatim (byte-identical) so the
branch is self-testing; whichever merges second resolves it to the same bytes. No other conflict.

6.2 **Follow-up tags (small, flagged not done)**: `wake_first` (window_switch.c's turn flip),
`capture_fast` (display.c's publish), `gpu_skin_sample`/`gpu_skin_fast` (skin_sample.h/models.cpp
turns) and `hd_bc_align` (hd_deko3d.c) log no runtime state at all. Each wants one per-window
tag next to an existing log line -- cheap, but each is a new Switch build cycle; they are logged
in the table (3.2) with their exact machinery so the next pass is mechanical.

6.3 **wip-perf (cross-cutting, not edited here)**: the raster3d gpu3d line's mode tag is a
ternary chain -- only one of the several `cache_turn` flags gets named per line. If two of those
levers are ab at once the line cannot say which way each ran (the same L3 class). One field per
flag, or the ran-state pattern from this branch, applies there.

6.4 **qa note -- log formats changed** (the previously verified 8): `gpu2d: the GPU's own time`
(summary: mode fields are ran-state now, three new fields `hd_2d_split`, `hd_2d_gl`,
`gpu2d_pics`), `gpu2d: hd_hw_tex2d:` (honest note), `gpu2d: hd_2d_quads:` (drew counts + frame
count), `gpu2d: quads:` (suffix wording), and `hd: the GPU's own time for the picture` (pic_fold
tag semantics). Please re-verify the format set against these.

6.5 **Stale doc line (pre-existing, not fixed)**: `tools/tests/layer_diff.c`'s documented link
command omits `eval_affine.c`/`eval_element.c`/`eval_sprite.c` and does not link as documented
(verified against a clean tree -- no diff in gl2d/); with the missing objects added the test runs
green. A doc-line fix belongs to whoever owns that test.
