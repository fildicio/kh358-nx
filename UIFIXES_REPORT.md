# UI fixes report (problems 1 and 2)

Branch `lever-ui-fixes`. Scope: problems 1 (text hitch) and 2 (heart counter lag) of
`evidence/TASK.md`. Problems 3 and 4 are out of scope (the problem 4 no-fix statement is at the
end). Everything is behind one new setting, **`ui_fixes`**, default **off** (byte-identical to
today when off); tutorial and movie scenes keep today's behaviour in every path.

## How to enable

Exact settings.ini line (switch_sys.h / profile_switch.c parse it):

```ini
ui_fixes = ab
```

`off` (default) = today's behaviour; `on` = fixes active; `ab` = alternates on/off every 300
frames and logs which window just ran (read it next to the timings below).

## What changed (one commit per step)

| Commit | Step | Files |
| --- | --- | --- |
| `8bc232c6` | Diagnosis doc (committed alone first) | `docs/ai-tasks/ui-bugs-diagnosis.md` |
| `7d026751` | Scaffolding: `ui_fixes` setting, `khdays_switch_ui_fixes_on()`, tutorial/movie guard, `ab` toggle + log | `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c`, `port/host/switch/compose2d_deko3d.c`, `port/ui/situation.h`, `port/ui/situation_take.c`, `tools/tests/ui_fixes_ab_check.sh` |
| `16572a73` | Problem 1: content-keyed ButtonFont cache (same font bytes = same table, no re-read) | `port/ui/text.c`, `port/tests/hd_text_test.c`, `tools/tests/ui_fixes_text_test.sh` |
| `92c8fc2b` | Problem 2A: 3D picture keep memo extracted as a pure unit (2D and 3D spaces) | `port/host/switch/seq_memo.h`, `port/host/switch/seq_memo.c`, `port/host/switch/sequence_switch.c`, `port/switch/CMakeLists.txt`, `tools/tests/seq_memo_test.c`, `tools/tests/seq_memo_test.sh` |
| `db4b1572` | Problem 2B: HUD part marks fire only on real change (portrait, labels, enemy, mission_2d) | `port/ui/kh2_portrait_hud.cpp`, `port/ui/kh2_hud_labels.cpp`, `port/ui/kh2_enemy_hud.cpp`, `port/ui/kh2_mission_2d.cpp`, `port/tests/kh2_portrait_test.cpp`, `tools/tests/ui_fixes_marks_test.cpp`, `tools/tests/ui_fixes_marks_test.sh`, `tools/tests/stb_stub/stb_image.h` |

No shader was rebuilt and the Switch target was never configured or built; all tests are host
tests. New source files (`seq_memo.c`) are listed in `port/switch/CMakeLists.txt`.

## Tests (each: plain build PASS, `-DUI_FIXES_SABOTAGE` build caught FAIL)

