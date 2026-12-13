# PARTIALFIX: `gpu2d_partial` hid the mission panel's content — fixed

Branch `lever-partial-fix`, worktree `~/Desktop/khdays-port-pfix`, 13 Dec 2026.
Task: `evidence/TASK.md`. The bug: with `gpu2d_partial = on` (or ab's on-windows) the
MISSION PROGRESS panel (top-left: "Learn about reconnaissance  0/1", MISSION GAUGE) and the
INFORMATION text panel disappeared (13 Dec hardware shots), never with the lever off.

## Root cause — `file:line`

**A picture shown through the HD tile *maps* (a DS text canvas) has no element record and no quad:
the bounded compose could not see its change and kept its old dots.**

- `port/host/switch/compose2d_deko3d.c:1930-1934` (`gpu_dirty_prepare`, the `was`/`now` build): the
  dirty union attributes a picture's refill only to the element records naming it as `KE_IMAGE`
  (`now[k].fills = khdays_hd_nx_fills(image)`), plus the quads' rectangles. That is exactly the
  contract `tools/tests/partial2d_test.c` modelled and `PARTIAL2D_REPORT.md` step 2 assumed ("the
  element sharing the picture takes its rectangle only").
- The mission panel's content (its text canvas + gauge) is drawn by the DS **tile maps**
  (`p->hd2d`'s words name `(entry, offset)`; the "canvas ... hd" lines in the game's log). When the
  game redraws the panel, the canvas' **picture** is refilled (`port/host/switch/hd_deko3d.c:267-268`
  `fill(): ++hd.changes; ++fills[id]`) while every element record and the maps' words can stay
  byte-identical.
- On such a frame, if any *element's* picture refilled in the same redraw (the panel's background
  band), `engine_same` fails `WHY_HD` only (`reuse_verdict.h`: `hd_only`), and
  `gpu_dirty_prepare` dispatched a bounded rect list covering **only the changed elements' places**
  — the content canvas' dots are in nobody's rectangle, were not composed, and kept the previous
  pixels: the content vanished while the background band still drew.
  That is `shot-2146-panel-bg-without-content.jpg` (band + dotted remnants in the information box)
  and `shot-2348-mission-panel-missing.jpg`. With the lever off the same frames compose whole
  (`gpu_dirty_prepare`'s bounding box is bookkeeping only when `gpu2d_partial_on()` is false), which
  is why the shots never showed the bug with the lever off.
- Secondary gap closed the same way: `gpu_dirty_prepare` guarded `hd_layout` but **not**
  `hd_entries` (`compose2d_deko3d.c:1909-1917`, new) — a tile naming a picture whose entry appears
  shows the table's empty entry before any fill (BGPART's guard at its prepare already had this).

## The fix (conservative whole-compose fallback, as the task allows)

`port/host/switch/compose2d_deko3d.c:1865-1927` — `named_fills_sum()` + the guard in
`gpu_dirty_prepare`: the bounded form now **refuses to the whole compose** when

1. a picture the engine's HD tile maps name refilled since this engine's compose before
   (`named_fills_sum(p, e) != made[e].named_fills_sum`, line 1923): every map word's picture's
   `fills[id]` summed. With the maps' pages unchanged (checked per page, lines 1917-1922) the named
   set is fixed and the fills only count up (`hd_deko3d.c` resets a `fills[id]` only when a new
   entry appears, which guard 2 changes), so the sum moving is an **exact** test — no hashing, no
   approximations. The words the GPU upload skips (`hd_2d_probe`'s no-HD-tiles, or an entry past
   `khdays_hd_nx_entries`) are skipped here too; or
2. a new HD entry appeared (`made[e].hd_entries != khdays_hd_nx_entries()`, line 1915).

The whole compose rewrites every dot — never wrong, only slower. No shader touched, no lever
disabled, no resolution change. The refused composes are counted (`gpu_rect_why` 4,
`REF_TILES`) in the existing "gpu2d_dirty refused" census line as **`tiles' picture`**.

