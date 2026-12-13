# Title-load-hd: why the TITLE screen's Load list is not the HD list (step 0, measurement only)

Task: evidence/PLAN.md. Evidence read: `evidence/title-load-now.jpg`, `evidence/camp-save-wanted.jpg`
(there is no hardware log for this in `evidence/` -- `mimo.log` is a session transcript -- so the
"before" here is measured from the two screenshots plus the code).

## Measured from the screenshots

- **camp-save-wanted.jpg** (the wanted look, works today): the full 16:9 window is the camp's HD save
  page -- "SAVE" pill top-left, the rows with number rings, the MUNNY/Heart Points panel, "Save new
  file." row, A OK / B Back. Nobody else's pixels visible: a whole-window overlay.
- **title-load-now.jpg** (the bug): the window is letterboxed and holds **two separate DS screens,
  side by side -- the title logo whole on the LEFT, the game's own DS "Load" list whole on the
  RIGHT** (pixel font, square number boxes, blue "Load" header). No port pixels at all.
  That geometry is `KHDAYS_SCREENS_SIDE_BY_SIDE` ("both whole, the upper on the left",
  `port/ui/composition.h:17`), not a one-picture present.

## Who draws the camp's HD save (the chain that works)

1. `port/runtime/menus/savelist.c` (game thread, `port/runtime/input/input.c:600`
   `khdays_savelist_buttons`) runs the state machine -- `camp_buttons`/`camp_view` for a camp's save
   screen -- and publishes `KhdaysSaveView` (`khdays_savelist_view`, savelist.c:1051). It only runs
   while `khdays_savelist_available` (savelist.c:229): `hd_save_list` on on the Switch (savelist.c:238)
   and `layouts/save/<lang>/save.txt` findable.
2. Every present runs the overlay pass `khdays_screens_overlay` (`port/host/switch/screens_deko3d.cpp`
   ~890-899): `khdays_save_screen_draw` first, then `khdays_camp_screen_draw`.
3. `khdays_save_screen_draw` (`port/host/screens/save_screen.c:310`) defers while
   `khdays_camp_screen_draws_save()` (the camp page drew the last picture) -- save_screen.c:319's
   comment: "or the title's load list in its look (camp_screen.c, 'The save page')".
4. `khdays_camp_screen_draw` -> `khdays_overhaul_camp_draw` (Menu Overhaul):
   `v.save` -> `save_draw` ("The save page", overhaul_camp_screen.c ~2953): `files_pattern` backdrop,
   `save_band` ("band" = the SAVE pill), `save_group` (the rows), `save_common` (munny, hearts, the
   help/ask, A OK / B Back). Its pieces come from `layouts/campsave/campsave.txt` (`save_load`,
   overhaul_camp_screen.c:2448; `needed[]` at 2452 **includes `band_load`** -- the LOAD pill is
   there).

## Why the title's Load does not use it -- the exact gate

The state machine **does** run in the title (the plan's log): `title_list()`/`title_buttons`
(savelist.c:250/438; `in_title()` = overlay 0 loaded + scene 1, savelist.c:244) publish
`screen == KHDAYS_SAVELIST_LOAD`, and the draw side is ready to draw it:
`khdays_overhaul_camp_draw`'s `if (!got && list.screen == KHDAYS_SAVELIST_LOAD) return
load_page_draw(...)` (overhaul_camp_screen.c:4688-4690) draws the whole list in the save page's look
with the `band_load` pill ("The title's load list ... in the save page's look", overhaul_camp_screen.c
~2966). `load_page_draw` loads everything it needs itself (`load()` -> `files_load` + `save_load`,
overhaul_camp_screen.c:503-504).

**Nothing draws because the overlay pass never runs over that present.** The title's Load shows game
content on both DS screens, so the situation says content 3 (`port/ui/composition.c:2107`), the
composition is `KHDAYS_SCREENS_SIDE_BY_SIDE`, and the window thread's frame stage takes its "two
screens as they are (side by side, stacked)" branch (`port/host/switch/onescreen_switch.c` ~2096-2105)
which presents via `khdays_present_frame_side` (`port/host/switch/present_deko3d.cpp:740`) --
the one present path that does **not** call `khdays_screens_overlay` (the other three do:
present_deko3d.cpp:972, 1319, 1535). So no port screen can draw there, and the game's own DS list is
all you see. The camp's save is fine because it is a one-picture present (UPPER/LOWER,
onescreen_switch.c:2059 -> `khdays_present_one` -> the overlay pass runs).

Gates ruled out by measurement:

- **Mods' layout for load**: `band_load` is in `save_load`'s `needed[]` and the camp's save page draws
  on the user's hardware, so `layouts/campsave/campsave.txt` and its pieces (incl. `band_load`) are
  installed. Present on the SD (evidence/PLAN.md): `mods/Days - Menu Overhaul/layouts/{save,campsave,files}`
  and `mods/0 HD CAMP & SAVE/layouts/{save,camp}`. `campsave` is the Menu Overhaul's; the code needs
  `layouts/save/<lang>/save.txt` (the list's availability), `layouts/campsave/campsave.txt` (the page)
  and the Files pages' pieces (`files_load`; the page's pattern behind it).
- **The title overlay/state machine gate**: `in_title()`/`title_list()` pass (the view is LOAD).
- **`khdays_camp_screen_draws_save`/save_screen's deferral**: both draw paths leave the list to
  `load_page_draw` once it has drawn one picture; they never suppress it.

Nuance to watch (not today's gate): the load branch needs `!got` (no camp view held). `got == 1`
needs `holding` to survive from a camp menu (released in `curtain_closed`, overhaul_camp_screen.c
~1237); if a hardware log ever shows the held menu at the title, that branch is the next suspect.

## What the fix is (step 1+, this doc is measurement only)

Run the overlay pass over the two-screen present too, but only while the port's title load list is
up (`khdays_savelist_view().screen == KHDAYS_SAVELIST_LOAD` -- which itself only happens with
`hd_save_list` on and the pieces there, so off stays byte-identical) and only in the one-screen mode
(`khdays_present_one_picture()`, window_switch.c:839), so the title's Load draws whole in the save
page's look (`band_load`, the load rows, A OK / B Back) and `title_buttons` keeps the buttons. No
new setting: behind `hd_save_list` (whose `ab` already alternates through
`khdays_switch_hd_save_list_on`).

## What only hardware can show

- The overlay pass over a real two-screen present: no host test draws deko3d.
- The page's fit over the letterboxed side-by-side picture (it should cover the whole 16:9 window as
  the camp's does) and the title's fade shading (`sl->master`) over it.
- The `!got` held-view nuance above.
