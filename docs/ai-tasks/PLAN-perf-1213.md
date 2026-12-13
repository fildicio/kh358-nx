# Plan 13 Dec: more headroom for 30 fps (3 levers, 3 MiMo agents) while the user hunts the HUD-line bug

Baseline (11 Dec, 460 MHz): GPU work ~41 ms/frame vs 33.3 budget (2D 18.6, picture pass 10.8, 3D 10.3+1.3).
Now: gpu2d_partial on -> 2D median 8.9 ms/compose (13 Dec log, 23 windows). Open bug: a HUD "progress line" is missing
(suspect: gpu2d_partial's engine-B pieces window drops a thin HUD polygon; user test with gpu2d_partial = ab in progress).

## The three points

| # | Agent (worktree / branch) | Lever | Goal | First deliverable |
|---|---|---|---|---|
| 1 | cpu (khdays-port-cpu / lever-cpu) | cpu_trim | Less CPU per frame: headroom for the feed, fewer "game: N ms without a wait" stalls | docs/ai-tasks/cpu-profile.md: ranked CPU table from the logs |
| 2 | 2d2 (khdays-port-2d2 / lever-2d-still) | gpu2d_still | Cut the repeated WHOLE composes (~142 of 272 per window at ~24 ms; the pixels pass is 18 of 24 ms) | census of why a still picture needs a whole repay and which dots it must really redo |
| 3 | 3d (khdays-port-3d / lever-3d-cut) | gpu3d_trim | Cut 3D (10.3+1.3 ms) and the picture pass (10.8 ms) without lowering resolution | docs/ai-tasks/3d-profile.md: per-pass table (draws, barriers, passes) |

## Order of work (each agent)
0. Measure first from evidence/ logs, commit alone ("before" on record).
1. Implement only SAFE cuts behind the lever (default off, byte-identical when off, exact-equality guards).
2. ab mode: add the setting to compose2d_deko3d.c's ++lever_turn gate; log label = window that just ran. grep-check test.
3. Host test (vs reference, bit-for-bit incl. a vanishing/moving box scenario for anything that keeps pixels) + SABOTAGE build caught.
4. Report file at repo root. If no safe cut exists: say so with numbers and stop (no guessing).

## Conflict map (merge order: cpu -> 3d -> 2d2)
- 2d2 owns compose2d_deko3d.c, gpu2d_dirty.*, dirty2d.*. cpu and 3d touch it only for their single ab-gate line.
- switch_sys.h / profile_switch.c: every agent adds a setting; textual conflicts are expected, resolved by keeping both (as for file_cache + bgpart).
- New .c files must be listed in port/switch/CMakeLists.txt (not port/CMakeLists.txt).

## Architect checks (me)
- Hourly: alive? log growth? commits? review each commit against the rules (default off, ab gate + label, tests + sabotage, no shader/Switch build, trailer).
- At finish: merge, Docker dry-run (zero shader steps), Qwen 4 build, pre-flight the settings, then tell the user before deploying.
- Qwen does builds, SD copies, log tables. Claude reviews and verifies.

## Success criteria (13 Dec log, 460 MHz, field play >= 10 min)
- 2D: median compose below ~6 ms in field windows, no ghosts/missing pieces; 3D/picture pass: >= 2 ms saved per frame in ab windows;
  CPU: fewer/shorter "game: N ms without a wait" lines. Anything unproven stays off by default.