This also covers the *shared* picture (an element and the canvas drawing the same picture): the
element's place is in the union but the canvas' dots outside it are not — the guard refuses whole.

## The failing -> passing test

`tools/tests/partial2d_test.c` cases **9-14** (commit `11e613e7`, failing, before the fix):

| case | scenario | before the fix | after (`f0caae07`) |
|------|----------|----------------|--------------------|
| 9 | canvas picture refilled (panel redraw) | FAIL `dot (4,4) differs` | PASS (refused to whole) |
| 10 | canvas picture **appearing** (panel opens) | FAIL | PASS |
| 11 | canvas picture **disappearing** (panel closes) | FAIL | PASS |
| 12 | canvas' tiles **moved** | FAIL | PASS |
| 13 | picture **shared** by an element and the canvas | FAIL `dot (24,20) differs` | PASS |
| 14 | unchanged canvas + changed element | PASS | PASS (no over-declining) |

Run: `sh tools/tests/partial2d_test.sh` → **plain PASS** (`partial2d_test: PASS`, 14 ok) and the
`PARTIAL2D_SABOTAGE` build (the refusal compiled out — today's wiring) **caught**: 7 FAILs
(cases 3, 4, 9-13). All other host suites re-run green: `gpu2d_dirty_test.sh`, `bgpart2d_test.sh`,
`reuse_verdict_test.sh`, `file_cache_test.sh`.

## Step 2 — bisect settings (default off, byte-for-byte today)

`gpu2d_partial` stays the master. Each new word holds **one** lever part back to the conservative
whole compose (never a smaller kept area). All default `off`; `ab` alternates every 300 composes
with the ab levers' own turn (`== 2` in the `++lever_turn` gate, `compose2d_deko3d.c:4250-4252`).
Boot echo: `settings: gpu2d_partial_quads=... gpu2d_partial_hud=... gpu2d_partial_b=...`.
Each ab line prints after the turn flips and names the window that just ran
(`gpu2d_partial_* ab: on/off (the window that just ran; ...)`, `compose2d_deko3d.c:4323-4341`).

| settings.ini line | what it holds back (when `on`) | code |
|---|---|---|
| `gpu2d_partial_quads = on` | the quads' rects part: any bounded compose with quads or bands (this frame's or the compose before's) refuses to whole | `compose2d_deko3d.c:1962` |
| `gpu2d_partial_hud = on` | the HUD pictures' rectangle-only part: no bounded partial at a pictures' change | `compose2d_deko3d.c:1947` |
| `gpu2d_partial_b = on` | engine B's one-screen pieces window: the whole screen composes (as before the lever) | `compose2d_deko3d.c:1764` |

Declarations `port/host/switch/include/switch_sys.h:331-337`, parsing + help + defaults
`port/host/switch/profile_switch.c` (defaults 0 right after `gpu2d_partial`'s entry).
`sh tools/tests/partial_ab_check.sh` (**PASS**) grep-proves: the three `== 2` in the turn gate, the
inverted after-the-flip labels, each hold's whole-compose fallback, the `named_fills_sum` guard
still unconditional (not a default-off workaround), the settings parsed and default-off.

## What to enable and what to look at on screen

`settings.ini` (or the card's existing line — the fix needs **nothing** enabled):

```
gpu2d_partial = on
```

optional bisect words (only when hunting a regression; each `ab` compares its windows in one run):

```
gpu2d_partial_quads = ab
gpu2d_partial_hud = ab
gpu2d_partial_b = ab
```

On screen (the 13 Dec scenes):

1. **MISSION PROGRESS panel** (top-left over the 3D): "Learn about reconnaissance  0/1", the
   MISSION GAUGE bar and its markers — must be complete, not just its dark background band.
2. **INFORMATION text panel** (bottom-left box): its text must show, no dotted remnants.
3. **Pause / message boxes**: opening and closing a box must leave no ghost box (the vanish case).
4. **Tutorial** (lower screen): unchanged behaviour (step-3's guard stands; `gpu2d_bgpart` untouched).
5. **Portraits / HUD counters** (the animated HUD): must still animate smoothly — this is the lever's
   win and must not have become slower.

## Measured / expected gain and the log lines to read

- Before (census `docs/ai-tasks/partialfix-before.md`, from `evidence/run-1213-long.log`):
  ab turns **15.37 ms** 2D per compose off vs **7.77 ms** on; bounded partial 6370 of 15883 on-turn
  composes (40%); median 8.9 ms/compose (`evidence/2d-ms-per-window.txt`). The bug: the missing panel.
- Expected after: the correctness fix **refuses only the frames where a tile-named picture
  refilled** (the mission/information panel redraws) — those move to the whole compose, i.e. to the
  lever-off cost class (~15 ms) for those frames only. The animated-HUD rectangles (the lever's
  step-2 win) are element pictures and keep the bounded form. The exact cost is measurable on the
  next run with no new build:
  - `gpu2d_dirty refused: ... tiles' picture N ...` — how many pictures-only composes fell back to
    whole because of the fix (the honest cost);
  - `gpu2d_partial ab: on, ... ms 2D each, partial N of M composes, mean rect ...` — re-run
    `gpu2d_partial = ab` and compare the on/off windows: the on-window ms must stay near 7.9-8.9,
    and the panel must be present in **both** windows;
  - `settings: gpu2d_partial_quads=... gpu2d_partial_hud=... gpu2d_partial_b=...` — the boot echo.
- Hard requirement (task context): 30 fps = 33.3 ms; the on-window 2D median 8.9 ms must not regress.
  If the "tiles' picture" count turns out large (the HUD's canvases refilling every frame), the 2D
  mean will drift toward the off value: that is the measured trade for the panels rendering right,
  and the bisect words can then isolate whether the quads or the HUD part should be reworked.

## Risks / limits

- The sum test's exactness rests on two contracts the whole reuse design already trusts:
  `hd2d_version` bumps whenever a map word changes, and `fills[id]` counts up while a picture's
  place is stable (a place/entry change is refused by the layout/entries guards first).
- A canvas refilled **alone** (no element picture in the same frame) never reached the bounded
  path anyway: `engine_same`'s desc memcmp / fills test decides there, identically with the lever
  off (a full-reuse staleness would show with the lever off too — the 13 Dec shots show it does
  not). Out of this lever's scope; noted in case a future stale panel appears with the lever **off**.
- The named set is per engine's areas (`engine_areas`); pictures named by *both* engines' tiles
  refuse both engines' bounded composes on refill (conservative, rare).
- The bisect words are **restrictors** ("on" = that part falls back to whole) — documented in the
  help text and each boot/ab line; "off" (default) = byte-for-byte today.
- No Switch build was run (task rule): the new code is plain C in already-built files, syntax
  reviewed; `partial_ab_check.sh` grep-proves the wiring. A compile typo would show at the next
  Switch build — the diff is small and self-contained.

## Files changed (all on `lever-partial-fix`)

- `docs/ai-tasks/partialfix-before.md` — step 0's log census (`66961295`).
- `tools/tests/partial2d_test.c` — cases 9-14 + the canvas model (`11e613e7`, `f0caae07`).
- `port/host/switch/compose2d_deko3d.c` — `named_fills_sum`, the guard, `hd_entries` guard, refusal
  census `REF_TILES`/`REF_HELD`, the three hold helpers, the turn-gate + ab labels (`f0caae07`,
  `49e20157`).
- `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c` — the three settings
  (`49e20157`).
- `tools/tests/partial_ab_check.sh` — the ab grep-check (`49e20157`).
- No new `.c` file (nothing to add to `port/switch/CMakeLists.txt`), no shader, no resolution change.
- Qwen was not used; every number here is measured from `evidence/` logs or the host tests.
