# TESTS_REPORT -- the acceptance yardstick: the pause panel, the tutorial, and the ab levers

Branch `wip-tests` (off test-tex). This branch fixes NOTHING: it builds the yardsticks the fixes
must pass so "fixed" is provable on the host, never by re-testing on hardware. Every test lives in
`tools/tests/` with the `accept_` prefix and fails against today's state; the outputs below are
the detection proofs. Author: Filippo. Screenshots are evidence only -- referenced by path, never
committed.

Evidence (the SD Album, read-only):
- pause, 10 Dec: `/Volumes/SWITCH SD/emuMMC/RAW1/Nintendo/Album/2026/12/10/2026121010345700-160D6807280F14EAC9A0987E71216903.jpg`
- pause, 9 Dec: `.../2026/12/09/2026120922450000-160D6807280F14EAC9A0987E71216903.jpg`
- tutorial (garbled labels): `.../2026/12/09/2026120922460200-160D6807280F14EAC9A0987E71216903.jpg`
- tutorial popups missing in play: `.../2026120922461200-...` and `.../2026120922444000-...`
- the lever log: `~/Desktop/khdays-port/logs/sd-1210-1034.log` (8 gpu2d windows, every one
  `hd_hw_tex2d off`, `hd_hw_tex2d: the variant took 0 composes ... the lever off or ab's off
  turn all window` while settings.ini held `hd_hw_tex2d = ab`).

The shared checker is `tools/tests/accept_surface.h`: element streams (id, scene, text run,
lower-screen flag, kind, rect on the visible 1280 x 720) against four invariants -- (a) bounds,
(b) panel-width strips, (c) non-overlapping text runs on one row, (d) no stale scene elements --
plus a cell-grid surface composite that re-checks (a)-(c) on painted cells. Lower-screen pieces
(`lower = 1`) are mapped by `accept_map_lower` (uniform scale, 4:3 letterbox, centred): the
contract both fixes must satisfy (if the fixed code maps differently, move its rule into
`accept_map_lower` and keep the containment invariants).

---

## Bug 1 -- the pause panel (wip-lower)

**Invariant encoded** (from the 10 Dec and 9 Dec shots, measured in the shots' 1280 x 720):
(a) every panel piece and strip inside the centred panel box (425, 215, 430, 300); (b) every
background strip spans only the panel's horizontal span 425..855 -- the shots show the gray bar
at the screen's top-left (0..720 x 55..90) and four 1280-wide separator lines (y ~233, ~290,
~345, ~505); (c) the "PAUSE" glyphs lie on one row without overlap -- the shots show the E
displaced up-right (run at y 245..285, the E at y ~205..243); (d) a closed pause leaves no
element. The correct capsules/glove/firefly are in the stream too, so the checker is not a
blanket fail.

**File / run:**
```
cc -std=c11 -O2 -Wall -Wextra -o build/tests/accept_pause_test tools/tests/accept_pause_test.c
build/tests/accept_pause_test              # TODAY: must FAIL (detection proof)
build/tests/accept_pause_test --design     # the acceptance shape: must PASS
build/tests/accept_pause_test --selftest   # the yardstick's soundness: must PASS
cc ... -DACCEPT_SABOTAGE ... && build/tests/accept_pause_sabotage --selftest   # must FAIL
```

**TODAY'S failing output** (exit 1) -- every line is one screenshot defect class:
```
FAIL bounds: pause.gray_bar rect 0,55 720x35 leaves the panel 425,215 430x300
FAIL strip: pause.gray_bar spans 0..720, wider than the panel 425..855
FAIL bounds: pause.line_title_top rect 0,233 1280x2 leaves the panel 425,215 430x300
FAIL strip: pause.line_title_top spans 0..1280, wider than the panel 425..855
FAIL bounds: pause.line_title_bottom rect 0,290 1280x2 leaves the panel 425,215 430x300
FAIL strip: pause.line_title_bottom spans 0..1280, wider than the panel 425..855
FAIL bounds: pause.line_rows_top rect 0,345 1280x2 leaves the panel 425,215 430x300
FAIL strip: pause.line_rows_top spans 0..1280, wider than the panel 425..855
FAIL bounds: pause.line_rows_bottom rect 0,505 1280x2 leaves the panel 425,215 430x300
FAIL strip: pause.line_rows_bottom spans 0..1280, wider than the panel 425..855
FAIL runs: pause.title_run and pause.title_E of one run are not on one row (tops 245 and 205)
FAIL bounds: pause.lower_hint rect 4191,1125 562x281 leaves the visible screen
FAIL bounds: pause.lower_hint rect 4191,1125 562x281 leaves the panel 425,215 430x300
FAIL surface: pause.gray_bar paints 78 cells outside the panel's span
pause panel (the code under test): 13 invariant violations, 1 surface violations
FAIL: the pause panel's element stream violates 14 invariants (the 10 Dec defect classes)
```
(`pause.lower_hint` is the DS lower-screen probe: a lower-screen piece that reached the stream in
visible pixels, so the mapping explodes it -- the shared lower-screen theory.)

