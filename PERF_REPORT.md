# PERF_REPORT: the 2D compose's 22.1 ms decomposed, the untested flags' verdict, and the road to ~10 ms

Branch `wip-perf` (from `test-tex` tip `e4c48512`). Target log `logs/sd-1210-1034.log` (the card,
10 Dec, `hd_2d_scale=2`, gpu 460 MHz). The mission: decompose the 2D compose's 22.1 ms GPU cost,
verdict on the two never-tried levers (`gpu2d_screen_rows`, `gpu2d_hoists`), quantify
`hd_hw_tex2d`, squeeze the C-side waste, and say honestly whether ~10 ms is reachable.

## 0. Verdict first

1. **~10 ms is reachable, but essentially only through `hd_hw_tex2d = on`.** It replaces the
   kd_hd_colour SSBO walk -- the 1 Dec probe puts those reads at ~55% of the compose's cost -- with
   one `textureLod` per sample (`compose2d_split_empty_hw`, a proven, byte-identical .dksh that
   already ships; enabling it is a C-side flag). Predicted 2D: **10.5-13 ms** from 22.1 (the range
   is the probe's 3x ratio carried to 2x). It has known look deltas (HWTEX2D_REPORT: +/-1 channel
   at hard edges, 1-texel tile seams) that QA must accept.
2. **The two untested flags are predicted NET LOSSES as "on" states in field scenes** (Section 2):
   both replace `gpu2d_empty`'s variant and `hd_hw_tex2d`'s with their own (no combined .dksh
   exists and new shaders are forbidden), and `gpu2d_empty` is the flag that took engine A's
   PRE_EACH dots from 100% to ~9% (HANDOFF §9). They are safe and measurable as `ab`, but only in
   pairs that do not confound (Section 2.3). Do not ship them on.
3. **Without `hd_hw_tex2d` the floor is ~21-22 ms.** The remaining C-side waste (Section 4) is
   worth ~0.3-1.5 ms combined and does not touch the walk. "Cannot reach ~10 ms without the hw
   variant" is the rigorous answer for the flag-only path.
4. **The picture's 8.9 ms in the target window is both anomalies at once** (Section 5): 100 of 300
   pictures animated-unsplit at the ~14.6 ms anomaly rate (PICLW_REPORT §4) and the 200 split ones
   at ~6.0 ms, above the 4.63 ms floor, because 43% of their tiles take the rest path. Fixing the
   animated-unsplit pictures is worth **-2.85 ms** on the picture's average; it is PICLW's domain.
5. **Projection:** 2D 22.1 -> 10.5-13 (`hd_hw_tex2d` on), picture 9.5 -> ~6.6 (PICLW's animated
   fix), so the 2D-start->picture-end span 33.2 -> **~21-24 ms** against the 33.3 target: 30 FPS
   with ~10 ms margin. Flags alone: 33.2 -> ~32.5; not worth the risk.

## 1. The 22.1 ms decomposition

