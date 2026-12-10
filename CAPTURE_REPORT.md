# The capture slice's budget — report (sd-1209-1855.log, busy play, 460 MHz)

Scope: the `step:` line's **capture slice (14.42 ms of the 32.56 ms busy step)** on branch
`wip-step-capture` (from `test-tex` tip 720e2bce). Composition recovered from the `phases:` /
`phases+:` lines of `logs/sd-1209-1855.log` (scene 2 busy play, 21 222 polys, `hd_scale=3/4`,
`gpu_skinning=on`, `gpu_overlap=on`, `hd_pipeline=on`); every number below is reproducible with the
method stated. Two levers, both behind `capture_fast` (settings.ini, **default off**), both proven
picture-identical by host tests in `tools/tests/`. Nothing here changes rendering output; nothing is
deployed.

---

## 1. Where the capture slice goes

Method: the log's per-second `phases:` windows (joined over the 200-byte `phases+: ` wraps — note
the wrap can split `each)` mid-token: `eac h)`), divided by the ~20 heavy captures/s busy play draws
(the 40 light VBlanks' ~0.1 ms each fold in, +≈0.2 ms on every value). `b17–b19` are the three
steady late seconds (the beats earlier analysis used); `steady` is 15 busy seconds (5–19).

| slice (ms / heavy capture) | b17 | b18 | b19 | steady mean [min–max] | what it is |
|---|---|---|---|---|---|
| **c3 marks** | **4.73** | **4.57** | **4.37** | 3.77 [2.58–4.87] | `capture_3d`'s marks: `khdays_textures_mark` + the five `*_commands` builders |
| **c2 wide** | **3.31** | **1.26** | **2.08** | 2.76 [1.26–5.14] | `khdays_gfx_describe_wide`'s layer-coverage scan (cache misses) |
| cap collect | 2.17 | 2.22 | 2.19 | 3.31 [2.17–4.91] | `khdays_ui_collect` (the HUD emitter, `collect:` line ≈ 2 ms/frame) |
| c3 copy | 1.49 | 1.71 | 1.49 | 1.39 [1.11–1.71] | `khdays_g3d_list_copy` + layer3d 192 KB + io3d into the package |
| cap soft3d | 1.46 | 1.73 | 1.47 | 1.64 [1.40–2.02] | `draw_3d_for_next` ≈ `khdays_textures_shown`'s naming walk |
| cap elements | 2.32 | 2.39 | 2.33 | 3.48 [2.32–5.05] | parent of collect/commands (+ ≈ 0.01 parts) |
| cap 2d | 3.53 | 1.50 | 2.28 | 2.99 [1.50–5.41] | parent of describe/track/wide/hd2d |
| cap 3d | 6.24 | 6.30 | 5.88 | 5.18 [3.80–6.37] | parent of copy/marks/track |
| cap ui | 0.30 | 0.26 | 0.26 | 0.26 [0.22–0.30] | the UI frame's own |
| cap commands | 0.14 | 0.15 | 0.14 | 0.16 [0.08–0.21] | `*_commands`' bookkeeping outside the scans |
| c2 describe / track / hd2d | 0.02 / 0.10 / 0.10 | | | 0.02 / 0.11 / 0.09 | describe latch, VRAM page tracking, HD 2D map |
| c3 track | 0.01 | | | 0.01 | texture page tracking |
| cap same | 0.23 | 0.18 | 0.18 | 0.12 [0.00–0.23] | the `unchanged()` check on the 40 light VBlanks |
| **capture (all)** | **14.15** | **12.43** | **12.47** | 13.77 [12.22–16.35] | the whole slice |

Consistency: the children sum to 12.94 vs capture 13.01 over the beats (residual 0.073/run — the
parent's own bookkeeping); `cap elements` = collect+commands to 0.01, `cap 3d` = copy+marks+track
exactly, `cap 2d` = describe+track+wide+hd2d to 0.02. The `step:` line's own tree reports the slice
at 14.42 ms of the 32.56 ms step (its divisor is the step's waits, not 20 — same shape).

Capture runs 60×/s (every VBlank); the heavy path (capture_2d + ui_frame + draw_3d_for_next +
capture_3d) runs on the ~20 drawn frames/s, the other 40 VBlanks only take `cap same` (~0.08 ms)
and `cap ui` (~0.08 ms).

## 2. c3 marks anatomy — the scan storm (lever 1's target)

`capture_3d` (display.c) asks five sequence programs — reticles (5 programs), hearts (4), prizes
(11), the pictures (1), the reaction mark (1) — "which of my canvases does this list draw?" Each
program iterates its 3–4 canvases and, per canvas, **walks the whole 21–22k-polygon list**
(0.92–0.97 MB of `polys`) looking for one SEQUENCE polygon with `pltt == token` (first-match:
pictures, reaction mark; last-match: reticles, hearts, prizes; hearts ask even `~0u` tokens). With
≈50 live questions per heavy capture that is **≈50 full list walks ≈ 46 MB streamed ≈ 4.2 ms** at
the ~11 GB/s the measured 4.4–4.9 ms implies — and the answer to every question is one bit ("does
the list contain pltt T?").

The five builders' only caller is `display.c` `capture_3d` (verified by grep; the port/tests calls
are test harnesses). The rest of c3 marks is `khdays_textures_mark`'s two memoized walks (≈0.4 ms).

## 3. c2 wide anatomy (lever 2's target)

`khdays_gfx_describe_wide` (compose_cpu.c) learns which 32×24 screen cells layers 1–3 cover: on a
cache miss (layer words or its map/char page versions changed) it scans up to 64 pixels of every
cell per layer through `kd_layer` (up to ~49k pixel reads per layer; the file's own comment says
~150 000 reads ≈ 6 ms when all three layers miss). The cache keys per layer on the layer words +
the 8 page versions its map/chars occupy; `KDK_3D` layers are non-cacheable by design (their pixels
are the 3D, new every frame). The 1.26–5.14 ms spread is misses: real content changes (dialog text,
animating HUD pages) — **not** waste. The waste inside a miss is a scan that cannot set any cell: a
layer whose **BG is off** (the old loop's own per-pixel gate reads the flag, then loops 64×/cell
anyway) or whose kind is **KDK_NONE** (`kd_layer` answers 0 before reading anything — still one
call per pixel, up to 49k calls per such layer per miss).

## 4. The two levers (settings.ini `capture_fast`, default off)

| lever | change | expected delta / heavy capture |
|---|---|---|
| **1. one sequence-token set** | `capture_3d` builds the sorted set of `pltt` values the list's `KHDAYS_G3D_SEQUENCE` polygons carry in **one** walk (`khdays_capture_tokens_build`), the five `*_commands` ask it (`khdays_capture_tokens_has`, binary search). Tie-breaks kept per program (first/last match, hearts' no-skip `~0u`) by leaving each loop's shape alone and replacing only the inner predicate. | **c3 marks 4.73/4.57/4.37 → ≈ 0.5–0.8** (`khdays_textures_mark` ≈ 0.4 + one walk ≈ 0.15 + searches ≈ 0.01): **−3.7 to −4.2 ms** |
| **2. dead coverage scans skipped** | `describe_wide`'s miss scan runs only when it can set a cell: the layer's BG on **and** its kind not `KDK_NONE` (`khdays_capture_wide_scan`). The cache key/validity update is untouched. | **−0.1 to −0.4 ms** (saves up to 49k kd_layer calls / loop iterations per dead layer per miss; how much depends on how many dead layers miss each frame — that is what `ab` measures) |

Expected `step:` delta: **≈ −4 to −4.7 ms** on the capture slice (14.42 → ≈ 10), the step 32.56 →
≈ 28. The exact split is what the `capture_fast = ab` turns measure (section 8).

### Staleness safety (the picture cannot change — proof)

The failure mode to never repeat is a wrong or stale picture ("picture took over 100 ms", the stuck
overlay). Both levers are **pure query rewrites with zero cached frame state**:

1. **The set is rebuilt every heavy capture from the very list the questions are asked about**
   (`p->list3d`, filled by `khdays_g3d_list_copy` in the same `capture_3d` call, one phase earlier).
   Nothing about the set survives a frame except its allocation capacity; `count` is recomputed
   from scratch each build. There is no window in which a set from frame N can answer frame N+1.
2. **The set's answer is the old predicate's answer, by construction and by test**: the set holds
   exactly the `pltt` of the list's SEQUENCE polygons, so "T ∈ set" ≡ "∃ poly: SEQUENCE ∧ pltt == T"
   — the exact condition the walk tested. `tools/tests/capture_tokens_test.c` runs the *real* old
   predicate (`khdays_capture_tokens_scan`, kept in the header as the off path) against the set over
   random lists (edge cases: empty, no SEQUENCE, all SEQUENCE, duplicate tokens, 0, 0xffffffff —
   the hearts' undrawn `~0u` — and negative canvas tokens), and runs the five programs' selection
   rules old-vs-new over random canvases (last-match and first-match, with and without the `token<0`
   skip).
3. **Allocation failure falls back, never lies**: if the set's buffer cannot grow, `count = -1`,
   `capture_3d` passes `NULL`, and every program runs the old per-question walk. A memory failure
   costs time, never correctness.
4. **The wide-scan skip is dead-work elimination, proven against the real `kd_layer`**:
   `tools/tests/capture_wide_test.c` instantiates `compose.h` on the host exactly as `compose_cpu.c`
   does and proves (a) `kd_layer` answers 0 for every pixel of a `KDK_NONE` layer whatever its words
   and the memory behind them say, (b) the old scan and the gated scan leave **byte-identical**
   covered-cell maps for every kind, BG pattern and `way` over random descriptions, (c) `way` 0 is
   the old walk always. The skipped case's cells are all zero in the old walk too (the BG gate
   never sets one; `KDK_NONE` never draws) — the skip changes no byte of `desc[KD_WIDE]` /
   `desc[KD_SIDES]`, hence no pixel.
5. **Default off; one kill switch.** `capture_fast = off` (default) runs exactly the old code on
   both paths; `ab` flips one shared decision (`khdays_capture_fast_way`, written once per frame by
   `capture_3d`, read by `describe_wide`) every 300 game frames, so both levers turn together and
   `phases:` beats compare like windows.

## 5. Files changed

| file | change |
|---|---|
| `port/host/switch/capture_fast.h` | new, self-documenting: the off/on/ab policy (turns of 300), the token set (build/query/free + the old `scan` predicate kept as the off path and the test's reference), `khdays_capture_wide_scan` |
| `port/runtime/display/display.c` | `capture_3d`: builds the set once per heavy capture, passes it to the five programs (NULL = old walks); the turn state machine |
| `port/ui/kh2_reticles.cpp`, `heart_points.cpp`, `prize_effects.cpp`, `kh2_pictures.cpp`, `reaction_command.cpp` | `*_commands` take `const KhdaysCaptureTokens *`; the inner predicate is set-or-scan; each loop's shape (first/last match, hearts' `~0u`) untouched |
| `port/ui/kh2_reticles.h`, `heart_points.h`, `prize_effects.h`, `kh2_pictures.h`, `reaction_command.h` | the signatures (+forward declaration) |
| `port/gfx/compose_cpu.c` | `describe_wide`: the miss scan behind `khdays_capture_wide_scan`; `khdays_capture_fast_way` defined here (the reader always linked with its writer) |
| `port/host/switch/include/switch_sys.h`, `profile_switch.c`, `window_switch.c` | `capture_fast` setting (default 0), its settings.ini template line and parse, `settings:` log, `KHDAYS_CAPTURE_FAST` setenv for the game thread |
| `port/tests/kh2_reticles_test.cpp`, `heart_points_test.cpp`, `kh2_sequence_gpu_test.cpp` | mechanical: the new parameter as `NULL` (old path) |
| `tools/tests/capture_tokens_test.c`, `capture_wide_test.c` | new host tests (below) |

## 6. Host tests and results (no game data, no GPU)

```
mkdir -p build/tests
cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
   -o build/tests/capture_tokens_test tools/tests/capture_tokens_test.c && build/tests/capture_tokens_test
cc -std=c11 -O2 -Wall -Wextra -Werror -I port -I port/host/switch -I third-party/deko3d/include \
   -o build/tests/capture_wide_test tools/tests/capture_wide_test.c port/gfx/mips.c && build/tests/capture_wide_test
```

| build | result |
|---|---|
| `capture_tokens_test` | **OK** — policy (off/on/ab, 300-frame turns over 1200 frames), set ≡ old walk on random lists + edge cases, five programs' selection rules old ≡ new over 2000 random canvas/list rounds |
| `capture_tokens_test -DCAPTURE_FAST_SABOTAGE` | **FAIL, exit 1** (the turn never flips; the set's last value never answers) |
| `capture_wide_test` | **OK** — `KDK_NONE` draws nothing (real `kd_layer`), gated scan ≡ old scan byte-for-byte (48 random worlds × way 0/1 × layers 1–3 + directed cases) |
| `capture_wide_test -DCAPTURE_FAST_SABOTAGE` | **FAIL, exit 1** (the gate drops scans that do draw: 21 equivalence checks + the directed case fail) |

The sabotages are the tests' teeth: each flips a wrong answer into the exact case the equivalence
check probes (a dropped scan loses covered cells; a dropped set value loses a canvas).

## 7. Switch build

`scripts/build-switch.sh` under the shared build lock (flock, daemonized): **exit 0**.

```
tls-check: PASS, 301 thread-pointer call sites, the probe's pair present
dksh-check: PASS, 82 modules, all headers sane, no unproven driver constbufs
Built build-switch/khdays.nro          (not deployed)
```

The shaders/.dksh are untouched (dksh-check over all 82 modules; `compose.h` read-only
throughout). One caught-and-fixed build failure along the way: `port/gfx` and `port/ui` are one
level below `port/`, so their `../../host/switch/capture_fast.h` escaped the repository — the
host syntax checks had masked it because quote-includes fall back to `-I` paths. The includes now
resolve purely from the including file (verified with a no-`-I` syntax check). Worth remembering
for any future `port/gfx`/`port/ui` include of a `host/switch` header.

## 8. settings.ini A/B instructions

```
capture_fast = ab        # one shared decision for both levers, odd 300-frame turns on
```

1. Play scene-2-style busy play for a few minutes; `phases:` beats land on 300-frame windows
   (compare odd vs even turns — the same windows `wake_first=ab` uses).
2. Expected in **on** turns: `c3 marks` 4.4–4.9 → **≈ 0.5–0.8 ms**; `c2 wide` lower by the dead
   scans (0.1–0.4 ms — the honest measurable); `capture` ≈ 13–14.4 → **≈ 9.5–10**; `step:` 32.56 →
   **≈ 28 ms**. Picture pixel-identical across turns (any difference is a bug — see section 4).
3. Once the turns confirm, set `capture_fast = on`. `off` (default) restores the old walks exactly.

## 9. Rejected / deferred levers (quantified)

| lever | cost at stake | verdict |
|---|---|---|
| **c3 copy "slim"** (skip the `pre`/`pre_info`/`pre_verts` arrays when `frame_interp=off`) | ≈ 0.9 ms of the 1.49–1.71 ms (the copy streams polys + verts + pre triples ≈ 5–7 MB; layer3d 192 KB + io3d are only ≈ 0.05) | **deferred, needs audit.** The copy is a staleness snapshot: the window thread reads the package asynchronously (`onescreen_switch.c` copies `p->list3d` into `fi_newer` for frame interpolation; the shown list is recycled at the next swap — the hitch history). `khdays_g3d_interp` keys on `pre_info`; raster3d consumers may read `pre_verts`. Slimming needs a proven-unused audit of both, plus a per-package flag — wrong guesses mean torn frames. |
| **HUD emitter** (`cap collect` ≈ 2.2 ms: `khdays_ui_collect`) | 2.2 ms | **rejected here.** The `collect:` line shows the HUD emitter ≈ 2 ms/frame; the HUD is legitimately re-marked every frame in play (hp bar, minimap, mission panel mark `KHDAYS_UI_HUD`); the alike/probe replay cannot fire in busy play. Too broad and behavior-coupled for this branch — it is its own project. |
| **textures walks** (`cap soft3d` ≈ 1.5 + `textures_mark` ≈ 0.4) | ≈ 0.3–0.5 ms | **deferred (micro).** Both are already single walks with 64-slot memo per poly. A texture-token set like lever 1 would save a fraction of a walk; the naming work is inherent. |
| **describe_wide fast scan / finer cache keys** (replicate `kd_layer`'s BG walk in CPU, or key `KDK_3D` layers on a 3D version) | 1.26–5.14 ms spread | **rejected.** `compose.h` is shader input (gl2d_kd.glsl, quads2d*, gl2d_store, finish3d, gen-dksh.py) — a CPU re-implementation would risk the shader/CPU pair diverging (picture bugs). A `KDK_3D` coverage cache keyed on the 3D buffer's version misses every drawn frame in busy play (the 3D changes every frame) — no win where it matters. The spread is real content change (misses), not waste. |
| **fold `*_commands` into `khdays_ui_collect`** | — | **rejected.** Broad refactor of five modules for no extra win beyond lever 1. |

## 10. What remains after the levers (the floor)

Capture ≈ **9–10 ms** per heavy capture: c3 copy ≈ 1.5 (bandwidth-bound snapshot — the safety
story above), cap collect ≈ 2.2 (HUD emitter — legitimate per-frame work), cap soft3d ≈ 1.5
(naming walk), c2 wide ≈ 1.3–3.3 (content-driven coverage with the dead scans gone), cap ui +
commands + tracks + same ≈ 0.7. Cutting below that needs the deferred levers (each with its own
audit) or a redesign of the HUD emitter — out of this branch's scope. The step then reads ≈ 28 ms
against the 33.3 ms budget, with `wip-step-skin` (skin 14.37) as the other half.

---

*Not deployed. `HANDOFF.md` untouched. No game data in any commit. Shaders/.dksh untouched
(`compose.h` read-only throughout — verified: the only compose.h readers that matter are its shader
consumers and the test instantiations).*
