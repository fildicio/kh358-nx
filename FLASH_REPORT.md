# FLASH_REPORT -- title-load-flash (the game's own DS list flashing before the HD page)

Task: evidence/PLAN.md. Measurement: docs/ai-tasks/title-load-flash.md (step 0, committed alone).
Bug (user report, hardware, 13 Dec): selecting Load on the title showed a quick flash of the game's
own DS load list (pixel font, blue header, beside the title logo) for a few frames before the HD
save list (`hd_save_list = on`) took the window -- "like the screen beneath is loaded first and
then the new one". Same staleness at the exit (leaving the list).

## The cause (one line)

The view the present asks for (`khdays_savelist_title_load_page` -> the `KHDAYS_SAVELIST_LOAD`
screen) published only at the pad sample -- the *start* of the game step -- while the game creates
the title's list context in that same step's update, so the frame that renders the DS list was
presented with the page gate still 0 and slipped through before the next step published LOAD.

## The fix

The view now also publishes at the frame's publish (the end of the step whose picture is mailed):

- `port/runtime/menus/savelist.c`: `title_start` (the title list's activation: cursor, rows --
  factored out of `title_buttons`, which now calls it) and `khdays_savelist_frame_done`: at the
  frame's publish it runs `title_start` + `publish` for the title's LOAD list, and clears the view
  (`publish(0, 0)`) when the list is gone but the view is still LOAD (the exit edge). Nothing runs
  when the list's pieces are not there (`hd_save_list` off, `ab`'s off turns): byte-identical there.
  `khdays_savelist_title_load_page` (the gate) is unchanged in name and meaning.
- `port/runtime/menus/savelist.h`: the `khdays_savelist_frame_done` declaration.
- `port/host/switch/window_switch.c`: `khdays_host_frame_publish` calls
  `khdays_savelist_frame_done()` after the stale-package guard and **before** the mailbox swap, so
  the window thread can never build a present of that picture before the view is up. One include.
  No new source files (grep: `savelist.c` is already in `port/switch/CMakeLists.txt` line 423).
