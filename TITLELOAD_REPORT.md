# TITLELOAD_REPORT -- the TITLE screen's Load list draws like the camp's Save (hd_save_list)

13 Dec 2026. Task: evidence/PLAN.md (the user wants the camp's HD save look
(evidence/camp-save-wanted.jpg) on the title's Load, which still showed the game's own DS list
(evidence/title-load-now.jpg)). Step 0's measurement: `docs/ai-tasks/title-load-hd.md`.

## The cause (measured, step 0)

The title's Load shows game content on both DS screens, so the composition is
`KHDAYS_SCREENS_SIDE_BY_SIDE` (the screenshot's geometry: the logo whole left, the list whole
right, letterboxed -- "both whole, the upper on the left", `port/ui/composition.h:17`; chosen at
`port/ui/composition.c:2107` from the situation's content 3). The window thread presents that via
`khdays_present_frame_side` (`port/host/switch/onescreen_switch.c` ~2104), the one present path
that never ran `khdays_screens_overlay` -- so no port screen could draw and the game's own DS list
was all you saw. The state machine (`title_list`/`title_buttons`, savelist.c) and the draw side
(`load_page_draw`, the save page's load look with the `band_load` pill, overhaul_camp_screen.c)
were both ready and waiting.

## Files changed

- `port/runtime/menus/savelist.h`, `port/runtime/menus/savelist.c` -- **`khdays_savelist_title_load_page()`**:
  1 only while the state machine holds the title's LOAD list and `hd_save_list`'s own turn is on
  (`khdays_switch_hd_save_list_on`: the `ab` windows). The view alone is not enough: in `ab`'s off
  turns `khdays_savelist_buttons` returns before its `publish`, so the view stays stale LOAD.
  `TITLELOAD_SABOTAGE` in it names the wrong list (the test's third build).
- `port/host/switch/present_deko3d.cpp` -- `khdays_present_frame_side` runs the overlay pass
  (`khdays_screens_overlay`, as the other three present paths do) behind
  `khdays_present_one_picture() && khdays_savelist_title_load_page()`. Full-screen in the one-screen
  mode only; the true two-screen present is untouched.
- `port/host/screens/overhaul_camp_screen.c` -- the title-load branch of `khdays_overhaul_camp_draw`
  asks the same predicate (one source of truth for who draws the title's list).
- `tools/tests/savelist_test.c`, `tools/tests/savelist_test.sh` -- the title scenarios now log
  **draw:page / draw:game** (the visible screen / who draws) and pin it in all seven specs; the
  third build `-DTITLELOAD_SABOTAGE` must fail.
- `tools/tests/titleload_wiring_check.sh` (new) -- grep-check of the Switch wiring the host cannot
  build (the gate wraps the overlay call; the branch asks the shared predicate; the predicate is
  hd_save_list's turn and names the LOAD list; the sabotage hook exists).
- `docs/ai-tasks/title-load-hd.md` (step 0, committed alone) -- the measurement.

No new .c/.cpp under `port/` (nothing to add to `port/switch/CMakeLists.txt`); no shader touched
(.hlsl/.glsl/.vert/.frag/.comp all as before); no Switch build run (the architect builds); no
render resolution or scale touched; no SD card, no other worktrees.

## Tests

- `tools/tests/savelist_test.sh` -- **plain: PASS** (cursor/wrap, pages, slot choose, delete, guest,
  camp save, guard, flip -- and the new who-draws probe in every scenario). **sabotage: FAIL,
  caught** for both builds: `-DSAVELIST_SABOTAGE` (3 failures: the `show:N` drift) and
  `-DTITLELOAD_SABOTAGE` (6 failures: draw:game at the title, draw:page at the camp save, the ab
  alternation lost). The .sh exits 1 if either sabotage build passes.
- `tools/tests/titleload_wiring_check.sh` -- **PASS**.
- `tools/tests/savelist_ab_check.sh` (the ab lesson's proofs for hd_save_list, unchanged) --
  **PASS**: `hd_save_list == 2` is still in compose2d_deko3d.c's `++lever_turn` gate, so the ab
  windows advance. No new setting was added (hd_save_list reused), so no gate entry was needed.
- savelist.c compiles clean with and without `-DKHDAYS_SWITCH` (the host/PC path untouched).
- The ab flip now alternates the looks **at the title too**: the spec is
  `draw:page page:0 draw:game draw:page` (on / off's pages / on).

## How to test on the Switch

1. `sdmc:/switch/khdays/settings.ini` -- the exact line to enable (reused from SAVELIST):
   ```
   hd_save_list = on
   ```
   (`ab` accepted: the port's page and the game's own DS list alternate every ~300 frames, now at
   the title as in the camp.) Absent or `off`: byte-identical to before -- the gate is the view,
   which is NONE when the list is off.
2. Boot to the title, choose **Load Game** (Continue): expect the camp's save look full-screen with
   the **LOAD** pill, the 99 load rows (number rings, day/level/munny/time), the glove, and
   **A OK / B Back** -- not the DS list. **D-pad** moves the glove and the list scrolls; **A** on a
   file asks "Load?" over the page and loads the file under the glove; **X** asks delete; **B**
   backs out to the title menu; **Y** (Mission Mode's list) plays as the guest (the row after 99).
3. present.log while the list is up: the periodic `screens: %u of %u passes drew, ...` line must
   show a nonzero "drew" (before this fix it was 0 there -- nothing drew over the two screens).
4. Then **Camp -> Save** once: the SAVE page must be exactly as in evidence/camp-save-wanted.jpg
   (unchanged code path, same look).

## Measured/expected gain in ms

None: a feature fix (one present path + one predicate), no compose, shader or frame-time change.
The observable gain is the page showing at all -- the `screens:` line above is the one to read.

## Risks (and what only hardware can show)

- The overlay pass over a real two-screen present is new ground: only hardware shows the page's fit
  over the letterboxed side-by-side picture (it should cover the whole 16:9 window as the camp's
  does) and the title's fade shading (`sl->master`) with it. The host tests prove the state machine,
  the predicate and the wiring, not pixels.
- The other overlay screens ride along in that pass at the title (cine/day/room/select/shop/mod/
  movie). They gate on their own game state and draw nothing at a title list (the same pass runs
  over the PC title today), but watch for stray quads on hardware.
- `khdays_overhaul_camp_draw`'s load branch needs `!got` (no held camp view). `holding` is released
  in `curtain_closed` (overhaul_camp_screen.c ~1237); if a run ever shows the held menu at the
  title (present.log's save-page lines with no camp), that branch is the suspect (step 0's note).
- The state machine running at the title (the view being LOAD) is the plan's hardware log claim;
  the host test proves it against the fake game only. If hardware still shows the DS list, check
  present.log for the `screens:` line and the savelist's `save list:` lines first: a view that
  never turns LOAD points at `in_title()`/`title_list()` (savelist.c:244-257), not at the drawing.
- `ab`'s off turn at the title now shows the game's own DS list again (that is the point); the
  hand-over moment is covered by the flip scenario on the host, and is the thing to watch once on
  hardware.