The gpu2d window's own stamps (`compose2d_deko3d.c` wait: `stamp[3]-stamp[1]` = total,
`stamp[5]-stamp[1]` = dots pass, 614.4 MHz ticks; each ReportCounter is a {value, timestamp} pair).
Window 8 of the log (line 9327, the target's): **total 21.60 ms, dots pass 8.70, pixels pass 12.90**
(the timeline's 22.1 is its own mean over 271 pictures vs this window's 21.60 over 300 composes --
different samples of the same frames; the decomposition uses the window's stamps).

| path | dispatch | shader module | ms | share | driver |
|---|---|---|---|---|---|
| dots pass | `PASS_DOTS`, W/8 x H/8 threadgroups x 2 engines (one thread = one DS dot, ~98k threads) | `compose2d_split_empty.comp` (the pick; `compose2d.hlsl` PASS_DOTS) | 8.70 | 40% | one `kd_pixel`/dot to write the PRE_* verdict; `kd_hd_colour`'s walk where the empty map does not early-out |
| pixels pass | `PASS_READ`, W/8 x H/8 x 2 engines, one thread = one DS dot looping its scale^2 = 4 places | `compose2d_split_empty.comp` (PASS_READ) | 12.90 | 60% | PRE_EACH dots pay the full `kd_pixel` per place (25% of engine A's dots, 5.7% of B's); PRE_SAME dots store the cached colour; kept dots skip |
| quads (inside the interval) | 1 fix dispatch + 2 raster draws x 2 engines | `quads2d_fix.comp`, `quad.vert/frag` | ~0.5-1 (est.) | ~3% | `hd_2d_quads=on`: 6.1 quad-safe elements a frame leave the walk, 11.9 stay (log 9329-9330) |
| barriers, stamps, copies | 5 full barriers, 3 counter reports, census copies (2 frames per 300) | - | ~0.3-0.8 (est.) | ~3% | DkBarrier_Full serializes L2; measured inside the interval |

**Where the walk's cost sits** (the 1 Dec probe on the big compose at 3x -- real 68.5 ms, no HD
tiles 30.8, no elements 46.1): the HD-tile reads (`kd_hd_colour`'s SSBO level walk + scattered
texel reads) are **~55%** of the compose, the element fold (`kd_element`'s slot/coverage walk per
place) **~33%**, layers + OAM + merges ~12%. Carried to 22.1 at 2x: **~12.2 / ~7.3 / ~2.6 ms**.

**The scene spread** (all 8 windows; total at Nx, dots pass -> pixels pass):

| line | total | dots | pixels | census "at each place" A / B | scene |
|---|---|---|---|---|---|
| 410 | 6.97 | 5.87 | 1.10 | 100% once | menu-like |
| 1905 | 15.27 | 6.93 | 8.34 | 100% once | field |
| 2692 | 28.36 | 10.03 | 18.33 | A 9.2% / B 72.6% | worst pixels window |
| 4808 | 17.20 | 6.88 | 10.32 | 100% once | field |
| 7025 | 9.10 | 3.73 | 5.37 | 100% once | field (light) |
| 8402 | 25.29 | 7.39 | 17.90 | - | field |
| 9021 | 21.39 | 7.00 | 14.39 | - | field |
| 9327 | 21.60 | 8.70 | 12.90 | A 25% / B 5.7% | target window |

The pixels pass is the scene-dependent part (1.1 -> 18.3 ms) and tracks the PRE_EACH share; the
dots pass is flatter (3.7-10). The target window is a mixed-census window: engine A at 25% PRE_EACH
is what makes its pixels pass 12.9.

**Caveat, stated once:** the stamps are wall intervals on one GPU and the 2D overlaps the 3D's
stamps by 12.0 ms in the target window ("the three passes' stamps sum 44.58 over their union 33.34,
11.24 counted twice"). Removing X ms of 2D work still shortens the span by ~X (everything downstream
starts earlier), but the 22.1 is an interval, not exclusive execution.

## 2. The untested flags: what they are and what they are worth

Both are C-side planning over the same proven shader family (`compose2d_split_*` variants, all
already built and byte-identical):

- **`gpu2d_screen_rows`** (compose.h `KD_GPU2D_SCREEN_ROWS`, `compose2d_split_rows[_tex]`): the
  split compose's element walk tests per-row element masks (`KD_SCREEN_ROW`, written by write_desc)
  instead of every element at every place. It prunes the **element fold** (~33% of the walk).
- **`gpu2d_hoists`** (compose.h `KD_GPU2D_HOISTS`, `compose2d_split_hoists[_tex]`): the walk's
  per-dot plan captured once per dot (the dots pass) and re-used at each of the dot's places,
  instead of every place re-walking the dot. It prunes the **redundant per-place walks** of
  PRE_EACH dots (the pixels pass pays up to 4 walks/dot today).

### 2.1 The family exclusivity (the central trade-off)

The proven .dksh set has **no combined variant**: `compose2d_split_empty[_hw]` (the empty map +
hw tex), `compose2d_split_rows*`, `compose2d_split_hoists*` are alternatives in one pick chain
(`compose2d_deko3d.c` submit). `gpu2d_hoists` or `gpu2d_screen_rows` on therefore **silently
disables `gpu2d_empty` and `hd_hw_tex2d`** -- and `gpu2d_empty` is the biggest win in the whole
flag history (HANDOFF §9 Dec: engine A's PRE_EACH dots 100% -> ~9% in field frames, the reason the
census reads "once 90.8%").

Cost model per DS dot (W = one full `kd_pixel` walk; 2x = 4 places; field frame, engine A mix):

| config | dots pass | pixels pass | total walk-equivalents/dot |
|---|---|---|---|
| today (`gpu2d_empty=on`) | ~0.15 W (7-25% PRE_EACH walk the rest early-out) | ~0.4 W (PRE_EACH 25% x 4 walks + PRE_SAME stores) | ~0.55 W |
| `gpu2d_screen_rows=on` (no empty) | ~0.8-1.0 W (100% PRE_EACH, fold pruned) | ~3.2 W (every dot x 4 places walks, pruned fold) | ~4 W |
| `gpu2d_hoists=on` (no empty) | ~1.0 W (every dot walked once, plan kept) | ~0.2 W (places apply the plan) | ~1.2 W |
| `hd_hw_tex2d=on` (empty kept) | ~0.07 W-equivalent (walk -> textureLod) | ~0.2 W-equivalent | ~0.27 W-equivalent |

**Verdict** (the untested flags the mission asked for):

- **`gpu2d_screen_rows` = on: predicted NET LOSS, roughly doubling to quadrupling the 2D in field
  scenes** (the lost empty map turns every clear dot PRE_EACH; the 1209 captures measured engine A
  at 100% PRE_EACH without it). Its own pruning (part of the 33% fold) cannot pay for that. Risk if
  enabled: the frame budget dies first in exactly the field frames that run 30 FPS today.
- **`gpu2d_hoists` = on: predicted net loss, but the interesting one** -- it is the only lever that
  also fixes the pixels-pass explosion its own exclusivity creates (plans replace the per-place
  rewalks), so it may land near break-even (~1.2 W vs today's ~0.55 W: still ~2x the walk
  equivalents). It would only win with `gpu2d_empty`'s summaries *inside* its variant, which needs
  a new shader (forbidden).
- **Both are safe to measure as `ab`** (their planning code is unchanged C, the variants are proven;
  `perf_pick_test` proves the pick never stages two families at once). Expected savings *isolated*
  (both arms without empty, clean pair): rows saves the pruned fold share, **~1-3 ms off a ~25-30 ms
  no-empty baseline** -- a positive relative result that still loses to today's absolute number.

### 2.2 What the census says the flags would face

Target window: engine A 75% once / 25% at-each-place, B 94.3% / 5.7% (lines 9332/9337). The 25% of
engine A is the pixels pass's whole workload; hoists would attack exactly it (the 4-place rewalks),
but only at the price of the empty map that keeps the other 75% cheap. Net: see the table.

### 2.3 The A/B designs that are not confounded

`lever_turn` bits (compose2d_deko3d.c): bit 0 shared by `gpu2d_split`/`gpu2d_screen_rows`/
`gpu2d_empty`/`hd_2d_gl`, bit 1 `hd_2d_texcache`, bit 2 `gpu2d_hoists`, bit 3 `hd_hw_tex2d`. Never
ab two flags sharing a bit together. The measuring inis (each window is one clean 300-compose
timing, tagged in the gpu2d: line):

- rows isolated: `gpu2d_split=on gpu2d_empty=off gpu2d_screen_rows=ab gpu2d_hoists=off` (bit 0
  turns rows; both arms are no-empty, the pair rows-vs-split is clean).
- hoists isolated: `gpu2d_split=on gpu2d_empty=off gpu2d_hoists=ab gpu2d_screen_rows=off` (bit 2).
- rows vs empty (the mixed pair the shared bit 0 gives for free): `gpu2d_split=on
  gpu2d_screen_rows=ab` with `gpu2d_empty=on` turns both together -- odd windows rows (empty
  dropped), even windows empty. Legible now that the picks line reports the drops, but it answers
  "rows or empty?", not "rows vs baseline".

## 3. `hd_hw_tex2d`: expectation and a readable A/B

**What it does** (HWTEX2D_REPORT): `compose2d_split_empty_hw` replaces `kd_hd_colour`'s SSBO level
walk + scattered texel reads with one `textureLod` per sample from `hd_hw_tex`'s own images
(binding 8, `khdays_hd_nx_image_handles`). It rides the empty variant (`gpu2d_split=on
gpu2d_empty=on`), needs `khdays_hwtex_ask` answered (images current), and keeps the walk for
pictures with no image. Look deltas: +/-1 channel at hard edges, 1-texel tile seams, alpha-0 bleed
(HWTEX2D_REPORT "Look differences").

**Expected saving:** the probe's ~55% HD-read share of the compose -> 22.1 becomes **10.5-13 ms**;
HWTEX2D_REPORT's own shading-rate argument agrees (the walk is the top cost in both passes). The
dots pass (8.70) halves-or-better (its walk share is the same), the pixels pass (12.90) likewise
where PRE_EACH dots walk.

**The lever bug and its fingerprint** (owned by `wip-lever`; fixed here through the tested helper,
see Section 6): the window-close advance condition listed nine ab flags but **not `hd_hw_tex2d`**,
so with `hd_hw_tex2d=ab` as the only ab flag `lever_turn` never advanced. sd-1210-1034 is exactly
that session: the settings echo reads `hd_hw_tex2d=ab` (line 8) while all eight windows read
`hd_hw_tex2d off` and `"the lever off or ab's off turn all window"` (line 9328) -- the variant took
0 composes.

**Second trap, now documented in `gpu2d_pick.h`:** bit 3 flips every **eight** windows (bit N
flips every 2^N), so even with the turn fixed the first eight windows are one state. An A/B run
needs **16 windows** (~4800 composes) or paired `=on` / `=off` sessions.

**The log lines are readable regardless** (they render whether or not the turn moves):

```
gpu2d: ... gpu2d_empty on, gpu2d_quads off, hd_hw_tex2d on        <- this window's lever states
gpu2d: the variants picked: split 0, rows 0, hoists 0, hoists+rows 0, empty 0, hw 300,
       none 0 of 300 composes' main dispatches; asked but dropped: empty 0, hw 0   <- what RAN
gpu2d: hd_hw_tex2d: the variant took 300 composes of the last 300; its last ask had ...
```

Before this branch the middle line did not exist and the lever echoes alone were ambiguous (they
said what was asked, not what ran) -- the sd-1210-1034 window at line 155 is the proof: the log
echoed `gpu2d_empty on` while every compose ran whatever the pick chose, unrecorded.

## 4. The C-side waste sweep (item 3)

- **Dispatches per compose** (target config): 4 (dots + pixels x 2 engines). `hd_2d_dirty=on`
  partials add a rect dispatch per step; when the "whole 3D" form applies (`only its 3D` 199/299
  composes for engine A) the dots step runs **whole + rect** (2 dispatches) and the pixels step
  runs whole (1): 3 per engine. No redundant full compose was found: `reuse2d`/`hd_2d_reuse` skip
  composes whose verdicts are unchanged (B: "reused whole 221" of 298).
- **Barriers per compose:** 5 DkBarrier_Full with `hd_2d_quads=on` (dots->pixels, steps->quads
  fix, fix->draws, draws->copies, final L2Cache), 3 without the quads. Each Full barrier
  serializes and flushes L2; on the 460 MHz budget ~0.1-0.3 ms of the interval. Removing the
  draws->copies one (copies only run at 1x) is the one safe candidate: ~0.1 ms. Not a lever.
- **Descriptor/buffer uploads:** one `dkCmdBufAddMemory(fixed, AT_CMD, 0x10000)` per compose (the
  recorded command list) and per-compose memcpys of descs/params (~10 KB) into the mapped block --
  CPU-side, beside GPU work; the window-thread split (line 9318) puts the **2D record at 1.0 ms
  CPU** ("2D submit 1.0"), 3D 2.2, picture 0.3. The CPU record is not the bottleneck; the split
  beat already measures it (`window split` line every 300 pictures), no new instrumentation owed.
- **`gpu2d_empty` handling:** on and doing its job (Section 2.1); its one defect was that the
  pick could drop it silently (hoists/rows/texels on) while the log echoed "on" -- fixed by the
  picks/drops line.
- **The leftover ~5.x ms GPU idle before the 2D** (gaps line 9323: 5.35 ms each of 268): wake
  3.92 ms (the publish->take handoff, `wake_first`'s target -- it was `ab` in this session), settle
  2D 0.01, settle 3D 0.00, HD sync 0.00, 2D record 0.00, and the ledger's queue/after-picture pair
  (+18.39 / -16.97) is IDLE_REPORT's accounting artifact ("gap 2"), not idle. IDLE_REPORT's verdict
  stands: `wake_first` is the one lever and it already attacks the 3.92 ms part; the residual is
  the game's own publish timing. Nothing new C-side.

## 5. The picture's 8.9 ms: which anomaly applies (answer: both)

`pic:` lines of the eight windows (picture ms, split/unsplit, animated):

| line | pic ms | split | unsplit (animated) | rest tiles % | implied split-pic ms | implied unsplit-pic ms |
|---|---|---|---|---|---|---|
| 423 | 13.12 | 0 | 300 | 0% | - | 13.12 |
| 1919 | 7.56 | 231 | 69 | 26% | ~5.3 | ~13-15 |
| 2706 | 4.93 | 300 | 0 | 18% | 4.93 | - |
| 4822 | 3.21 | 300 | 0 | 27% | 3.21 | - |
| 7038 | 3.72 | 300 | 0 | 25% | 3.72 | - |
| 8415 | 3.72 | 300 | 0 | 48% | 3.72 | - |
| 9035 | 5.18 | 288 | 12 | 18% | ~4.4 | ~14 |
| 9341 | 8.90 | 200 | 100 | 43% | ~6.0 | ~14.6 |

Target window (9341): 100 of 300 pictures animated-unsplit at the PICLW_REPORT §4 anomaly rate
(~14.6 ms), 200 split at ~6.0 ms -- above the 4.63 ms floor because 43% of their tiles take the
rest path (PICLW_REPORT's bucket analysis). Decomposition of the 8.90: **~2.85 ms is the
animated-unsplit penalty** (what the average would drop to if all 300 split at 6.0), **~1.4 ms is
the rest-tiles share above floor**. Both belong to PICLW's levers (`pic_fold` was `ab` in the
session; the split-out "animated" reason is in the buckets line). Handing off: fixing the animated
pictures' split is worth -2.85 ms average on the picture and it is the single biggest item left
after `hd_hw_tex2d`.

## 6. Changed code and the host tests

**Code (all C-side; no shader, .dksh or proven-file touched -- `git diff` shows no `port/shaders`,
`port/gfx/compose.h` or `.dksh` change):**

1. **`port/host/switch/gpu2d_pick.h`** (new): the variant pick chain moved verbatim from
   `compose2d_deko3d.c` into host-tested plain C -- the pick, the ab lever resolution
   (`khdays_gpu2d_lever`, one bit per pair), the turn-trigger list
   (`khdays_gpu2d_turn_triggers`, with `hd_hw_tex2d` in it), the rows-mask gate
   (`khdays_gpu2d_rows_masks`), the drops accounting (`khdays_gpu2d_pick_drops`) and the window
   tally. Every function has a `PERF_PICK_SABOTAGE` twin that gets the policy wrong.
2. **`port/host/switch/compose2d_deko3d.c`**: the submit's pick runs through the header (the
   shader selection is the pick's output, so policy and dispatch cannot drift); the `gpu2d:`
   window gains the picks/drops line ("what RAN"); the window-close turn advance uses
   `khdays_gpu2d_turn_triggers` (**the `hd_hw_tex2d` ab fix** -- flagging for `wip-lever`: this is
   the one line of the turn machinery changed here, revert it if your branch lands its own);
   write_desc's rows-mask gate uses `khdays_gpu2d_rows_masks` (same value, now tested); the
   `hd_hw_tex2d_on` comment no longer claims "odd turns" (bit 3 is 8+8).
3. **`tools/tests/perf_pick_test.c`** (new): the policy's host test (see below).

**Host tests** (host cc, no game data, no GPU):

```
cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/tests/perf_pick_test \
   tools/tests/perf_pick_test.c && build/tests/perf_pick_test        -> perf_pick_test: OK
cc ... -DPERF_PICK_SABOTAGE ... && build/tests/perf_pick_sabotage   -> perf_pick_test: 123 FAIL (exit 1)
```

Coverage: the pick's truth table on the loaded variants; the family exclusivity over the whole
input space (an empty pick never stages hoists/rows/texels; a hoists/rows pick never stages
empty/hw; every silent replacement counted as a drop); the ab pair distances (hw's pairs eight
apart opposite state, hoists' four, bit 0 shared so rows and empty can never be timed apart); the
turn triggers (an `hd_hw_tex2d`-only ab must tick); a 16-window session replay (the fixed turn
gives 8 empty + 8 hw windows in pairs; the sabotaged turn reproduces the sd-1210-1034 fingerprint:
one state all windows); the rows-mask gate; the window tally. The sabotage build must -- and does --
fail on every one of those.

**Build evidence** (the Switch build after these commits, shared flock, 10 Dec): `tls-check: PASS,
301 thread-pointer call sites, the probe's pair present`; `dksh-check: PASS, 82 modules, all
headers sane, no unproven driver constbufs`; `Built build-switch/khdays.nro`. The dksh-check's
82-module pass is the byte-identity gate on the proven shaders' outputs.

**Expected A/B log lines** (16-window `hd_hw_tex2d=ab` run after this branch):

```
gpu2d: ... gpu2d_empty on, gpu2d_quads off, hd_hw_tex2d off
gpu2d: the variants picked: split 0, rows 0, hoists 0, hoists+rows 0, empty 300, hw 0, none 0
       of 300 composes' main dispatches; asked but dropped: empty 0, hw 0
...  (windows 1-8: bit 3 still off)
gpu2d: ... gpu2d_empty on, gpu2d_quads off, hd_hw_tex2d on
gpu2d: the variants picked: split 0, rows 0, hoists 0, hoists+rows 0, empty 0, hw 300, none 0
       of 300 composes' main dispatches; asked but dropped: empty 0, hw 0
```

The pairs to compare are windows 8 apart (same scene position, opposite states). If the turn
machinery regresses, the fingerprint is unmistakable: the picks line reads `hw 0` and the lever
echo one state in every window.

## 7. Projection (honest)

| scenario | 2D | picture | span (2D start -> pic end) | vs 33.3 |
|---|---|---|---|---|
| today (sd-1210-1034) | 22.1 | 9.5 | 33.2 | at the edge |
| + `hd_hw_tex2d=on` (predicted) | 10.5-13 | 9.5 | ~22-25 | ~10 ms margin |
| + PICLW animated fix (predicted) | 10.5-13 | ~6.6 | ~19-22 | ~13 ms margin |
| flags only (rows/hoists on) | worse (Section 2) | 9.5 | >33 | fails |
| C-side trims only (Section 4) | ~21 | 9.5 | ~32.5 | fails |

So: **the ~10 ms 2D is reachable C-side-only in the letter of the rule (the variant is a proven
byte-identical .dksh, the lever is C) but not without `hd_hw_tex2d`**, and it costs the known look
deltas. The untested flags do not help and must not be shipped on. If QA rejects the hw look
deltas, the honest floor without shader changes is ~21-22 ms and the 30 FPS goal is not met by the
2D compose alone -- the picture fix and the 12 ms 2D/3D overlap (Section 1's caveat) would then be
the remaining span levers.

**Play checklist** (next log, for whoever measures): (a) `gpu2d_split=on gpu2d_empty=on
hd_hw_tex2d=ab`, 16 windows, compare windows 8 apart; (b) `gpu2d_split=on gpu2d_empty=off
gpu2d_screen_rows=ab gpu2d_hoists=off` for the rows pair; (c) `gpu2d_split=on gpu2d_empty=off
gpu2d_hoists=ab gpu2d_screen_rows=off` for the hoists pair. Every window's picks line records what
ran; the sabotage-tested policy guarantees the pairs are clean.
