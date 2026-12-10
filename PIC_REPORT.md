# pic_fold — animated pictures fold into hd_pic_split's buckets (lever-pic, base-1209)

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
