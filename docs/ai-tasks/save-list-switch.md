# The port's HD save/load list on the Switch (save-list-switch)

Step 0's analysis: why the Switch guard exists, what a Switch-safe version needs, and what the
camp's save page does. Observed on hardware 13 Dec (evidence/PLAN.md): with the HD CAMP & SAVE
mod installed (layouts/save/en/save.txt, layouts/camp/en/camp.txt) the user still sees the GAME'S
OWN DS save/load screens (pixel font, square number boxes, blue "Load" header) with HD textures,
never the mod's list (red header, serif "Save"/"Load", circle row numbers, MUNNY/TIME, key hints,
rows filling the 16:9 picture). The log has no "save page" / layout lines for the list at all.

## Why the guard exists (the D-pad bug)

`port/runtime/menus/savelist.c` `khdays_savelist_available()`:

```c
#ifdef KHDAYS_SWITCH
    /* the Switch does not draw the list's pieces (host/screens/save_screen.c is SDL's): with them the
     * port's hidden cursor took the D-pad; the game's own list pages through the files instead */
    return 0;
#endif
```

The port's list is two cooperating halves:

- the **state machine** (`savelist.c`, driven from `runtime/input/input.c:600`
  `khdays_savelist_buttons(latched)`) that owns the D-pad and A/B/X while the list is up and
  publishes `KhdaysSaveView` (`khdays_savelist_view`) every frame; and
- the **draw** (`host/screens/save_screen.c` `khdays_save_screen_draw`, SDL_Renderer + the mod's
  layout pieces) that renders that view.

When the guard was added, the Switch's deko3d path did not draw the SDL screens at all, so the
state machine ran **without its draw**: the port's cursor moved invisibly and swallowed the D-pad
("the port's hidden cursor took the D-pad"), while the game's own list -- which the user could
still see -- never received a direction. The DS list looked frozen. The guard turned the whole
list off on the Switch so the game's own lists in pages (`all_files` / `pages()` in savelist.c)
took the input instead.

The premise is gone: `host/switch/screens_deko3d.cpp` (~line 894, the screens pass in the
PC-window "redraw" order) already calls `khdays_save_screen_draw(&r)` through the SDL-renderer
shim, and `khdays_camp_screen_draw(&r)` right after it. The pieces DO draw now. What is left is
to let the state machine run -- behind a setting, since it changes the feel of every save screen.

## What a Switch-safe version needs

Who owns what while the port's list is up (`khdays_savelist_buttons`, `title_buttons` for the
title's load list, `camp_buttons` for a camp's save screen):

- **The cursor and the D-pad**: the port's cursor (`cursor`, published as `v.cursor`) moves over
  all `KHDAYS_SLOT_COUNT` (99) files plus the guest's row, wrapping, with the game's own key
  repeat (`direction()`, delay/interval from the screen's KeyRepeat words at +2/+4, VBlanks at
  frame rate mode 2). While the port's list handles a direction it is **taken from the game**
  (`buttons & ~take` style): the hidden game list must NOT also move. During the game's own
  questions, reads, deletes and fades (the states outside `state == 2` / `SAVE_PICK`) everything
  passes through untouched -- those screens are the game's.
- **Keeping the hidden game list in step**: the game's own list still runs underneath (it is
  covered by the mod's picture but its code does the actual load/save/delete). Before A or X is
  handed, the port puts the chosen file under the game's slot 1 (`khdays_slots_show(cursor)`),
  fills the game's record/entry with the file's contents (`RECORDS + RECORD_HOLDS` /
  `SAVE_ENTRIES + SAVE_ENTRY_HOLDS`, so the question says overwrite vs create), and **steers the
  game's own cursor** to that slot with `start_steer`/`steer` (the game's cursor word, one
  direction press at a time with a rest frame between, then the button handed). If that steering
  desyncs, "load" writes or reads the wrong slot -- the exact failure the host test must catch.
- **The buttons the list shows** (the help line, `title_view`/`camp_view` and save_screen.c):
  - **A** -- title: load the file under the cursor (the game's "Load?" question, then its read);
    camp: save to the file under the cursor (the game's overwrite/create question, then its save).
  - **X** -- title only: delete the file under the cursor (the game's delete question and its
    delete; the game's list only deletes on a file, never on the guest's row). The camp's save
    list has no delete: X must not reach the game there.
  - **B** -- cancel: handed to the game (a held press stays the game's while held), which backs
    out of its own screen.
  - **Y** (the port's own, the game's lists take no Y) -- Mission Mode's guest game: jump to the
    guest's row and hand A.
- **Scrolling past 4-5 rows**: the layout shows `rows_shown` rows (the mod's picture fits 4-5);
  the state machine keeps only `v.cursor`, and `save_screen.c` scrolls (`s.top`, the eased
  `view_top`) to keep the cursor in sight -- so the machine's cursor must move over ALL rows and
  wrap (last file -> first), not just over the visible window. The test asserts the cursor
  sequence; the scroll follows it.
- **The guest row**: row `KHDAYS_SLOT_COUNT` after the 99 files (Mission Mode), drawn by the
  "guest" piece; A there steers the game's cursor to `GUEST_PAGE` (X there does nothing), Y jumps
  to it from anywhere. `rows_in` is 99 + (guest ? 1 : 0).
- **When the mod's pieces are missing** (`khdays_savelist_available` also checks
  `layouts/save/<lang>/save.txt` exists): the list must stay off -- no invisible cursor again.

## What the camp save page does

`host/screens/overhaul_camp_screen.c` "The save page" (~line 2371): when Save is chosen on a
camp's menu (with the Menu Overhaul), the port shows ITS OWN save list **in the camp's look** --
KH2's save-list pieces made grey (layouts/campsave/campsave.txt), one row a file, the chosen one
red, the world played last, face/day/level/munny/time -- and `khdays_camp_screen_draws_save()`
tells `save_screen.c` to leave the list to it (save_screen.c line 319). It reads the same
`KhdaysSaveView` (`khdays_savelist_view`), so it only shows when the state machine publishes one:
today on the Switch it never does (the guard). Without campsave.txt's pieces it logs "the port's
own save list shown" and `save_screen.c` draws the plain HD list instead. It is reached on the
Switch: `screens_deko3d.cpp` calls `khdays_camp_screen_draw(&r)` in the same pass, and there is
no KHDAYS_SWITCH condition in overhaul_camp_screen.c. The camp's own game screen (ov025/ov008's
save screen) is the one whose `SAVE_PHASE`/`SAVE_SLOT` state machine (`camp_buttons`) drives.

## The fix (this task's steps 2-4)

- Setting `hd_save_list = off|on` (default OFF: the guard stays, byte-identical), read in
  `profile_switch.c` like the others (template line, parse, boot echo); `ab` alternates on/off
  every 300 frames (lever_turn's bit 0 in `compose2d_deko3d.c`, the `++lever_turn` gate extended).
- When on: `khdays_savelist_available()` checks the mod's file as on the PC, so the state machine
  runs, the shim draws the pieces, and the hidden game list stays in step through the steering.
- Host test in tools/tests/: the state machine against a scripted button stream (cursor moves,
  paging at the edges when the list is off, slot choose/load/delete/guest), bit for bit vs the
  expected slot sequence, plus a `-DSAVELIST_SABOTAGE` build the test must catch.
