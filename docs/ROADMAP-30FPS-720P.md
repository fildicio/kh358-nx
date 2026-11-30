# 30 fps, 720p, all the mods — the road map (from the 29–30 Nov state)

Written 30 Nov 2026, after the B2 closure was proven on hardware (the 29 Nov 23:13 run: 9780
frames clean, scene 5 passed at f1606, canary `ff00ff` at slot 1). **HANDOFF.md stays the
source of truth** — every number below has a run behind it there. §2–§4 get you playing
tonight; the tasks in `docs/ai-tasks/` get the rest.

## 1. What already works, honestly

- The field runs at the game's own cadence — every 2nd VBlank, 33.43 ms ≈ 30 fps — all GPU,
  stock clocks (perf table, HANDOFF 29 Nov 18:50). **"Stable 30 fps" means every frame fits
  33.4 ms; the field already does.** 60 fps is out of scope by your own call (the gpu_mhz
  lever was withdrawn).
- B2 (the HD menus' bands + quads) is proven end-to-end but **uncommitted** — T01 lands it
  first, before anything can lose three days of verified work.
- Killer #1 (the `[b197:8e2]` GPU fault) is dead on hardware (20:46 + 23:13 runs). Killer #2
  (menu User Breaks — the dead-queue raise) is open: 4 reports 18:07–20:03, none since the
  fix, unproven either way. T02 soaks for it; no perf number is worth taking until the game
  survives a session (HANDOFF item 15).
- "0 MB of memory free" in stall lines is a broken print (constant since frame 91), **not a
  leak**. T04 makes it true or removes it.
- Audit correction: the suspected `dump_busy` race is **not** one — the set is under the lock
  (`compose2d_deko3d.c:1600`, unlock at :1601); the unlocked clear only over-reports busy for
  microseconds. No change needed. (Recorded so nobody "fixes" it later.)

## 2. The 720p recipe

The output is already 1280×720 handheld / 1920×1080 docked (`present_deko3d.cpp:83`,
`:440–443`). "720p" means `hd_picture = on` fed by a base scale. This is the **delta from
your 29 Nov card ini** — edit `/Volumes/SWITCH SD/switch/khdays/settings.ini` (the port reads
`sdmc:/switch/khdays/settings.ini`, `profile_switch.c:68`):

    hd_3d = on            # WAS off (diagnostic): the HD picture's 3D, back on
    hd_2d_dump = off      # WAS on: the canary harness hitches; for T03/T05, not play
    upscale = linear      # WAS fsr; see §3 — EASU does run at hd_scale 3; linear is the eye-call

Keep as they were: `gpu3d/gpu2d = on`, `native3d = on` (the mod models need it),
`hd_picture = on`, `hd_scale = 3`, `hd_2d = on`, `hd_2d_scale = 2` (under half the 2D cost;
try 3 if text looks soft), `hd_2d_quads = on`, `hd_2d_bands = on` (B2; default on in the
tree), `hd_3d_keep = off` (**the 30 fps latch**: dialogs fall to 1x 3D instead of the ~176 ms
HD close-up), `hd_3d_slim = on`, `hd_3d_slim_ds = on` (the biggest measured 3D cut,
22.9→12.8 — report any artifact, HANDOFF item 5), `fast_clocks = off`, `session_log = on` for
the T02 run, off after. Everything else at default — the boot help (`profile_switch.c:161`)
lists every key.

## 3. FSR, answered

FSR here is FSR 1's EASU: one extra full-screen pass that grows the base picture with sharper
edges than linear. Two facts decide it:

- It runs exactly when the base is **smaller** than the screen (`present_deko3d.cpp:977`,
  the code's own words: "only where the picture is grown (hd_scale 3 or less); shrinking
  needs none"). At `hd_scale = 3` the 768×576 base IS grown, so `upscale = fsr` really
  runs — HANDOFF saw it: "the 576p picture grows through EASU". Only at hd_scale 4
  ("the display's" handheld multiplier, 1024×768) does the pass become a no-op.
  present.log names it: "upscale fsr: EASU grows the %ux%u picture to ...".
- It competes with the picture pass for the same 33.4 ms.

**Recommendation: `linear` at 720p + hd_scale 3** — not because FSR would no-op (it
wouldn't — see the bullet above), but because HANDOFF's own eye verdict says EASU rings
on the DS's pixel art ("docked 960→1080 ×1.125 is fine linear. Keep `upscale = linear`").
FSR is the choice if you want sharper 3D edges and accept the ring, and it costs one more
full-screen pass inside the same 33.4 ms. Either way present.log tells the truth: an
"EASU grows" line means fsr ran, its silence means linear.

## 4. The mods — what plays tonight, what waits

On the card already (`stage-switch-mods.py --sd`, 29 Nov): **HD Music, HD Voices, HD
Soundpack V1, Walk, Roxas Portrait, HUD** — all six play with §2; their open "to do"s are the
battle and visual checks that are part of T02. Still to bring (T07, ordered by value per
effort): **KH2 Roxas models** (testable now through the native 3D, one at a time; upstream
#60 has the rest of the Organization) → **Twilight Town** (testable now, 404 MB, after the
30 fps work — watch RAM, hitches, 3D ms) → **HD PACK fonts / menu layouts / prizes** (Phase 3
2D; the way in is upstream's faster compose shader #46/#67 — "port the new shader, not the
old one") → **HD cutscenes + theater BGM** (Phase 4: a movie player; H.264 720p re-encode
~3 GB; its own project).

## 5. The task list (`docs/ai-tasks/`)

- **T01** land the B2 closure (one comment fix + the commit) — 30 min, blocks everything.
- **T02** the judgment run: §2 recipe, six mods on, menu soak for killer #2, hitch capture —
  one play session; step 1 of T05, the baseline for T03.
- **T03** empty-pass test (HANDOFF item 16): is the 2D cost the walk or the shape? ~1 h +
  one log run; decides whether items 17/18 are worth their days.
- **T04** true diagnostics: the free-memory print (`events.c:384`) + `hd_timeline` sampling
  (item 10) — small; arms T06's leak measurement.
- **T05** killer #2: soak verdict → report read → DEBUG libdeko3d → bisect — conditional.
- **T06** patch deko3d (the `dkCmdBufClear` leak + the alpha blend factor) — a build evening.
- **T07** bring the mods — per-mod checklist with entry tests.
- **T08** dialogs sharper than the 1x latch: 2x dialog 3D, optionally EASU-grown — after T02.
- **T09** generated-artifact hygiene (the ~380k-line blobs) — tiny, optional.

## 6. Do not do these again (measured dead ends, all in HANDOFF)

- Task A (native clip volumes): reverted; "do not retry without a new idea".
- Item 17's per-layer caches (3–5 days) **before** T03's verdict — the 26–28 Nov lesson:
  measure the container before its contents.
- 60 fps / gpu_mhz: withdrawn by your own call. "More occupancy": closed (59/56 registers).
- CPU-side cuts without a GPU A/B first: four cuts, one win; the stall was never CPU.
- Ad-hoc pixel reads: script-backed numbers only (two ad-hoc scans read "zero magenta"
  wrongly; `scripts/b2-corners.py` was right).

## 7. What "done" looks like

One evening session, §2 ini, all six mods on: the field at its cadence in every 300-frame
log line; menus and pause without unexplained stall lines; dialogs latched (1x 3D, 30 fps);
zero new files in `atmosphere/crash_reports` after the session; hitches under ~100 ms or
named; all six mods seen working in battle and menus. Then T07 brings the rest, one mod per
run.