| Script | What it proves |
| --- | --- |
| `tools/tests/seq_memo_test.sh` | 2A: every partial (kept) compose is **bit-for-bit** the whole compose across vanishing and moving boxes in the 2D space and in the half-size + shrinking 3D space, byte-changed inputs, count changes, header/version changes. Sabotage (memo key ignores moved boxes) fails 6 checks. |
| `tools/tests/ui_fixes_marks_test.sh` | 2B: the real fixture suites plus mark-count scenarios -- a still picture marks 0, a changed input marks, a playing portrait marks every frame, a moved native layer marks, a moving gauge marks. Sabotage (each gate's motion clause dropped) fails all three detections ("missed the playing portraits", "missed the moved native layer", "missed the moving gauge"). |
| `tools/tests/ui_fixes_text_test.sh` | 1: an identical reload reuses the cached font table bit-exact, a changed block is rebuilt, sabotage (stale serve) is caught. |
| `tools/tests/ui_fixes_ab_check.sh` | Scaffolding: `ab` toggles only on an advanced turn, the log line labels the window that just ran, tutorial/movie forces the old path. |

Sabotage builds are separate compilations with `-DUI_FIXES_SABOTAGE` on the fixed code; each test
script builds and runs both, and fails unless the plain build passes **and** the sabotage build is
caught.

## Measured and expected gains (evidence log lines to read)

**Problem 1.** Measured: `beat2 ... file 210 text/font_eu_10s.nftr` (log 2147) chains into
`window: 81 frames composed, 19.8 ms each (worst 252.2)` (2148); `font_eu_10all.nftr: 149 loads`
(3112). Each of those loads re-parsed and re-built the font tables mid-frame; the stall sampler
fires on loads over 0.5 s and the worst compose window is 252.2 ms. Expected: the cache serves the
identical table with **zero** file reads after the first, so the 148 redundant loads and the hitch
chain behind them disappear; expect the 19.8 ms composes tied to font loads and the 252 ms worst
window to fall back to the plain compose cost. With `ab`, read `font_eu_10all.nftr` load counts in
the two halves: `on` windows should show 1 load (or 0), `off` windows keep 149.

**Problem 2A.** Measured: `seq: the 3D sequences (seq_3d): 77 drawn on the CPU, 5.17 ms each
(worst 12.62)` (3237), `138 at 1.89 (worst 18.28)` (9223), one-offs `program 2 (188x168, 6 quads)
2.81 ms` (2375) and `program 5 (72x38, 5 quads) 1.26 ms` (8940); picture refills `the drawing
41.26 ms each one drew (worst 94.15: output 56, 288x288, 3 quads)` (2239). Expected: a kept 3D
picture skips its CPU draw entirely (1.89-5.17 ms typical, worst 18.28 ms per draw) and its picture
refill; with `ab`, compare the two halves of `seq: the 3D sequences` counts and ms.

**Problem 2B.** Measured: `collect: hud` 30.6 ms/s steady in quiet windows, 52-68.75 ms/s active
(these are the every-frame KHDAYS_UI_HUD marks the four sites fire). Expected: quiet windows drop
to near 0 ms/s of HUD marks (nothing on screen changes), active windows keep today's rate (the
gauge clips genuinely move every tick). Read `collect: hud` under `ab`: the `on` half should show
the drop, the `off` half today's 30.6 ms/s.

Baseline for judging all of the above: 460 MHz, 30 fps (33.3 ms/frame), `gpu2d_partial on` (2D
median 8.9 ms/compose), `frame_skip` dropping about 35% of picture draws.

## Risks and limits

- **`port/tests/hd_text_test.c` full suite**: its 100 `palette_hashes - previous_hashes <= 2`
  failures are pre-existing/environmental (they fail at the base commit too); problem 1's test runs
  `--ui-fixes-only`. Not fixed here (out of scope).
- **`port/ui/kh2_mission_panel.cpp`** marks `KHDAYS_UI_TEXT` every frame (its own problem, out of
  scope): `cap collect 87-100 ms/s` in quiet windows will remain after these fixes.
- **2B mission gate has no host scenario**: `kh2_mission_2d`'s gate is covered by code review and
  shares its shape (state hash + delta clause) with the labels gate, which is tested with a
  sabotage catch; a mission BAR fixture was out of reach for this step. A missed mark there would
  show as a stale mission counter, not a crash.
- **Mission ticking keeps marking**: the delta clause marks every frame while a mission script runs
  (its sprites age every tick -- the picture really changes). Savings land when paused or hidden.
- **Looping idle clips keep marking**: if a portrait or label's idle clip loops, its picture changes
  every tick and the gate keeps marking; only settled clips (loop != 1) save. This is a picture
  limit, not a gate limit.
- **Portrait snapshot over-marks harmlessly** when hp/maximum/low change but the clip and frame do
  not (extra marks, never missed ones).

## Problem 4 (TASK.md no-fix statement)

The Day-72 giant Heartless cutscene shows **no movie or event** in the log: every beat of it reads
`movie 0`. Nothing to fix on that path.

## What was not done

- No shader rebuild, no Switch configure/build, no SD card access, no other worktrees touched.
- Problems 3 and 4 (TASK.md) untouched except the no-fix statement above.
- Render resolution and scale unchanged.
