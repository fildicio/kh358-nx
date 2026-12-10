# SKIN_REPORT — the game step's skin slice (branch `wip-step-skin`)

The step's decomposition (IDLE_REPORT.md's `step:` line, the wip-idle-gaps build): a 32.56 ms busy
step = **skin 14.37 + capture 14.42 + pose 3.31 + cloth 0.46**, and `gap_split_test` holds the
residual at 0.00. This report answers the contradiction in that skin number, shows what the slice
is made of, and delivers this round's cuts. Skin + pose + cloth are this slice's targets; capture is
wip-step-capture's.

## 1. The contradiction: `gpu_skinning = on` yet 14.37 ms in skin

**The flag is not dead. It is carrying the slice, and 14.37 ms is what surrounds it.** With the
flag off, skin would cost about **25 ms a step** — the kernel already saves ~11 ms of every busy
frame's skin.

Code proof of what the slice is: `step:`'s skin is `KHDAYS_PHASE_MODEL_SKIN` (`phases.c` top[0]),
which is `models.cpp` `draw()`'s per-mesh draw loop (the `skin_at` span). That loop is exactly what
`gpu_skinning` targets: mod models. The decomp game's own character skinning is not in this slice at
all. Per mesh the loop does:

- bookkeeping: the mesh's picture/scroll, box and frustum culling, the gate tests and `gpu_safe_box`
  (`models.cpp` ~1488–1613);
- the kernel request: `send(nullptr)` → `khdays_host_gpu_skin` → `khdays_skin_nx_request`
  (`models.cpp:1615`, `skin_deko3d.c`) — the params blob, palette copy, the rows' degenerate fill;
- then one of three paths: the whole mesh from the kernel's rows (**sk records**), the mesh split
  per triangle for `gpu_skin_partial` (**sk partial**), or the CPU skinning everything (**sk cpu**);
- every 300th draw of a model, a **throwaway CPU skin of the whole draw** — timed, discarded, and
  reported as the `gpu_skinning:` line's "CPU saved" estimate (`models.cpp:1688`).

Log proof the flag is alive (logs/sd-1209-1855.log, device settings with every `gpu_skin*` on):

| line | evidence |
|---|---|
| 1372 | `gpu_skinning: on (one dispatch a frame; the finished rows the native 3D draws)` |
| 7339 | `gpu_skinning: 151 meshes, 98422 vertices, GPU 6.12 ms, CPU saved 11.35 ms (gpu_skin_needed: 300 of 300 frames by the lean kernel)` |
| 5160–5162 | busiest tally window: 25040 mesh draws, **23457 sent** (22313 drew kernel rows, 2,006,345 triangles), 116 refused (arena), only 1467 "no box", 9011 culled before |
| 3558 | worst partial window: 3040 split meshes → 109,650 kernel-row triangles / 318,880 CPU polygons / 542,440 left out |

"CPU saved 11.35 ms" is the busy window's estimate of the per-frame CPU skinning the kernel
replaces (`skin_deko3d.c` `khdays_skin_nx_collect`: per-vertex sample average × the window's
vertices per frame). So the flag removes ~11 ms/step; the **14.37 ms is the residual CPU work
around the offload**, not a sign the offload is bypassed.

## 2. What the 14.37 ms is made of

From the `phases:` lines of the busy seconds in sd-1209-1855.log (skin ≈ 250–540 ms per busy
second, i.e. the slice), the children of the skin phase account for:

| part | share of the slice | what it is |
|---|---|---|
| `sk partial` | ≈ 50 % (145–460 ms/s) | the split-per-triangle meshes: the slim pass (blend+clip+view-sides per vertex), `triangle_attr` classification, lazily skinned full rows for crossing triangles, and the **CPU polygons of the crossing triangles** |
| `sk records` | ≈ 8 % | kernel-row meshes: the translucent slim key pass + the per-triangle record stream |
| `sk cpu` | ≈ 3–12 % | meshes the kernel refuses or cannot take (no box, validate, shadows): full CPU skin + polygons |
| unattributed (outside the old child spans) | ≈ 25–37 % (64–127 ms/s) | the every-300th-draw sample, the request build (`send`), per-mesh bookkeeping, split handoffs, tallies |

The partial path's inner tally (window 3558; the busier windows 5162/5837/6506 are
728036/474815/479797 kernel rows vs 10230/4855/2359 CPU polygons) shows the spread: in a fight
scene, crossing triangles fall to the CPU clip path in the hundreds of thousands per 300 draws.

The spike inside all this: the every-300th-draw diagnostic samples **every mesh of that draw,
single-threaded, in that one frame** — ≈ the "CPU saved" figure, 11 ms measured, one frame in 300
per model. That one frame is 32.56 + ≈11 ≈ 44 ms: the budget is broken by the diagnostic, not by
the animation.