- `tools/tests/savelist_test.c`: the frame model gains the game's step (`fake_game` opens the list
  on A from the title's menu, walks the fade, leaves on B through states 7/8 and frees the
  context) and `khdays_savelist_frame_done()` after it, with the `draw:page`/`draw:game` probe
  moved to where the present would ask (after the frame is done) and logged every frame in the two
  new scenarios: **title flash** (the A frame that opens the list must already be `draw:page`) and
  **title close** (the page holds through the game's leaving states and leaves the frame the
  title's menu draws again).
- `tools/tests/savelist_test.sh`: the fourth build `-DFLASH_SABOTAGE` (`khdays_savelist_frame_done`
  a no-op again = the old pad-sample-only cadence = the bug).
- `tools/tests/titleload_wiring_check.sh`: check 4 -- the call in `khdays_host_frame_publish`,
  before `package_mailbox` (the ordering), and the `FLASH_SABOTAGE` hook still present.

## Tests (host, LP64, macOS -- no Switch build, per the rules)

- `sh tools/tests/savelist_test.sh` -- **PASS**: the plain build passes its 9 scenarios (cursor,
  paging, slot choose, delete, guest, camp save, guard, flip, title flash/close) and all three
  sabotage builds are caught (FAIL, the script would exit 1 if one passed):
  - `-DSAVELIST_SABOTAGE` (wrong file under the game's slot 1) -- caught,
  - `-DTITLELOAD_SABOTAGE` (the predicate names the wrong list) -- caught,
  - `-DFLASH_SABOTAGE` (the frame publish a no-op: `title flash` sees `draw:game` on the frame
    that opens the list, `title close` sees `draw:page` on the frame the menu draws) -- caught.
- `sh tools/tests/titleload_wiring_check.sh` -- **PASS** (4 checks, incl. the new hook + ordering).
- `sh tools/tests/savelist_ab_check.sh` -- **PASS** (unchanged: no new setting, no new `lever_turn`).

## Gain

Feature fix, not a speed fix: no ms to win. The flash window goes from "1 game frame (33 ms at
`waits_by: pacing`) plus the present repeats" (`present60: 300 VBlanks: 156 real, 88 repeats` in
evidence/run-1213-latest.log -- the DS list's pictures could stay several display frames, the
user's "a few frames") to **zero frames at entry and zero at exit**: the picture that first shows
the game's list is presented whole under the page, and the page leaves with the picture that
replaces the list. Log lines to confirm on hardware: `present.log`'s `screens:` line should show
the overlay passes drawing on the very first title-load present (no pass skipped at the entry
frame), and the sequence around a Load-select should contain no present of the two DS screens
between the menu and the HD page.

## Risks / notes

- **Residual sub-frame race (deferred)**: if the window thread builds a present of picture N after
  the game already published step N+1's view, the exit edge can still show one stale combination.
  A full fix needs a view stamp in `KhdaysFramePackage` (considered; too invasive for this bug).
  The window thread takes the newest package and drops older ones, so the entry edge (the flash
  direction the user saw) cannot regress this way: its pictures are newer, never older, than the
  view.
- **The camp's save screen is untouched**: `khdays_savelist_frame_done` only publishes/clears the
  title's LOAD view; the camp keeps the pad sample's cadence (its masked path is unchanged).
- **Off is byte-identical**: `hd_save_list = off` and `ab`'s off turns touch nothing in the new
  hook (the documented stale-LOAD nuance and `test_flip`'s pinned string are preserved).
- The hook runs on the game thread before the mailbox swap; `publish` takes the same SRW lock the
  window thread's `khdays_savelist_view` takes -- no new locking.

## The setting (unchanged)

```
hd_save_list = on
```

in `settings.ini` (default `off`). The fix changes nothing about who draws; it only makes the
page and the picture agree on the same frame.

---

# Round 2 -- title-load-flash2: the one SECOND (task: evidence/PLAN2.md)

Hardware after round 1 (13 Dec, evidence/run-1213-flash-test2.log): the flash is no longer a few
frames but **about one second** of the game's own DS save list between the title's Load and the HD
page. Step 0 (logging/analysis, committed alone): docs/ai-tasks/title-load-flash2.md.

## The cause (what the evidence proves)

- Not a stall: the only `game: %u ms without a wait` lines are 170/73/114/121/111 ms, the worst
  `present60` gap near the flash is 76.1 ms, and presents kept coming (4352 -> 4434 across the
  window). The window's compose cost jumps exactly at the list's opening (`beat2: ... file 83
  UI/load/lrd_en.s.z`, line 3447): 0.7 ms each (line 3267) -> 5.4 ms, worst 73.5 (line 3448) ->
  33.3 ms, worst 74.3 (line 3677).
- The flash is the port **drawing nothing** over the picture that holds the game's list: either
  `load_page_draw` returns 0 (`!s.ok || !save_ready()` -- its pieces/words not there yet) and the
  present shows the raw picture, or `khdays_savelist_frame_done` early-returns while
  `khdays_savelist_available(language())` is false (the words' pieces not found yet), which leaves
  the view unpublished and the overlay pass gated off entirely. Which input is late on hardware is
  named by the new lines in one boot (see Gain).

## The fix

`port/runtime/menus/savelist.c` (+ `.h`): the picture's flag `list_in_picture` is set at the
frame-publish edge (as the view is, before the mailbox swap) **before** the `available()` ask;
`khdays_savelist_title_load_in_picture()` (hd_save_list's own turn + the flag) and
`khdays_savelist_title_load_cover(page_drew)` (2 the page, 1 black, 0 nothing; `FLASH2_SABOTAGE`
removes the cover). `port/host/screens/overhaul_camp_screen.c`: the title-load branch draws the
page or opaque black over the whole window (`load_cover_draw`) -- the DS list is never on screen
while `hd_save_list` is on, whatever makes the page late. `port/host/switch/present_deko3d.cpp`:
the overlay pass now also runs for the cover (`khdays_savelist_title_load_page() ||
khdays_savelist_title_load_in_picture()`, `extern "C"`). The camp save page is unchanged;
`hd_save_list` off is byte-identical (both helpers are 0 there).

## Files changed (round 2)

- `port/runtime/menus/savelist.c` -- the Load's clock (`khdays_savelist_load_ms`), the measurement
  lines, `list_in_picture`, the two helpers, `FLASH2_SABOTAGE`.
- `port/runtime/menus/savelist.h` -- the three declarations.
- `port/host/screens/overhaul_camp_screen.c` -- the page-or-cover branch, `load_cover_draw`, the
  page's measurement lines in `load_page_draw`.
- `port/host/switch/present_deko3d.cpp` -- the widened overlay gate + one `extern "C"`.
- `tools/tests/savelist_test.c` / `.sh` -- `draw:cover` in the probe, the two new scenarios, the
  `-DFLASH2_SABOTAGE` build, the `GetTickCount64` clock stub.
- `tools/tests/titleload_wiring_check.sh` -- the new gate, the cover fold, the flag's order before
  the `available()` ask, the `FLASH2_SABOTAGE` hook.
- `docs/ai-tasks/title-load-flash2.md` -- step 0's analysis (new; a doc, not a C file -- no
  `port/switch/CMakeLists.txt` change needed, no new .c/.cpp).

## Tests (host, LP64, macOS -- no Switch build, per the rules)

- `sh tools/tests/savelist_test.sh` -- **PASS**: the plain build passes its 11 scenarios (round 1's
  nine plus **title cover** -- the "page not ready for N frames" case: `draw:cover` on the A frame
  and the frames after, never `draw:game`, then `draw:page` when the pieces land -- and **title
  cannot** -- the port's list cannot take the picture yet: the cover holds through the
  `available()` gap) and all four sabotage builds are **caught** (FAIL, the script exits 1 if one
  passes): `-DSAVELIST_SABOTAGE`, `-DTITLELOAD_SABOTAGE`, `-DFLASH_SABOTAGE`, and
  `-DFLASH2_SABOTAGE` (the cover gone: the two new scenarios see `draw:game` exactly where
  `draw:cover` is the spec).
- `sh tools/tests/titleload_wiring_check.sh` -- **PASS** (6 checks: the widened gate wrapping
  `khdays_screens_overlay`, the branch's two asks, the flag's order, both sabotage hooks).
- `sh tools/tests/savelist_ab_check.sh` -- **PASS** (unchanged: no new setting, no new
  `lever_turn`).

## Gain

Expected: **zero frames of the DS list** (was ~1 s of it): whenever the picture holds the game's
list, the present shows the page or black under it. Measured on the next hardware run with the
new lines (all on the Load's clock, `t+0` = the list's first frame in the picture):

- `save list: the title's list in the picture (state %d) at t+0 ms` -- the anchor.
- `save list: the page first drawn at t+%llu ms` -- `t+` here is the flash's old length; with the
  cover it is the length of the black wait instead.
- `save list: the page not drawn at t+%llu ms (its pieces not loaded|the save page's pieces not
  loaded)` -- each covered stretch and why.
- `save list: the page's pieces loaded in %llu ms at t+%llu ms (ok|incomplete)` -- the page's own
  cost; a line EVERY frame with `incomplete` is `load()` retried per frame (the 33.3 ms composes)
  and names the late input for the preload follow-up.
- `save list: the port's list cannot take it yet (lang %d) at t+%llu ms` -- the `available()`
  gap, if that was the door.
- `save list: the rows made in %llu ms (t+%llu ms, ...)` and `save list: the title's state %d ...`
  -- candidates (a) and (b), settled or killed.

## Risks / notes

- **Detection-late case (open)**: if the game draws its DS list *before* `data_ov000_0205ac24`
  holds the list's context, no flag can cover that stretch. The lines settle it: no "in the
  picture" line during the visible DS list means the gate must widen (follow-up).
- **`hd_save_list` on + the mod's `layouts/save/<lang>/save.txt` missing** now shows black over
  the load list instead of the paged DS-list fallback (PLAN2's spec: the DS list never shows
  while on). Install the HD CAMP & SAVE pieces or set `hd_save_list = off`.
- The residual sub-frame race from round 1 is unchanged (deferred; needs a view stamp in
  `KhdaysFramePackage`).
- While the cover is up, a failing `load()` may retry every frame (CPU cost, hidden). The preload
  follow-up (PLAN2 candidate (d)) is intentionally deferred until `the page's pieces loaded ...
  (incomplete)` names the late input on hardware -- premature before that.
- The page/cover draw only in the one-screen present (`khdays_present_one_picture`), as before.

## The setting (unchanged)

```
hd_save_list = on
```

in `settings.ini` (default `off`). Round 2 changes nothing about who draws the list -- only that
the game's own DS list never reaches the screen while the port's page is not there.