**Acceptance (wip-lower):** replace the body of `accept_pause_stream()` (the test's one hook) with
the FIXED path's element stream -- same ids, visible-screen pixels, or true 256 x 192 lower-screen
rects with `lower = 1` -- then this exact output must appear and the exit code must be 0:
```
pause panel (the code under test): 0 invariant violations, 0 surface violations
PASS: the pause panel's element stream satisfies (a) bounds, (b) strips, (c) runs, (d) stale
```
The design fixture (`--design`, currently `design: 0 invariant violations, 0 surface violations`,
exit 0) shows the accepted shape element by element.

## Bug 2 -- the tutorial (wip-lower)

**Invariant encoded** (from the 9 Dec 22460200 shot): (c) text runs never overlap -- "Select from
the menu." (788..1095 x 20..45) over "Page 1/1" (925..1035 x 30..55), and the menu rows under the
popup lines ("The Backpack" 262..437 x 505..532 vs "Are you ready to go?" 185..475 x 488..518,
and the "Standard Attacks" / "Approach someone and press triangle..." pair); (a) tutorial pieces
are MAPPED to the visible surface -- a lower-screen piece in visible pixels fails bounds; (d) a
closed tutorial leaves no element (the stuck popups of 22461200/22444000): the stream carries the
popup panel and text after close. The tutorial panel box is the letterboxed 4:3 area (160, 0,
960, 720).

**File / run:**
```
cc -std=c11 -O2 -Wall -Wextra -o build/tests/accept_tutorial_test tools/tests/accept_tutorial_test.c
build/tests/accept_tutorial_test              # TODAY: must FAIL (detection proof)
build/tests/accept_tutorial_test --design     # the acceptance shape: must PASS
build/tests/accept_tutorial_test --selftest   # the yardstick's soundness: must PASS
cc ... -DACCEPT_SABOTAGE ... && build/tests/accept_tutorial_sabotage --selftest   # must FAIL
```

**TODAY'S failing output** (exit 1):
```
FAIL bounds: tutorial.popup_ok rect 1142,2108 188x105 leaves the visible screen
FAIL bounds: tutorial.popup_ok rect 1142,2108 188x105 leaves the panel 160,0 960x720
FAIL stale: tutorial.popup_stuck_panel belongs to closed scene 2
FAIL stale: tutorial.popup_stuck_text belongs to closed scene 2
FAIL runs: tutorial.hint_select and tutorial.page overlap (rects 788,20 307x25 and 925,30 110x25)
FAIL runs: tutorial.row_backpack and tutorial.popup_ready overlap (rects 262,505 175x27 and 185,488 290x30)
FAIL runs: tutorial.row_backpack and tutorial.popup_stuck_text overlap (rects 262,505 175x27 and 185,488 290x30)
FAIL runs: tutorial.popup_ready and tutorial.popup_stuck_text overlap (rects 185,488 290x30 and 185,488 290x30)
FAIL runs: tutorial.row_attacks and tutorial.popup_talk overlap (rects 262,618 250x27 and 222,638 643x30)
FAIL surface: tutorial.hint_select and tutorial.page paint a common cell
FAIL surface: tutorial.popup_ready and tutorial.popup_stuck_text paint a common cell
tutorial (the code under test): 9 invariant violations, 2 surface violations
FAIL: the tutorial's element stream violates 11 invariants (the 9 Dec defect classes)
```

**Acceptance (wip-lower):** replace `accept_tutorial_stream()` with the FIXED stream (same ids and
units) and the default run must print:
```
tutorial (the code under test): 0 invariant violations, 0 surface violations
PASS: the tutorial's element stream satisfies (a) bounds, (b) strips, (c) runs, (d) stale
```

## Bug 3 -- the ab levers' trust (wip-lever)

**Invariant encoded** on TODAY'S REAL SOURCE (`port/host/switch/compose2d_deko3d.c` is parsed --
nothing copied into the test, so the fix may restructure freely):
- **L1 turn coverage**: every settings field whose decision reads a bit of `lever_turn` must be in
  the advance gate (the condition guarding `++lever_turn`), or it can never leave its first state.
- **L2 flip**: driving the turn logic 40 windows with only that flag `= ab`, the decision must see
  both 0 and 1.
- **L3 log-vs-behavior**: the state each flag's window logs is the state it ran at -- the logged
  predicate is the same decision the dispatch uses, every ab decision is reported, and the log is
  written BEFORE `++lever_turn` (the 9 Dec quads lesson).

**Root cause found while building the yardstick** (for wip-lever, not fixed here): the advance
gate at `compose2d_deko3d.c:3135` lists nine flags but NOT `hd_hw_tex2d` and NOT `gpu2d_pics`,
while `hd_hw_tex2d_on()` reads `lever_turn` bit 3 and `khdays_quads2d_pics` reads bit 0. With the
12 Dec card's config (`hd_hw_tex2d = ab`, the only ab flag) `lever_turn` never advances -- exactly
the `sd-1210-1034.log` symptom ("the lever off or ab's off turn all window"). Separately,
`hd_2d_split`, `hd_2d_gl` and `gpu2d_pics` report no per-window state at all.