**So "14.37 ms is irreducible game animation" is not the honest answer.** The blend math itself is
a minority of it; the slice is clip physics for crossing triangles (sk partial), request/bookkeeping
overhead, and a diagnostic spike.

## 3. This round's changes

Everything behavior-affecting is behind `[graphics]` settings, default **off** (today's behaviour).

1. **The bill of materials** (`phases.h/.c`, `models.cpp`): four new children of the skin phase —
   `sk pre` (per-mesh bookkeeping and early outs), `sk send` (the kernel request build), `sk sample`
   (the diagnostic sample), `sk slim` (the slim passes' blend+clip). The `step:` line and `top[12]`
   are untouched (`gap_split_test` passes); the `phases:` line now closes the bill. Cost: two clock
   reads per span, and `khdays_phase_start` is a no-op unless `KHDAYS_PROFILE` is on.
2. **`gpu_skin_sample`** (`skin_sample.h`, `skin_sample_test.c`, `models.cpp`): the diagnostic
   sample places at most 384 of a mesh's vertices, evenly spread, instead of all of them. The
   `gpu_skinning:` estimate is per-vertex and unchanged in meaning (`khdays_skin_nx_collect` divides
   by the sampled vertices). Expected: the worst step loses ≈ 10 ms (44 → ≈ 34 ms with this slice
   alone; with wip-step-capture's cut, under budget); the average `step:` skin slice moves little
   (the sample amortizes to ≈ 1 ms/step).
3. **`gpu_skin_fast`** (`skin_fast.h`, `skin_fast_test.cpp`, `models.cpp`): a vertex its rig gives
   one weight (a rigid part — most room pieces and held objects) takes the blend's single-weight
   path. **Bit for bit the reference's** for every input: the same IEEE operations in the same order
   (signed zeros, denormals, NaN weights included — the test compares raw bits over 400k vertices).
   Expected: the vertex passes (slim, records' keys, cpu, sample) run ≈ 10–20 % faster where
   vertices are single-weight — est. **−0.3 to −0.8 ms/step** on skin 14.37 → **≈ 13.6–14.0**;
   skin+pose+cloth 18.14 → ≈ 17.4.

Expected `step:` deltas (this slice, gpu_skin_sample=on + gpu_skin_fast=on): the average skin slice
−0.3 to −0.8 ms; the worst step −10 ms. Both flags off: the line is byte-identical to today's.

Next round, measured with the new phases: `sk partial`'s CPU polygons (the biggest lever — a
crossing triangle wholly inside the view could take kernel rows; needs validate proof first), `sk
send`'s request build (the degenerate-row fill), and pose (3.31 ms, not yet decomposed).

## 4. Tests and builds

- `tools/tests/skin_sample_test.c` — **PASS** (`off` whole, `on` thinned to 384, `ab` one way a
  turn; the sample's stride covers the mesh). Sabotage (`-DSKIN_SAMPLE_SABOTAGE`, ab collapsed to
  always-on): **FAIL, exit 1**.
- `tools/tests/skin_fast_test.cpp` — **PASS**: 178,600 single-weight blends bit-identical to the
  reference (specials: ±0, denormals, infinities, NaN weights, joints past the palette, sky,
  lit/unlit), 221,400 correctly declined. Sabotage (`-DSKIN_FAST_SABOTAGE`, fast path taken where
  it does not apply): **FAIL, exit 1**.
- Regression: `gap_split_test`, `skin_needed_test`, `wake_first_test` all **PASS**.
- Host compiles clean: `models.cpp`, `phases.c/.h`, `gpu_present.c`, `replay_game_stubs.cpp`.
- Switch build: **PASS** — `tls-check: PASS` (301 call sites), `dksh-check: PASS` (82 modules, all
  headers sane), `bindings-check`/`diag-hooks-check` PASS, `Built build-switch/khdays.nro`.

## 5. settings.ini A/B instructions

The settings live in `sdmc:/switch/khdays/settings.ini` under `[graphics]` (the template documents
each line; `ab` alternates one way per 300-draw beat so one log compares both):

```ini
[graphics]
gpu_skin_sample = on
gpu_skin_fast = on
```

A/B: play the same busy stretch twice — once with both `off` (baseline), once `on` — and compare the
`step:` skin slice and the worst `step:` line (the `gpu_skin_sample` spike is the difference you are
looking for; `sk sample` in `phases:` is its own line). For a single-run comparison use `ab`: every
other `gpu_skinning:`/`phases:` beat holds one way (sample events and 300-draw turns flip), so the
beats compare themselves. Validate mode (`gpu_skinning = 2`) still passes with `gpu_skin_fast = on`
— the fast path is bit-identical, which is what the test and the validate compare.
