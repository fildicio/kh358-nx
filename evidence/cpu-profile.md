# cpu_trim step 0: where the CPU goes per frame (measured from evidence/ logs)

Method: `tools/tests/cpu_profile_parse.py evidence/run-1211-baseline-460mhz.log evidence/run-1213-partial-on.log`.
The `phases:` report is one message chunked at 200 chars (`port/runtime/core/phases.c`), so the parser
rejoins `phases+:` continuations byte-exact before matching `name X ms (N, Y ms each)` — a naive
per-line parse invents phantom names (`skrecords1`, bare digits) at the wrap points. Phase names are the
34 in `phases.c`; `interp`, `render prep`, `render submit`, `3D finish` never ran (n==0 lines are skipped).
`ms/frame` = phase total in the log / frames composed in the log (185,457 in 1211; 9,110 in 1213).

## Ranked CPU phases (run-1211 baseline, 460 MHz, ~2 h: 7,249 phase reports)

Total measured phase time 4,486,098 ms = **24.2 ms/frame** on the game/compose threads (profiling on).

| rank | phase | ms/each | ms/frame | share | count (per frame) | what it is |
|---|---|---|---|---|---|---|
| 1 | capture | 4.402 | 6.97 | 28.8% | 293,678 (1.58) | whole picture capture = `khdays_display_vblank` (events.c:230) |
| 2 | cap elements | 2.449 | 2.50 | 10.3% | 189,251 (1.02) | UI-element capture (elements.c:891; hud/text/pause parts) |
| 3 | cap 2d | 2.345 | 2.39 | 9.9% | 189,251 (1.02) | 2D describe/track/wide/hd2d (`capture_2d`, display.c:751) |
| 4 | cap collect | 2.305 | 2.35 | 9.7% | 189,251 (1.02) | collect of hud/text/pause (logged as `collect:`) |
| 5 | model pose | 1.127 | 2.14 | 8.9% | 352,652 (1.90) | model posing per capture |
| 6 | c2 wide | 1.969 | 2.01 | 8.3% | 189,251 (1.02) | wide-3D column describe (display.c:786) |
| 7 | skin | 0.699 | 1.31 | 5.4% | 346,877 (1.87) | skinning |
| 8 | cap 3d | 0.908 | 0.96 | 4.0% | 196,534 (1.06) | 3D capture |
| 9 | cap soft3d | 0.641 | 0.68 | 2.8% | 196,534 (1.06) | soft3D capture |
| 10 | c3 marks | 0.596 | 0.63 | 2.6% | 196,534 (1.06) | 3D marks |
| 11 | sk records | 0.030 | 0.45 | 1.9% | 2,770,958 (14.9) | skin record bookkeeping (15 runs/frame!) |
| 12 | cloth | 0.438 | 0.35 | 1.5% | 149,148 (0.80) | cloth sim |
| 13 | c3 copy | 0.295 | 0.31 | 1.3% | 196,534 (1.06) | 3D copy |
| 14 | c2 hd2d | 0.260 | 0.27 | 1.1% | 189,251 (1.02) | HD-2D tile map |
| 15 | p decide | 0.242 | 0.24 | 1.0% | 185,429 (1.00) | picture pass decide |
| — | cap commands / cap ui / c2 track / sk cpu / cap same / p model / p compose / c3 track / c2 describe | | 0.60 combined | 2.3% | | |
| — | shadow capture | 0.000 | 0.015 | 0.1% | **169,118,624 (912/frame)** | per-dot shadow touch: 912 atomics + QPC pairs/frame of pure counter overhead (its own ms are near zero, the caller pays) |
| — | collect: hud / text / pause (from `collect:` lines) | | 1.72 / 0.57 / 0.02 | | | cap collect's parts (events.c:535) |

The same order holds in run-1213 (gpu2d_partial on): capture 6.22, cap elements 2.39, model pose 2.31,
cap collect 2.23, cap 2d 1.95, c2 wide 1.69 ms/frame — the CPU side is untouched by the 2D GPU lever.

## Threads (1211, `cpu: busy over 5 s`, 1,590 samples; cores are pinned)

| thread (core) | avg busy | max | samples seen | note |
|---|---|---|---|---|
| the HUD's worker (2) | **24.7%** | 65% | 1,006 | "draws 40-130 ms at a time" (split.c:142) |
| the game's tasks (2) | 14.1% | 26% | 1,116 | |
| the shop screens' thread (2) | **71.1%** | 90% | 159 | near-core-burn while a shop screen is up |
| the compose helper (2) | 49.0% | 89% | 40 | |
| the game's helper (2) | 1.1% | 3% | 108 | |
| core 2 total (pinned) | 33.9% | | 1,590 | cores 0/1 ~0%: everything pinned lands on core 2 |

## Stalls (`game: N ms without a wait`, 1211)

240 lines, 22,137 ms total, avg 92 ms, max 293 ms; 229 of 240 in scene 2 (field play).
events.c:304: a run without a wait starves the lower-priority sound/music/file threads — this is the
stall the lever targets.

## What is redundant (evidence + code read; the step-1 targets)

1. **Re-capture of unchanged parts.** `unchanged()` (display.c:269, "cap same") is cheap (0.05 ms) and
   already skips a whole redraw (`last_drawn.alike`), and track versions exist per VRAM area
   (`track_pages`/`track_memory` in `capture_2d`) — but `cap elements`/`cap collect` (2.50 + 2.35 =
   4.85 ms/frame) re-run their full per-part work on every capture that any part changed, even when the
   hud part alone moved. `collect: hud 1.72 ms, text 0.57 ms` is that per-part time. Candidate: skip a
   part's re-collect/re-capture when that part's inputs (its slices) are byte-equal to the last capture.
2. **model pose + skin + cloth re-run per capture** (2.14 + 1.31 + 0.35 = 3.80 ms/frame) at ~1.9 runs per
   frame although frame_skip shows only ~1/3 of pictures (frameskip: 300 steps, 100 shown). Candidate:
   skip the pose pass for a picture whose model inputs are unchanged (exact equality on the pose inputs).
3. **sk records: 15 runs/frame** (2.77 M counter updates) and **shadow capture: 912 runs/frame**
   (169 M) — per-item counter churn; with KHDAYS_PROFILE on, each run is a QPC pair + InterlockedAdd64
   the caller pays for outside the reported ms. Candidate: aggregate per call instead of per item (a log
   change only, results identical).
4. **The shop screens' thread at 71% of a core** while open and the HUD's worker at 25%: work that runs
   while the picture is unchanged. To confirm per-frame in step 1 before cutting (behind cpu_trim).

Not redundant (checked, will not touch): `cap same` itself (already minimal), `p decide/compose/model`
picture pass (~0.3 ms/frame combined), `cap commands` (0.14 ms/frame).

## The stalls/cuts to prove in step 1

Each cut must show (a) exact-equality guard on its inputs, (b) bit-identical output (host test vs the
whole path, incl. a vanishing/moving box scenario per the GHOST lesson for anything that keeps pixels),
(c) `-D<NAME>_SABOTAGE` build caught, (d) `cpu_trim = off|on|ab` gate, default off.