**File / run:**
```
python3 tools/tests/accept_lever_test.py             # TODAY: must FAIL (detection proof)
python3 tools/tests/accept_lever_test.py --selftest  # the parser's soundness: must PASS
python3 tools/tests/accept_lever_test.py --sabotage  # a mutated source copy: must FAIL
```

**TODAY'S failing output** (exit 1):
```
ab levers (today's source): 12 ab decisions (hd_2d_fast@0, hd_2d_texcache@1, hd_2d_split@0, gpu2d_split@0, gpu2d_screen_rows@0, gpu2d_hoists@2, gpu2d_empty@0, hd_hw_tex2d@3, hd_2d_gl@0, gpu2d_quads@0, gpu2d_pics@0, gpu2d_quads@0), gate covers gpu2d_empty, gpu2d_hoists, gpu2d_quads, gpu2d_screen_rows, gpu2d_split, hd_2d_dump, hd_2d_fast, hd_2d_gl, hd_2d_probe, hd_2d_split, hd_2d_texcache
FAIL L1 turn coverage: gpu2d_pics reads a lever_turn bit but is not in the advance gate
FAIL L1 turn coverage: hd_hw_tex2d reads a lever_turn bit but is not in the advance gate
FAIL L2 flip: hd_hw_tex2d (hd_hw_tex2d_on) only ever ran [0] over 40 windows
FAIL L2 flip: gpu2d_pics (khdays_quads2d_pics) only ever ran [0] over 40 windows
FAIL L3 log-vs-behavior: hd_2d_split's window state is decided by split_on but the log never reports it (the line cannot say which way it ran)
FAIL L3 log-vs-behavior: hd_2d_gl's window state is decided by gl_on but the log never reports it (the line cannot say which way it ran)
FAIL L3 log-vs-behavior: gpu2d_pics's window state is decided by khdays_quads2d_pics but the log never reports it (the line cannot say which way it ran)
FAIL: the ab levers violate 7 invariants (the 12 Dec hd_hw_tex2d never-firing class)
```

**Acceptance (wip-lever):** after the fix `python3 tools/tests/accept_lever_test.py` must print
exactly:
```
ab levers (today's source): ... (the parser's summary line)
PASS: every ab lever turns and logs the state it ran at (L1 coverage, L2 flip, L3 log-vs-behavior)
```
and exit 0. Minimal fix shape (yours to choose): add `hd_hw_tex2d == 2` and `gpu2d_pics == 2` to
the advance gate so every bit-reader can turn, and give `hd_2d_split`, `hd_2d_gl` and `gpu2d_pics`
a `%s` window slot in the gpu2d log through the SAME predicate the dispatch uses (e.g.
`hd_hw_tex2d_on()`, `khdays_quads2d_pics(...)`). The other lever families (wake_first,
capture_fast, skin_sample, skin_fast) turn in their own plan headers and already have their tests
(`wake_first_test.c` etc.); this harness covers the shared `lever_turn` family generically -- any
new ab flag added to it is checked automatically.

## The yardsticks' own proofs

Every test has a `--selftest` mode that must PASS today (the checker detects today's layout and
passes the design) and a sabotage build/mode that must FAIL (`-DACCEPT_SABOTAGE` shifts the
lower-screen mapping a half screen; `--sabotage` mutates a source copy: the gate loses a flag and
the increment moves before the log). Measured on this branch:

| command | exit |
| --- | --- |
| `accept_pause_test` (default) | 1 (detection) |
| `accept_pause_test --design` / `--selftest` | 0 / 0 |
| `accept_pause_sabotage --selftest` | 1 (caught) |
| `accept_tutorial_test` (default) | 1 (detection) |
| `accept_tutorial_test --design` / `--selftest` | 0 / 0 |
| `accept_tutorial_sabotage --selftest` | 1 (caught) |
| `accept_lever_test.py` (default) | 1 (detection) |
| `accept_lever_test.py --selftest` | 0 |
| `accept_lever_test.py --sabotage` | 1 (caught) |

## Scope, honestly stated

Bugs 1 and 2's streams cannot be driven from the game code on the host (they need the ROM, the
Menu Overhaul's pause.2ld and the Switch's overlay renderer), so per the mission their tests
encode the screenshots' defects as the known-bad element layout, measured from the evidence above
and reconstructed in the streams; the checker and the invariants are the reusable part, and the
two `*_stream()` hooks are where the fixed code's output enters. Bug 3's test runs against the
real source file and fails against it today. The invariants are stated precisely enough that
wip-lower's and wip-lever's acceptance is a test binary's exit code -- the user's eyes are not
involved.
