# Title-load-flash: where the game's own DS list slips through before the HD page (step 0, measurement only)

Task: evidence/PLAN.md. Evidence: the user report (13 Dec, hardware, after the title-load build:
selecting Load on the title shows "a quick flash like the screen beneath is loaded first and then
the new one" -- a few frames of the game's own DS load list before the HD list takes the window),
`evidence/run-1213-latest.log` (present-side timing), and the code. The build under test is
TITLELOAD_REPORT.md's: the overlay pass runs over the two-screen present while the port's title
load list is up.

## The frame by frame (from the code)

One game frame (30 fps, `waits_by: pacing`), game thread first, then the window thread:

1. **Pad sample** -- `khdays_input_pad_sample` (`port/runtime/input/input.c:565`) calls
   `khdays_savelist_buttons` (input.c:600). This is the *start* of the game frame: the buttons the
   game is about to read. The state machine runs here: `title_list()` (savelist.c:250: the title's
   list context `*data_ov000_0205ac24` in RAM and its state <= 8, savelist.c:256-257) decides
   `title`, `title_buttons` (savelist.c:438) runs the cursor and -- the first time the list is seen
   (savelist.c:446-455) -- `make_rows` builds the 99 rows. **The view is published here and only
   here**: `publish` (savelist.c:1106-1108 -> 1029) turns `khdays_savelist_view`'s `screen` into
   `KHDAYS_SAVELIST_LOAD` (title_view, savelist.c:510).
2. **The game's update** -- the title's "Load Game" is consumed here. `Ov000_LoadScreenInit` writes
   `*data_ov000_0205ac24` (docs/RUNTIME_MAP.md 15.4), `Ov000_TickSelectionScene` walks its nine
   states (+0x4ad0): 0 fade out, 1 fade in, 2 the files, 3 load?, 4 deleting, 5 delete?, 6 reading,
   7 leaving, 8 done. **From this frame on the game draws its own DS load list on both DS screens**
   (the title logo left, the pixel-font list right -- evidence/title-load-now.jpg).
3. **The frame's publish** -- `khdays_host_frame_begin`/`khdays_host_frame_publish`
   (port/runtime/display/display.c:640/1543 -> port/host/switch/window_switch.c:844/849) mail the
   picture to the window thread. Nothing re-publishes the view here.
4. **The window thread's present** -- `switch_frame` (port/host/switch/onescreen_switch.c:1991):
   the composition is `KHDAYS_SCREENS_SIDE_BY_SIDE` (port/ui/composition.c:2107, the situation's
   content 3), so `khdays_present_frame_side` (port/host/switch/present_deko3d.cpp:745) runs. The
   overlay gate at present_deko3d.cpp:839 is `khdays_present_one_picture() &&
   khdays_savelist_title_load_page()`; `khdays_savelist_title_load_page` (savelist.c:1058) is the
   view's `screen == KHDAYS_SAVELIST_LOAD` (+ hd_save_list's ab turn). When it is 1:
   `khdays_screens_overlay` -> `khdays_overhaul_camp_draw` (port/host/screens/overhaul_camp_screen.c
   :4644) -> `!got && khdays_savelist_title_load_page()` (:4689) -> `load_page_draw` (:2966): the
   whole save-page look with the `band_load` pill, opaque over the whole window (files_pattern,
   save_band, save_group, save_common -- the same pieces as the camp save that hides everything
   beneath, evidence/camp-save-wanted.jpg).
5. The next frame's **pad sample** (step 1) finally sees the context and publishes LOAD; the next
   **present** (step 4) draws the HD page.

## Where the flash frames slip through

**The view publishes one game step late.** The publish lives only at the pad sample -- the start of
the frame -- while the game creates the list in the same frame's update (step 2). The frame that
renders the DS list is therefore presented with `khdays_savelist_title_load_page() == 0`: the
overlay does not run, the two DS screens are all that shows. That is the flash's first frame.
The present side widens it: `present60` re-shows a picture on VBlanks (`present60: 300 VBlanks:
156 real, 88 repeats` in evidence/run-1213-latest.log), the pipeline holds a picture back
(window_switch.c:544-548), and the window thread only takes the newest package (window_switch.c
:498-517) -- the DS list's pictures can stay on screen several display frames: the user's "a few
frames".

The same staleness mirrors at the exit (the plan's "other direction"): the view turns NONE one game
step after the context dies (the clear is also only at the pad sample's tail, savelist.c:1106), so
the page can cover the title menu's first frame, and a held-back list picture can be presented
after the clear -- a flash of the DS list when the page closes.

## Ruled out (measured)

- **The load page's own transition (`sw.phase`)**: the title's branch returns at
  overhaul_camp_screen.c:4689-4690 *before* `switch_step` (:4716): `load_page_draw` has no
  slide/fade of its own and draws whole and opaque on its first frame. The `sw` phases are the camp
  menu's page switches only.
- **`applied`** (overhaul_camp_screen.c:509): the one-screen picture's model-window flag, read only
  by the shop hand-over (:4671). Not on this path.
- **`load_page_draw` returning 0 while the pieces load**: `load()` (overhaul_camp_screen.c:451,
  files_load + save_load) runs inside the first draw and the pieces are kept (:4703): one stall,
  not missing frames. The page shows immediately once the gate is 1 (the user: "the HD list itself
  works").
- **save_screen's deferral** (`khdays_camp_screen_draws_save`, save_screen.c:319): it defers
  save_screen, never suppresses the load page.
- **The ab turn / the guard**: `hd_save_list = on` (not ab) is always on; `khdays_savelist_available`
  is up (the page draws after the flash).

## What the fix is (step 1+, this doc is measurement only)

Publish the view at the frame's publish too (window_switch.c's `khdays_host_frame_publish`, the
same game step whose picture is mailed): the state machine's activation (`make_rows`) and
`publish` run at the end of the step that creates the list, so the picture of that very step is
presented with the page over it; and the same edge clears the view when the list is gone (only when
it is LOAD), so the page leaves with the picture that replaces the list. The gate
(`khdays_savelist_title_load_page`) keeps its name and meaning. Off (hd_save_list = off and ab's off
turns) changes nothing: nothing is published there today and nothing will be. Host test: the
frame-by-frame sequence in tools/tests/savelist_test.c with `-DFLASH_SABOTAGE` (the frame publish a
no-op again) that it must catch, plus the wiring grep-check for the Switch's call.
