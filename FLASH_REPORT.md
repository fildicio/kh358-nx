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
