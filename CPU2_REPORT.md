# CPU2 report — the mission panel's text-collect mark gate

Task: `evidence/PLAN.md` (CPU2). Part 1 measured where the 3-core frame's CPU goes
(`cpu_census`), part 2 (`cpu2`) stops `port/ui/kh2_mission_panel.cpp` marking
`KHDAYS_UI_TEXT` every frame and marks it only when the panel's picture can still
change. Every setting ships **off by default** — with `cpu_census = off` and
`cpu2 = off` the port is byte-for-byte today's build.

## Files changed

**Part 1 — the census (commit `64c76375`)**
- `port/host/switch/include/switch_sys.h` — `cpu_census` setting field.
- `port/host/switch/profile_switch.c` — parse/help/default 0; `settings:` log line gains `cpu_census=`.
- `port/host/switch/switch_sys.c` — the census: `svcGetInfo(InfoType_ThreadTickCount)` per registered
  thread every 300 frames, printed as `cpu census:` beside the `cpu:` line (its own table, so the
  existing `cpu:` line stays byte-identical).
- `port/host/switch/include/cpu_census.h` — pure math (shares, ms/frame, critical path) for the host test.
- `port/host/switch/win32_shim.c`, `movie_hd_switch.c` — thread registration for the census.
- `port/host/switch/window_switch.c` — the `log_committer` hook that prints the census.
- `tools/tests/cpu_census_test.c/.sh` — host test (plain PASS, `-DCPU_CENSUS_SABOTAGE` caught).

**Part 2 — the mark gate (commits `f63729fd`, `4ace713e`, `8f847050`)**
- `port/host/switch/include/switch_sys.h` — `cpu2` setting field.
- `port/host/switch/profile_switch.c` — `cpu2 = off|on|ab` parse (`ab` → 2), help line,
  `settings:` log gains `cpu2=`.
- `port/host/switch/compose2d_deko3d.c` — `khdays_switch_cpu2_on()` (lever_turn's bit 0),
  `cpu2 == 2` in the `++lever_turn` gate, and the after-flip `cpu2:` label (the window that just ran).
- `port/ui/kh2_mission_panel.cpp` — the gate in `kh2_mission_panel_frame` (see below).
- `port/ui/kh2_hp_config.h` — one line: `MissionPanelConfig::operator== = default` (the gate compares whole configs).
- `port/tests/kh2_mission_panel_test.cpp` — stubs: `khdays_ui_part_mark` (fills a pre-existing link hole
  in the CMake target) and `khdays_switch_cpu2_on`.
- `tools/tests/cpu2_marks_test.cpp/.sh`, `tools/tests/cpu2_ab_check.sh` — the host tests.

## What the gate does

With `cpu2 = on` (and not tutorial/movie), the frame's `KHDAYS_UI_TEXT` mark fires only while
the panel's picture can still change:

- a `Mark` of everything emit/draw read that does not move with time — the situation it places
  itself in (enabled/allowed/visible/hidden/active/closing, pause spot), the `Status` snapshot it
  paints, its config and UI scale, its clip — compared field by field against the frame before;
- the *whole frames* `draw()` would evaluate (it truncates frames) — the player's clip and every
  counter loop's `loop_frame` frame — predicted at the state this frame's own delta leaves and
  compared as a set.

A frame that skips the emit keeps `age` and the player moving by exactly emit's own delta rule, so
the next emit's picture is bit-for-bit the always-mark run for any `frames_per_tick`
(the host test proves this at 1.0 and the rule is value-independent). Off, tutorial or movie:
today's mark every frame. The every-frame `snapshot()` probe is pure RAM reads; while the gate
marks, emit's own `snapshot()` runs too (one extra read per marking frame — accepted).

## Tests

| test | plain build | sabotage build |
|---|---|---|
| `sh tools/tests/cpu2_marks_test.sh` | PASS — gated run marked 48 of 600 story frames, per-frame picture hashes **bit-for-bit identical** to the always-mark baseline | **caught** (`-DCPU2_SABOTAGE` drops the status compare: "a changed input did not mark", dumps diverge) |
| `sh tools/tests/cpu2_ab_check.sh` | PASS — `cpu2 == 2` in the `++lever_turn` gate, the inverted after-flip label, tutorial/movie guard, `settings.cpu2 = 2` parse | (grep-only, no build) |
| `sh tools/tests/cpu_census_test.sh` (regression) | PASS | caught |
| `sh tools/tests/ui_fixes_marks_test.sh` (regression) | PASS | caught |

The mark-gate story covers: the intro and outro's motion (marks every moving frame), long still
stretches (no marks — the win), a changed gauge goal and a retyped description (mark), the panel
vanishing and returning (GHOST-shaped: the vanish's outro marks, the hidden frames don't), a
vanish/return mid-close, and a pause caught mid-intro (frozen frames quiet, resume marks).

## Expected gain and how to read it

The frame budget is 33.3 ms (30 fps) with the CPU phases at ~24.2 ms/frame. The panel's TEXT
collect is ~2.35 ms/frame — the class this gate removes whenever the panel is at rest, because an
unmarked frame **replays** the collect instead of redoing it. In the host story 48 of 600 frames
marked; on hardware the ratio depends on how often mission text/progress moves (which is the point:
when it moves, the mark is required for correctness).

On a hardware run with `cpu_census = on`, `cpu2 = ab`, read:

- `cpu2: the mission panel's mark gate was on|off in the window that just ran` — labels each
  300-frame window (the ab lesson: it prints after the flip, so it names the window that ran).
- `cpu_trim: ui: N of M part collects replayed in the window that just ran; ...` — the replay
  count; the gap between the cpu2=on and cpu2=off windows' ui time is the win.
- `cpu census: cores 0/1/2 busy ... ms per frame of 33.3; critical path: ...` and the `cpu census:`
  per-thread table — where the saved ms land.

Expected: up to ~2.35 ms/frame while the panel sits still (realistically less: any moving loop clip
or changing counter keeps the mark), easing the ~24.2 ms CPU side of the 33.3 ms budget.

## Risks

- **The win is behavioural, not constant.** A panel at rest wins; a mission with an animated loop
  clip (or a looping idle clip that never stops) marks every frame — correct, but no saving.
  Watch the `replayed` ratio in the `cpu_trim: ui:` line to see the real-world ratio.
- **Double `snapshot()`** while marking (gate probe + emit): a few RAM reads, accepted; it buys the
  pure-throw behaviour that keeps today's `disable()` path exact.
- **Skip-path state advance is replicated** (emit's delta rule in the gate). If emit's delta rule
  ever changes, the gate's copy must change with it — there is a comment at both sites.
- **Residual float caveat:** the bit-for-bit claim is proven for the tested story and follows from
  advancing `age`/player one frame at a time exactly as emit would; a pathological frames_per_tick
  (e.g. values that make `fmod` land on fractional loop frames) is covered by the whole-frame
  comparison, but hardware remains the final judge.

## Enabling on hardware

```ini
cpu_census = on
cpu2 = on
```

(`cpu2 = ab` alternates the gate every 300 frames for an A/B read; `cpu_census` is independent.)
