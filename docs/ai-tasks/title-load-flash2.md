# Title-load flash, round 2: why one SECOND (title-load-flash2)

Task 1 (docs/ai-tasks/title-load-flash.md, FLASH_REPORT.md) fixed the one-frame race: the save
view now publishes at the frame-publish edge (`khdays_savelist_frame_done`, before the mailbox
swap), so the picture that first holds the game's own DS list is presented with the port's HD
load page over it. On hardware (the run of 13 Dec 2026) the flash is still there -- but now it
is **about one second** of the DS save list between the title's Load and the HD page. This is
step 0 of evidence/PLAN2.md: measure before fixing. Every number below is a line of
`evidence/run-1213-flash-test2.log` (the only hardware run of the flash since task 1).

## What the current log settles

- The load list opens at line 3447: `beat2: ... file 83 UI/load/lrd_en.s.z` -- the game begins
  reading the load list's own words. The window's compose cost jumps exactly there:
  `window: 150 frames composed, 0.7 ms each (worst 5.0)` (line 3267) ->
  `window: 140 frames composed, 5.4 ms each (worst 73.5)` (line 3448) ->
  `window: 84 frames composed, 33.3 ms each (worst 74.3)` (line 3677), and
  `two: 240 frames of both screens whole, compose 67.9 present 1.1 ms each` (line 3463).
  Whatever the page does first is expensive and stays expensive for at least 84 presents.
- It is NOT a one-second stall of either thread at the present: the only `game: %u ms without a
  wait` lines in the whole log are 170 / 73 / 114 / 121 / 111 ms (lines 171, 3792, 7041, 7835,
  9532), and the `present60` gap near the flash is 76.1 ms (line 3502's block). The huge gaps
  (17965.3 ms at line 210, 674.9 ms at line 3793) are boot/idle, before the title.
- It is NOT the window thread frozen: presents kept coming through the whole window (4352 ->
  4434 presents across lines 3448-3677).

## What the current log CANNOT settle -- and that is the measurement

The log has **zero** `save list:` / title lines: before this commit the savelist only logged
rare events, so the page's own timeline (when the context was first seen, when the rows were
made, when the pieces loaded, when the page first drew) is invisible. The one second could be
any of PLAN2's four candidates, and the run cannot tell which. The lines added in this commit
(they cost nothing and stay in) settle it in ONE boot of the same scene:

| line to read | settles |
|---|---|
| `save list: the title's context first seen (state %d) at t+0 ms` | the anchor: the Load's clock starts when the game's list context is first seen (the state machine's first sight, within a frame of the A press). Everything below is `t+` on this clock. |
| `save list: the title's state %d at t+%llu ms` | (b): if the DS list is drawn while the context's state is still 0/1 (its fade), the states here line up with the second of flash |
| `save list: the rows made in %llu ms (t+%llu ms, %d files of %d)` | (a): the 99 slots' SD reads + 5 message databases + the levels' count, and where its cost lands on the Load's clock |
| `save list: the page's pieces loaded in %llu ms at t+%llu ms (ok\|incomplete)` | (d): `load()` (the layouts' parse, 7 ROM string tables, files/save pieces). A line EVERY frame with `incomplete` is the load retried per frame -- that alone is the one second and explains the 33.3 ms composes |
| `save list: the page not drawn at t+%llu ms (reason)` | (c)/(f): each stretch where the present shows the game's own list, and why: its pieces not loaded, or the save page's pieces not loaded |
| `save list: the page first drawn at t+%llu ms` | (e): the first present with the page. `t+` here minus `t+0` is the flash's length as the page sees it |
| `save list: the title's list left at t+%llu ms` | the exit edge (the page must leave with that picture) |

Compare `the page first drawn` with the hardware video the player sees: if the DS list is on
screen BEFORE `context first seen`, the detection itself is late (a fifth case the lines expose)
and the fix's gate must widen; if it appears after, the cover below hides it and the number says
which preload earns its keep.

## The candidates, as the code stands (proved / killed)

- **(a) make_rows is slow on first sight -- still live, the strongest code-level suspect.**
  `title_start` runs `make_rows` (savelist.c) on the first sight of the context: 99x
  `khdays_slots_state` (SD reads), 5x `MsgDb_LoadDb`, `level_of` per saved slot. It runs in
  `khdays_savelist_frame_done` BEFORE `publish` -- so if it takes ~1 s, the view (and the page)
  is late by exactly that, while the window keeps presenting the previous picture. Nothing
  preloads it.
- **(b) context state 0/1 (fade) shows the DS list while the page waits -- mostly killed.**
  `title_list()` accepts `STATE <= 8` (the fade states included), and the page draws over those
  pictures too; the state line above proves or kills the rest on hardware.
- **(c) the one-picture gate / `applied` / `sw.phase` fade holds the page back -- killed for the
  gate, open for the draw.** The present runs the overlay whenever
  `khdays_present_one_picture() && khdays_savelist_title_load_page()` (present_deko3d.cpp:839);
  `one_picture` is the window mode, not a per-frame state. But `load_page_draw` RETURNS 0 while
  `!s.ok || !save_ready()` and then NOTHING draws over the DS list -- the flash's door, whatever
  makes the pieces late.
- **(d) the page's assets decode lazily on first draw -- half-killed, still live through (c).**
  The PNG atlases (`layouts/campsave`, `layouts/files`) are preloaded at boot
  (`khdays_camp_preload`, camp_look.c, from rom.cpp's preload thread). What is NOT preloaded:
  the layout txt parse, the 7 ROM string tables (`UI/cm/str/*`, `UI/mlt/*`, `UI/load/lrd_*` via
  `khdays_layout_strings`), `files_load`/`save_load` -- and on top of that `load()` RETRIES every
  frame when it returns incomplete (`forget()` clears `s.layout.renderer`, so the
  `renderer != s.layout.renderer` test is true again): a per-frame reload is the 33.3 ms compose.

## The fix (the next commits)

Cause-agnostic per PLAN2: while the title's load list exists and the page is not drawn over the
picture, the present shows **opaque black over the two screens' area** -- the DS list is never on
screen whatever the cause. The decision lives in savelist.c (`khdays_savelist_load_cover`, with a
`FLASH2_SABOTAGE` build the host test must catch), and the page/rows are warmed earlier where the
measurement says it pays (the rows at the title's first sight, the pieces the boot preload already
covers). `hd_save_list` off is byte-identical; the camp save page is unchanged. The lines above
stay in: the next hardware run must show `the page first drawn at t+small` and no `the page not
drawn` stretch without a black cover under it.
