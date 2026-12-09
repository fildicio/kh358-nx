# pic-lw — the picture pass's 4.63 ms broken down (pic_fold, pic_buckets)

Working copy: `/Users/filippo/Desktop/khdays-port-piclw`, branch **`wip-pic-lw`** (from test-tex tip
`feced57a`). This report answers the brief "what is the remaining 4.63 ms made of, and can the picture
pass go lighter without a visual change". **The short answer: the 4.63 ms is within ~5% of the floor the
current shader set can hit at 3x/460 MHz; the buckets are each at their throughput floor and the split is
content-optimal. The 2–3 ms goal is not reachable in this pass without a visual change** — with one
exception worth chasing: *unsplit* pictures on animated-backdrop screens (title/menus) cost **~14.6 ms**
and are invisible in today's log lines (see §4). Nothing was deployed; both new flags default **off**.

---

## 1. What the 4.63 ms is made of — measured, not estimated

Method: the existing `pic_probe` stamps (barrier + timestamp after each of the picture's three dispatches)
already split the picture's GPU time per bucket. `logs/sd-1209-1428.log` ran `pic_probe = on`, so it holds
four windows of per-bucket times at exactly the target workload (picture 3x = 1026x576 = 590 976 texels,
460 MHz, 1032 tiles of 8 x 8 DS dots = 24 x 24 = 576 texels a tile). From those, per-tile rates; those rates
then predict every other window in the 1209 logs, including the 4.63 one.

**Per-bucket dispatch times** (`pic:` lines, sd-1209-1428.log; parts sum = the picture's own time):

| window | pic_fast | plain | walked | rest | lean ms | walk ms | rest ms | end ms | total ms |
|---|---|---|---|---|---|---|---|---|---|
| #2 (L2384) | ab on | 70% | 18% | 12% | 1.59 | 1.54 | 0.98 | 0.01 | 5.51* |
| #3 (L5118) | ab off | 79% | 8% | 13% | 2.07 | 0.63 | 3.43 | 0.01 | 6.15 |
| #4 (L8249) | ab on | 51% | 29% | 20% | 0.93 | 2.36 | 1.52 | 0.01 | 4.82 |
| #5 (L8575) | ab off | 52% | 29% | 19% | 0.95 | 2.41 | 7.59 | 0.01 | 10.96 |

\* window #2's probe parsed for 277 of 300 pictures (the other 23 split off); the other three sum exactly.

**Per-tile rates** (part ms / tiles, tiles = 1032 x %):

| bucket | #2 | #3 | #4 | #5 | rate |
|---|---|---|---|---|---|
| lean (plain tiles) | 2.20 | 2.54 | 1.77 | 1.77 | **1.8–2.5 µs/tile** |
| walk (walked tiles) | 8.29 | 7.63 | 7.89 | 8.05 | **~8 µs/tile** |
| rest, pic_fast on (slim) | 7.92 | — | 7.37 | — | **~7.6 µs/tile** |
| rest, pic_fast off (generated) | — | 25.6 | — | 38.7 | 26–39 µs/tile |

The rates are **flat across mixes that vary 4x in bucket share** — every bucket is per-texel
throughput-bound; there is no dispatch, scheduling or per-picture overhead hiding in them (the end barrier
is 0.01 ms and the probe parts sum to the total, so the gaps between dispatches are ~0).

**The 4.63 ms window** (sd-1209-1855.log L5945: `pic_fast on, 36% rest tiles`, `51% plain, 13% walked` =
526 lean, 134 walk, 372 rest tiles a picture):

| bucket | tiles | rate | ms | share |
|---|---|---|---|---|
| lean | 526 | 1.8–2.2 | **0.93–1.16** | 20–25% |
| walk | 134 | 7.6–8.3 | **1.02–1.11** | 22–24% |
| rest (slim) | 372 | 7.4–7.9 | **2.75–2.94** | 59–63% |
| end barrier | — | — | 0.01 | ~0% |
| **sum** | | | **4.7–5.2** | vs **4.63 measured** |

The model's other predictions check out: 1855's earlier window (69/19/12, 4.11 ms measured) predicts 3.7–4.2;
the four probe windows are the fit's own data. So the breakdown of the 4.63 is: **the rest tiles ~2.8 ms
(60%), the walked ~1.05 (23%), the plain ~1.0 (22%)** — 80% of the time is the half of the tiles that carry
effects (shrunk/taps, keys, see-through, repeat, multi-shape lists).

## 2. The three candidates, answered

1. **Can the buckets be tuned per frame / can plain absorb more rest tiles?** No — measured. The walk
   bucket exists to escape the generated shader (26–39 µs/tile); with `pic_fast` on, walk tiles cost the
   **same as slim-rest tiles (8.0 vs 7.6 µs/tile)**, so moving tiles between those two buckets is free
   either way and gains nothing. Tiles only get cheaper by entering the lean class, and lean's class is
   exactly what `onescreen_lean.comp` draws: no shape, or one unflagged, unkeyed, unshrunk shape (and
   `over2d` off). In the 4.63 scene 36% of tiles carry effects only the rest shaders implement. The split
   is content-optimal for this shader set; beating it needs new shaders (each needing the pic_rest_test
   proof) or fewer pixels.
2. **Can the dispatch count be cut by batching?** There are 3 dispatches and 0 barriers between them
   (only `pic_probe` adds its measuring barriers); the measured gap budget is ~0.01 ms. Batching classes
   together would need one shader for two classes (new shader territory). What *is* cheap and now coded:
   fold the walked tiles into the rest dispatch (`pic_fold`, §5) — 3 dispatches and 3 binds become 2, at
   predicted-zero cost, with the A/B on hardware to prove the prediction.
3. **Fill-rate floor** — §3.

## 3. The fill-rate floor, and what it means for the 30 FPS budget

- **A whole picture of trivial (lean-class) tiles costs 1.8–2.3 ms at 3x/460 MHz** (1032 tiles x 1.8–2.5
  µs). Hardware corroboration independent of the probe: the `gpu frame` tallies put the picture's median at
  **2.47 ms** on full frames (1855 L2570). Per texel that is ~3.4 ns, and each texel already reads the 2D
  engine image + text, finishes the 3D (4-tap `smooth3d` whenever `scale3d != scale`, i.e. under dyn_res),
  samples the backdrop, and writes RGBA8 — roughly 30–60 B/texel, 18–35 MB a picture. Against the Switch's
  ~20+ GB/s effective bandwidth that is 0.9–1.8 ms of pure traffic, so even the trivial composite is
  within ~2x of the bandwidth floor: there is no slack left in the fetch chain.
- **The 4.63 mix's floor with this shader set is ~4.3–4.5 ms** (its buckets at their flat rates). The
  measured 4.63 is within ~5% of it. Reaching 2–3 ms would require the effect-bearing tiles (3.8 of the
  4.6 ms) to cost what trivial tiles cost — i.e. deleting the shape walk, taps, keys and blends those
  tiles exist for, or drawing fewer pixels (picture 3x -> 2.5x is -31% pixels but is a visual change).
- **30 FPS budget at 460 MHz:** 33.3 ms a frame. With the 2D and 3D at their targets (~4 + ~17 ms) the
  picture's 4.6 fits comfortably; shaving it to 2.5 saves ~2 ms (~6% of the budget) and is not the
  make-or-break — the 2D is. **Verdict: on gameplay frames the picture pass is done; further work here is
  churn.** The one exception is §4, which alone blows the budget on the screens it affects.

## 4. The anomaly worth chasing: unsplit pictures (~14.6 ms) the log lines hide

Every 1209 log's *first* window shows ~14.2–14.7 ms pictures under a misleading `100% plain tiles`
(1350 L711: 14.53; 1359 L740: 14.17; 1855 L905: 14.73) or `0% plain` (1428 L561: 14.63). In 1428 that
window ran `pic_probe = on` yet printed **no** probe suffix: `drawn_probe` was never set, i.e.
`split_words_n == 0` on all 300 pictures — **the whole window ran the unsplit fallback** (generated
`onescreen.comp` over the full screen) at 14.63 ms, matching the pre-split "picture 11 ms" era. In the
other logs the split ran on *some* pictures (those windows' "100% plain" tiles belong to them) but the
300-picture mean is still 14.7: most pictures in the window are unsplit and **the % lines cannot see
them** — unsplit pictures add to the time but to no bucket. The `hd: the GPU's own timeline ... picture 2.5
ms each of 20` line agrees: it samples only frames with a drawn 3D (onescreen_switch.c's `tl_had_3d`),
which on those screens are the few split ones. The picture's time is bimodal per frame (the `gpu frame`
tallies: picture med 2.47 on composed frames vs 4.94 on reuse2d-skipped ones).

Why a picture does not split (`split_words_n == 0`): `hd_pic_split` off / its ab turn off, `onescreen_lean.comp`
not loaded, no CPU tile lists (`hd_cull cpu` gave up), or **an animated backdrop** (`backdrop_w && animated`:
the situation's animated picture atlas + pieces, `ui/composition.h`) — the last one is the title/menu case.
The pieces move per frame and only the generated shader walks them, so the whole picture falls back.

Fix direction (designed, not coded — it needs a new shader, out of this session's zero-risk scope):
split animated pictures tile-wise. Tiles no piece can reach are ground-only and could go to lean; the lean
shader's `backdrop_at` samples the *static* backdrop image, so an animated-ground variant (flat
`Params.backdrop` colour + the 3D, pieces' tiles excluded) is needed, and piece-reachable tiles stay on the
generated shader's per-tile lists. Expected: **14.5 -> ~2–3 ms** on title/menu/cutscene screens, which are
a third of this log's pictures. The alternative lever — skip the whole pass when no input changed (still
screens) — is bigger and touches the present/scheduling domain another agent owns.

## 5. What changed (both flags default off; behaviour byte-identical until set)

| Flag (settings.ini) | What |
|---|---|
| `pic_fold = off\|on\|ab` | The walked tiles (`hd_pic_walk`'s class) join the rest tiles' dispatch when `pic_fast`'s slim shader draws it — one bind and one dispatch less a picture. **The picture is the same**: `onescreen_rest.comp` is proven texel-for-texel against `gfx/onescreen.h`'s `ko_pixel`/`ko_pixel_fast` over every effect (pic_rest_test, 200 000 texels — the walk class is a subset). Predicted free (walk 8.0 vs slim-rest 7.6 µs/tile); `ab` measures the pair. **For the pair set `pic_fast = on`; never `ab` both** (their turns coincide, the pairs confound — the 2D ab rule's twin). |
| `pic_buckets = off\|on\|ab` | The `pic:` line gains the tiles each dispatch drew a picture, the pictures the split left out with *why* (off / no lean / no lists / animated), and — with `pic_probe = on` — each dispatch's own µs a tile. Diagnostic; the counters are the CPU's (no new stamps, no barriers; the rates read pic_probe's stamps when those are on). |

Files touched: `port/host/switch/pic_buckets.h` (new, the decisions + sabotage hooks),
`tools/tests/pic_buckets_test.c` (new), `port/host/switch/onescreen_deko3d.c` (the split's walk parameter
gated on the fold, the counters, the `pic:` line), `port/host/switch/include/switch_sys.h` and
`port/host/switch/profile_switch.c` (the two settings, the repo's flag pattern). **Untouched: every shader
and .dksh (byte-identical), `compose2d_deko3d.c`, `hd_deko3d.c`, `onescreen_switch.c`, `pic_fast.h` and its
test.** The 4.63 path itself is not altered: with both flags off, `split_tiles` gets `walk_ready && !0` and
the log line is exactly the old one.

**Expected present.log lines** (`pic_fast = on`, `pic_probe = on`, `pic_fold = ab`, `pic_buckets = on`):

```
settings: pic_fast=on pic_probe=on pic_fold=ab pic_buckets=on
pic: the GPU's own time for the picture 4.55 ms each (pic_fast on, pic_fold ab: on, 49% rest tiles); probe (300 pictures): lean 0.95, walk 0.01, rest 3.86, end 0.01 ms; buckets: lean 526 walk 0 rest 506 tiles a picture, 297 split, 3 unsplit (off 0, no lean 0, no lists 0, animated 3); rates: lean 1.8, walk 0.0, rest 7.6 us a tile
pic: the GPU's own time for the picture 4.63 ms each (pic_fast on, pic_fold ab: off, 36% rest tiles); probe (300 pictures): lean 0.95, walk 1.07, rest 2.60, end 0.01 ms; buckets: lean 526 walk 134 rest 372 tiles a picture, 300 split, 0 unsplit (...); rates: lean 1.8, walk 8.0, rest 7.6 us a tile
```

The `ab` pairs to read: `pic_fold ab: on` vs `ab: off` at the same scene — predicted equal within noise; if
`on` is ever slower, `pic_fold = off` is the answer and the walk dispatch stays. The anomaly's expected line
(title screen, `pic_buckets = on` alone):
`... 14.60 ms each (pic_fast off, 0% rest tiles); buckets: lean 0 walk 0 rest 0 tiles a picture, 0 split, 300 unsplit (off 0, no lean 0, no lists 0, animated 300)`.

## 6. Tests (worktree root, host cc, no game data, no GPU)

- `tools/tests/pic_buckets_test.c` — **PASS: pic_fold's gate and pic_buckets' way** (exit 0): the fold never
  without pic_fast's slim shader this picture; off/on/ab as said; the split's fate classified first-failure-
  wins (off > no lean > no lists > animated); the probe's parts read as the dispatches' µs a tile (614.4
  ticks a µs; empty buckets refused; a folded picture's walked tiles counted in its rest).
  - Sabotage `-DPIC_BUCKETS_SABOTAGE` (ab ignores its turn, the fold drops its pic_fast gate, every picture
    blamed on animation, the rest rate read from the walk part): **FAIL: 13 checks**, exit 1.
- Regression, unchanged and still green: `pic_fast_test` **PASS**; `pic_rest_test` **PASS: 200000 texels the
  same as onescreen.h's ko_pixel_fast and ko_pixel** (its sed-extracted region also confirms
  `onescreen_rest.comp.glsl` is untouched).

## 7. Switch build

Under `/tmp/khdays-build.lock/build.lock` (Python fcntl): `scripts/build-switch.sh` on the worktree —
**exit 0** with the expected gate lines (tls-check, dksh-check, `Built ... khdays.nro`).

## 8. For the next agent

- The picture pass's gameplay number is done at ~4.6 ms (floor ~4.3). Read `pic_fold`'s pair once (predicted
  free; if so, turn `pic_fold = on` and the walk dispatch is gone for good), then leave the pass alone.
- The real picture work is §4: animated-backdrop screens at ~14.6 ms, hidden by the current lines.
  `pic_buckets = on` turns the suspicion into a count on the very next session; the piece-aware split (or
  still-picture reuse) is the fix.
- If anyone revisits the 4.63 anyway: the lever with headroom is the picture's scale (3x -> 2.5x is -31%
  pixels) — a visual change, so it belongs with a user-facing quality setting, not here.
