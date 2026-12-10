# pic_fast fix 2 — the 10 Dec bisect, round two: any flagged shape's tile off the slim (lever-pic)

## Why (hardware: e3e9febc did NOT fix it)
Hardware after `e3e9febc` (`~/Desktop/khdays-port/logs/sd-1210-2123-picfix.log`): with `pic_fast = on` the
tutorial panel is still not showing correctly (it appears on the lower screen instead of the top). Every `pic:`
line says `animated 0`, so rule (2) never fired; the slim drew 95–254 rest tiles per picture (`slim 254 of
them`). The remaining divergence is inside the slim's own texel walk versus the generated `onescreen.comp`'s for
the shape classes a tutorial panel uses — and the fuzz cannot see them: `text_over` and `source_at` sit
**outside** `pic_rest_host`'s region (`onescreen_rest.comp.glsl:397`), `ko_x3d`/`ko_backdrop` are stubbed and
`at` is always 0.

## The fix (host classification only; no shader edit)
**pic_fast.h rule (3)**: a rest tile goes to the slim shader **only if every listed shape's flags are exactly
0** — `khdays_pic_rest_flagged(flags)` bans `KOF_LOWER` (the lower screen's 2D source — the wrong-screen class)
and every other bit, named or not (mirror, repeat, force, round, weight, see-through, dim, 3D, image + native
fade, the unnamed `0x2/0x10/0x20/0x1000` — the fade window's among them): *when unsure, the generated shader
draws the tile*. `khdays_pic_rest_full(placed, animated, flagged)` now routes piece-reachable, animated **or
flagged** tiles to the generated sub-bucket; `split_tiles` scans each tile's shape list's `KO_FLAGS` and, if the
list is unreadable, routes to the generated shader too. The slim keeps only wholly unflagged piece-free static
tiles. The `buckets:` line still logs `slim N of them` as hardware truth.

## Tests
- `tools/tests/pic_fast_test.c`: `test_flags` (every named and unnamed bit routes to the generated shader,
  including `KOF_LOWER` alone on a piece-free static tile — the bisect's reproduction), `test_swap_both_ways`
  extended to flags × `a_upper` 0/1 × `KOF_LOWER` 0/1. Clean PASS; `-DPIC_FAST_SABOTAGE` FAILs 153 checks
  (exit 1).
- `pic_rest_test` / `pic_buckets_test`: PASS unchanged (their regions are untouched).

## Build
Dry run inside docker: 2 edges (`onescreen_deko3d.c.obj` + link), **0 dksh steps** (no shader touched).
`tls-check` PASS, `dksh-check` PASS (81 modules), `bindings-check` PASS, `Built`; NRO `build-switch/khdays.nro`
(52 494 392 bytes). Hardware verification: the bisect scenario with `pic_fast = on`; `buckets:`'s `slim N` must
now count only piece-free static unflagged tiles (expect it much lower than 254).

# pic_fast fix — the 10 Dec hardware bisect: animated pictures' tiles off the slim (lever-pic)

## The bug (bisect-proven) and what was checked
With `pic_fast = on` the tutorial panel drew on the wrong screen (text overlapping/wrong on the lower screen,
mission-complete mission details missing); `pic_fast = off` correct — same settings otherwise
(`~/Desktop/khdays-port/logs/sd-1210-1903-dynres.log` vs `sd-1210-1907-fsr-nopicfast.log`). The screen-swap
theory was traced end to end and **cleared with evidence**: the screen select is identical in both shaders
(`lower ? lower2d : upper2d`; `onescreen_rest.comp.glsl:358` ≡ `onescreen.comp.glsl:7743–7748`, raw `KOF_LOWER`
in both, text `which` 1/2 following it), the swap itself is resolved host-side **every frame** into the shared
bindings and params (`onescreen_switch.c:1851` `image(upper)`/`image(upper ^ 1)`, `:1823` `a_upper`; one
descriptor set written per draw, `onescreen_deko3d.c:713–722`), the slice arithmetic is contiguous
(`back == front+middle+slim`), the Params structs are the proven `onescreen_walk.comp`'s word for word, the
slim's `main()` is the walk's (`Params.split_full + z` its only difference), and `backdrop_at` matches the
generated shader's non-animated ground sample exactly (`onescreen.comp.glsl:4076–4091`). Nothing is cached
across a swap flip.

## The actual divergence: the animated ground (a fuzz blind spot)
`pic_fold` folds **animated** pictures' tiles into the buckets, and `85c682a3`'s contract says the slim must
never see them — its `backdrop_at` comment: *"the backdrop picture or colour (never an animated one: the CPU
keeps those frames off this shader)"*. For an animated picture the generated shader's ground is the **flat
`Params.backdrop` word plus the piece windows** (`onescreen.comp.glsl:3923–4330`, `is_animated`); the slim's
`backdrop_at` samples the picture bitmap **clamped** — the panel artwork smeared over the whole tile where the
flat ground belongs: the panel where it is not (the bisect's wrong-screen symptom class), its text
overlapping, the mission details' contrast gone. `pic_fast_test`/`pic_rest_test` cannot see it: the fuzz stubs
`ko_x3d`/`ko_backdrop` and passes `at = 0` — exactly this blind spot. This is also the likely class of two of
the three 9 Dec screenshot defects previously attributed to the 2D stream.

## The fix (host only; no shader file touched)
- `pic_fast.h` **rule (2)**: an animated picture's tile is never the slim's whatever its lists say —
  `khdays_pic_rest_full(placed, animated)` routes it to the generated sub-bucket (piece walk and animated
  ground both); `khdays_pic_fast_slim`'s guard fact updated to match ("what routing sends the slim is what the
  guard lets it draw"). Rule (1) (piece guard) unchanged. `-DPIC_FAST_SABOTAGE` restores both bug classes.
- `onescreen_deko3d.c`: `split_tiles` computes the picture's `animated` fact once and routes by it; the
  `buckets:` log line now prints `rest N tiles a picture (slim N of them)` — hardware truth for what the slim
  drew.

## Tests (host, no game data, no GPU)
- `tools/tests/pic_fast_test.c`: `test_swap_both_ways` — the bisect's reproduction: the animated picture's
  tile must reach the generated sub-bucket with the swap set **both ways** (`a_upper` 0/1 × `KOF_LOWER` 0/1 ×
  pieces × animated), the slim's share identical on every screen; `test_rest_full`/`test_slim` on the updated
  signatures. Clean PASS; `-DPIC_FAST_SABOTAGE` FAILs 57 checks (exit 1).
- `tools/tests/pic_rest_test.cpp`: PASS unchanged (200 000 texels); `pic_buckets_test.c`: PASS unchanged.

## Build + honesty notes
Dry run inside docker: 2 edges (`onescreen_deko3d.c.obj` + link), **0 dksh steps** (no shader touched).
`tls-check` PASS, `dksh-check` PASS (81 modules), `bindings-check` PASS, `Built`; NRO `build-switch/khdays.nro`
(52 494 392 bytes). Open: the logs' single `animated 1` unsplit picture is a counter anomaly identical in both
runs (not the bug); hardware verification must show the symptom gone with `pic_fast = on` and `slim N` on the
buckets line counting only piece-free static tiles.

# pic_fast — the picture's piece-free rest tiles by a lean shader (lever-pic, on 54a32906)

## What changed (one new shader, the proven ones untouched)
- `port/switch/shaders/onescreen_rest.comp.glsl` (new, verbatim test-tex `85c682a3`): the rest tiles' hand-written
  compute shader — the same texels as the generated `onescreen.comp` without its ~10 KB shared memory a group,
  its barriers and its spills. Registered in `port/switch/CMakeLists.txt`; its dksh step is the build's only one.
- `port/host/switch/pic_fast.h` (new): `pic_fast` flag logic (off/on/ab, `KHDAYS_PIC_TURN` 300, `_Static_assert`-
  pinned to idle's counter) + **FIX A's rule** (`khdays_pic_rest_full`/`khdays_pic_fast_slim`, below), plain C with
  `-DPIC_FAST_SABOTAGE` hooks.
- `onescreen_deko3d.c`: the rest tiles split into two sub-buckets — **piece-free → the slim `onescreen_rest.comp`,
  piece-reachable → the generated `onescreen.comp` with its piece walk** (its list past the slim's, read through
  `AT_PARAMS_SLIM`, a params copy with `split_full` shifted; the slim reads the canonical params — it needs the
  real backdrop). `pic_fast` off or the guard blocking: the generated shader draws both sub-buckets whole, exactly
  as before. Shader-load log line; the `pic:` line prints `pic_fast ab: on|off` next to the GPU time (fold_s and
  bucket_s kept). `pic_probe` deliberately not ported — only what pic_fast needs.
- `switch_sys.h`/`profile_switch.c`: `pic_fast = off|on|ab`, default off. `tools/tests/pic_fast_test.c` (new) +
  `tools/tests/pic_rest_test.cpp` (port).

## The 9 Dec visual bugs: what was checked, what was fixed
The three screenshot defects (tutorial menus overlapping, lower-screen map/area panel over the 3D, gray bar on the
pause menu) are, on test-tex's own evidence, **2D element-stream defects upstream of the picture pass**: they
survive `gpu2d_quads = off` (HANDOFF.md, 10 Dec midday) and are encoded in `accept_pause`/`accept_tutorial`.
pic_fast's code was nevertheless audited end to end for stale/wrong-region draws and skipped clearing; the audit
found **one real mechanism and fixed it (FIX A)** and cleared the rest:
- **FIX A — the slim shader has no piece walk.** `onescreen.comp` draws each tile's pieces from the per-tile
  lists; `onescreen_rest.comp` never walks them. Any piece-reachable tile the slim drew would show the atlas's
  **stale region where the piece belongs** — a panel/menu where it was, not where it is (the map/area-panel
  class). test-tex's pic_fold folds such tiles into the rest bucket whose tiles the slim draws, so pic_fast ON
  there can drop pieces. On this branch the rest tiles split piece-free/piece-reachable (above), the piece tiles
  keep the generated shader's walk, and the guard re-checks the fact from the bins themselves before the slim
  runs (a routing change cannot silently re-open the hole). Both rules are host-tested (`pic_fast_test`).
- **Texel walk:** fuzzed 200 000 texels against `port/gfx/onescreen.h`'s `ko_pixel_fast`/`ko_pixel` (the
  dual-target source both shaders are generated from) — byte-identical, every effect (images/native-fade,
  see-through, round, repeat, taps, keyed, 3D). Helpers byte-identical to the proven `onescreen_walk.comp`'s
  except the fuzz-covered region; `nx_texel` byte-identical to `onescreen.comp`'s; `ko_x3d`/`ko_backdrop` are
  trivial wrappers over the proven lookups.
- **Plumbing/order/clearing:** `main()`'s tile lookup, bounds checks, `imageStore` (alpha 1.0, as the generated),
  and the over2d handling (`Params.fast` lazy ground) replicate `ko_pixel` vs `ko_pixel_fast` exactly. The slim
  draws only its dispatched tiles — no skipped clear, no folded layers; the unsplit full-screen path is untouched;
  a failed shader load falls back to `onescreen.comp` and the pic: line says so.

## Tests (host, no game data, no GPU)
- `tools/tests/pic_fast_test.c`: PASS; `-DPIC_FAST_SABOTAGE` FAILs 19 checks (exit 1) — flag truth, the piece
  guard, the routing rule and the 300-picture turn cadence (`KHDAYS_PIC_TURN`, frame bit 0's flip).
- `tools/tests/pic_rest_test.cpp`: PASS, 200 000 fuzzed texels identical to `onescreen.h`; `-DPIC_REST_SABOTAGE`
  FAILs 199 texels (exit 1).

## settings.ini (hardware A/B) and the log lines
```
hd_pic_split = on
pic_fold = ab
pic_fast = ab
pic_buckets = on
```
9 Dec ab measurements (test-tex, pic_fast on vs off): rest dispatch **3.4–7.6 → 1.0–1.5 ms**, whole picture
**11 → ~5 ms**. Every 300 pictures one `pic:` line names the state the pictures RAN at:
```
hd: pic_fast's shader (onescreen_rest.comp, NNNNN bytes) ready
pic: the GPU's own time for the picture 4.12 ms each (pic_fast ab: on, hd_pic_split ab: on, ...); ...
```
Pass: `ab: on` windows measurably below `ab: off` ones with identical pictures; `animated N`/piece tiles unchanged.

## Build + honesty notes
NRO `build-switch/khdays.nro` (52 494 392 bytes; devkitA64, `/tmp/khdays-build.lock`): tls-check PASS,
dksh-check PASS (81 modules), bindings-check PASS, `Built`. Pre-build dry run: exactly 1 dksh step —
`onescreen_rest.comp`, the one added. Proven shaders' sources and .dksh untouched. Incident: the host's newer
ninja once rewrote `.ninja_log` on a dry run; recovered from hwtex2's copy after verifying `build.ninja`
command hashes match — the build then ran only its 38 gated edges.

# pic_fold — animated pictures fold into hd_pic_split's buckets (54a32906, base-1209)

## What changed (host code only, no shader sources touched)
- `port/host/switch/pic_buckets.h` (new): fold/bucket policy as plain C with `-DPIC_BUCKETS_SABOTAGE`
  hooks — ported from test-tex `ce2e6f79` plus this lever's two fixes.
- `onescreen_deko3d.c`: (1) `split_tiles` is piece-aware — a tile any piece can reach goes to the rest bucket
  (the generated shader's per-tile lists, the very piece walk that draws it unsplit); piece-free tiles by shape
  class as before. (2) Lean/walk dispatches on a folded picture bind `AT_PARAMS_FLAT`, a params copy with
  `backdrop_w = 0`, so their flat `backdrop_at` returns `Params.backdrop` — the animated picture's ground word
  exactly (gfx_render.c sets `backdrop = one->ground`; `uint(c*255+0.5)` round-trips it bit-exactly); the rest
  dispatch keeps the real params. (3) Settings `pic_fold`/`pic_buckets` (off/on/ab, ab flips ONLY this lever
  every 300 pictures) + counters: pictures the fold took, why-classification (off/no lean/no lists/animated/
  split), per-bucket tiles. Log truth (fbb24989): the pic: line says the state pictures RAN at.
- `tools/tests/pic_buckets_test.c` (new): gate truth table, why-ordering, bins piece-slice indexing, piece-aware bucketing, log truth. PASS clean; `-DPIC_BUCKETS_SABOTAGE` build FAILs 18 checks (exit 1).

## Expected saving (evidence: present.log, read-only)
Clean split windows **3.39 ms** (`300 split, 0 unsplit (animated 0)`) vs animated windows **15.69 ms each**
(`73 split, 227 unsplit (... animated 227)`); title screen `13.12 ms (animated 300)`. Today an animated picture
skips the split (split_tiles inspected shape lists only; the piece walk is dispatch-agnostic — same bins, same
`piece_at` per-tile and full-screen — so per-tile == unsplit output). Folded, its tiles ride the 3.4 ms path:
expected **~-3 ms mean** in animated scenes, **no ~12 ms spikes** on picture swaps, zero visual change.

## settings.ini (hardware A/B — only this lever flips)
```
hd_pic_split = on
pic_fold = ab
pic_buckets = on
```

## Log line to compare (one line per 300-picture window; `animated N` must be > 0 on BOTH ab turns)
```
pic: the GPU's own time for the picture 3.39 ms each (hd_pic_split ab: on, 73% plain tiles, hd_pic_fast off, hd_pic_walk on: 12% walked tiles, pic_fold ab: on); buckets: lean 146 walk 81 rest 73 tiles a picture, 300 split, 0 unsplit (off 0, no lean 0, no lists 0, animated 0)
```
Pass: folded animated windows ≤ ~6 ms (vs ~15.7 today); off turns reproduce today's `animated N` unsplit.

## Build + honesty notes
NRO `build-switch/khdays.nro` (devkitA64, `/tmp/khdays-build.lock`): tls-check PASS, dksh-check PASS; pre-build
dry run 0 dksh steps. `~/Desktop/khdays-port-pic` held a stale `wip-pic` worktree (pic_fast, finished 9 Dec):
archived untouched to `~/Desktop/khdays-port-pic-wip-archived`; nothing deleted.
