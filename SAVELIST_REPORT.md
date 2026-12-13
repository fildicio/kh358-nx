# SAVELIST_REPORT — the port's HD save/load list on the Switch

## Cause (13 Dec hardware)

With the HD CAMP & SAVE mod installed (layouts/save/en/save.txt), the user saw the game's own DS
save/load screens (pixel font, square number boxes, blue "Load" header) with HD textures -- never
the mod's list. Root cause: `port/runtime/menus/savelist.c` `khdays_savelist_available()` returned
0 on the Switch behind `#ifdef KHDAYS_SWITCH`, so `khdays_savelist_buttons` never turned the
port's list on (`khdays_savelist_view` stayed KHDAYS_SAVELIST_NONE) and the game's own lists in
pages took the input instead. The guard's reason ("the Switch does not draw the list's pieces ...
the port's hidden cursor took the D-pad") is gone: `host/switch/screens_deko3d.cpp` (~line 894)
already draws `khdays_save_screen_draw(&r)` and `khdays_camp_screen_draw(&r)` through the
SDL-renderer shim. Full analysis: docs/ai-tasks/save-list-switch.md.

## What changed

- `port/runtime/menus/savelist.c` — the guard now sits behind the setting: off (the default) is
  byte-identical to today (the guard returns 0 exactly as before); on (or in an `ab` turn) the
  port's list is available and checks the mod's pieces as on the PC. Two `SAVELIST_SABOTAGE`
  hooks (the file put under the game's slot 1) for the test's negative build.
- `port/host/switch/include/switch_sys.h` — the `hd_save_list` field (0/1/2, tail of the struct;
  default 0 from the zeroed initializer tail in profile_switch.c).
- `port/host/switch/profile_switch.c` — the settings.ini template line, the parse
  (`off|on|ab`, `ab` kept as 2 like the other levers) and the boot echo
  (`settings: hd_save_list=...`).
- `port/host/switch/compose2d_deko3d.c` — `khdays_switch_hd_save_list_on()` (lever_turn's bit 0,
  as file_cache's), the AB lesson applied: `hd_save_list == 2` added to the `++lever_turn` gate
  (outside it the turn would never advance and `ab` would never flip), and the log line after the
  flip printing the window that JUST ran (`khdays_switch_hd_save_list_on() ? "off" : "on"` -- the
  helper answers the next window's after the flip, so the label inverts, as file_cache's does).
- `tools/tests/savelist_test.c`, `savelist_test.sh` — the host test (below).
- `tools/tests/savelist_ab_check.sh` — the grep-check for the ab lesson's points.

No new port sources (nothing to add to port/switch/CMakeLists.txt: `savelist.c` is already listed
there, and the new tools/tests files are built by their .sh like every other test). No shader
file touched. No Switch build run (the architect builds). No render resolution or scale touched.

## Tests

`tools/tests/savelist_test.sh` — the savelist state machine driven against a scripted button
stream over a fake game (its hidden list, questions, load/save/delete) and fake slots, compared
**bit for bit** against expected event sequences (the slot sequence among them: `show:N`,
`saved:N`, `del:N`, `played:N`):

- **plain: PASS** — cursor moves and its wrap over the 99 rows, the game's own lists in pages when
  the guard holds (the port moves the page at the edges and wraps, the game's own cursor moves
  inside a page: the unchanged behaviour when the setting is off), the slot choose on the title's
  load list and the camp's save screen (the file under the game's slot 1, the game's cursor
  steered there, A handed), delete with X and its B cancel, the guest's row (Y from anywhere),
  the camp's save → "saved" → back to the slots (the Menu Overhaul's), the guard (off / on / no
  pieces / languages) and the `ab` flip between the two lists.
- **sabotage: FAIL, caught** (`-DSAVELIST_SABOTAGE`: the file next to the cursor's put under the
  game's slot 1 — load and save would write the wrong slot): the run fails on the `show:N`
  sequence in the title and camp scenarios. The .sh exits 1 if the sabotage build passes.

`tools/tests/savelist_ab_check.sh` — **PASS**: grep proves `hd_save_list == 2` sits in the
`++lever_turn` gate, the ab log label is the inverted (just-ran) window, `hd_save_list = ab` is
parsed, and the Switch guard sits behind `khdays_switch_hd_save_list_on()`.

Both files also compile clean with and without `-DKHDAYS_SWITCH` (the host path untouched).

## How to test on the Switch

1. `settings.ini` (sdmc:/switch/khdays/settings.ini) — the exact line to enable:
   ```
   hd_save_list = on
   ```
   (`ab` is also accepted: the port's list and the game's own lists in pages alternate in
   300-frame windows for comparison.) With the setting absent or `off`, nothing changes at all.
2. Install the HD CAMP & SAVE mod (layouts/save/<lang>/save.txt and campsave/camp.txt). Boot and
   check present.log: `settings: hd_save_list=on` (the boot echo), and the save/load screens'
   "save page" / layout lines the log was missing before.
3. Title → Continue (the load list): what to press, what to see:
   - **D-pad** moves the glove down the rows; the list scrolls past the 4-5 visible rows to keep
     it in sight; wrapping from file 99 back to file 1.
   - **A** on a file: the game's "Load?" question over the mod's list, A again loads it (the file
     read is the one under the glove -- the hidden game list is steered to it first).
   - **X** on a file: the game's delete question; A deletes, B cancels.
   - **B**: backs out (the game's own screen closes).
   - **Y** (Mission Mode's list): plays as the guest; the row after file 99 is the guest's.
4. Camp → Save: the camp's own save page (the mod's campsave look) lists the 99 files; **D-pad**
   moves, **A** asks overwrite/create on the file under the glove and saves it, and after "saved"
   **A** returns to the slots (the Menu Overhaul's). **B** cancels.
5. With `hd_save_list = ab`: watch the two looks alternate every ~300 frames and read each
   window's mode in the log's `save list: hd_save_list ... in the window that just ran` line.

## Measured/expected gain

None in ms: this is a feature fix (the input path and one setting), not a GPU lever -- no compose,
no shader, no frame-time change. The observable gain is the mod's list showing at all (the log
lines above are the ones to read).

## Risks

- The drawing side (save_screen.c's pieces through the SDL-renderer shim) is assumed working on
  the Switch -- screens_deko3d.cpp already calls it, but it has not been seen on hardware with
  the state machine running. If the pieces fail to load, `khdays_savelist_available` keeps the
  list off (it checks layouts/save/<lang>/save.txt), so the old behaviour returns by itself.
- `hd_save_list = ab` flips the list's mode mid-menu every 300 frames (that is its purpose:
  comparison); the transition is covered by the test's flip scenario, but the hand-over moment on
  hardware is the thing to watch.
- The steering (the game's hidden cursor walked to slot 1 before A/X is handed) assumes the
  game's list steps one slot per direction press with a rest frame between; if a future mod
  changes the DS list's step hooks, the test's expected sequences are where it shows first.
- Only English's pieces were reasoned about in detail; any language with layouts/save/<lang>/
  save.txt gets the same path (the test covers the language guard).
- The camp save page (layouts/campsave) needs the Menu Overhaul for its look; without campsave's
  pieces the port's own HD list shows instead (save_screen.c's fallback), both drawn by the shim.
