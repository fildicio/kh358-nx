# UI bugs: diagnosis (problems 1–2 only)

Step 0 of evidence/TASK.md: measured from `evidence/run-1213-long.log` (one 45k-line run, 460 MHz,
gpu2d_partial ab / file_cache on) and the code, before any fix. Problems 3 (flashback portrait) and
4 (missing combo prompt) are out of scope for this run and are not diagnosed here. Every log
reference is a 1-based line of the run log. 30 fps = 33.3 ms per frame; the per-second `collect:` /
`seq:` / `window:` lines in the log are one-second windows (events.c:518 `report_at = enter + 1s`).

---

## Problem 1: TEXT HITCH (text printed -> frame drops)

### What a text box open costs, in order

1. **Days re-loads the NFTR font file.** The beat's "last file" is the font right before the hitch
   window: `beat2: ... file 210 text/font_eu_10s.nftr` (log 2147), and the very next line is
   `window: 81 frames composed, 19.8 ms each (worst 252.2)` (log 2148) — a 7.5-frame compose stall
   in that second. The same fonts load again and again over the run: `beat2 ... file 57/210/330/499
   text/font_eu_10*.nftr` (log 1222, 2147, 8827, 8942, 9109, 9240, 9359) and the file cache's own
   tally `text/font_eu_10all.nftr: 149 loads (149 the game's)` (log 3112), `font_eu_10s.nftr: 5 / 2
   / 1 loads` (log 9811, 10568, 42284). The reads themselves are cheap (0.02–0.08 ms in those same
   lines) — the cost is the game-side NFTR parse and what it forces on the port side.

2. **The port's per-font caches are keyed by the game's block pointer, so a reload rebuilds them
   all.** `port/ui/text.c`:
   - `font_path()` looks bindings up by `(font, info)` where `info = *(u32 *)KHDAYS_W(font)`
     (text.c:863–874); a font block reloaded under a new address misses every binding.
   - `font_codes()` re-reads and re-parses the CMAP tables on every miss (text.c:880–946).
   - `bind_charmap()` re-runs and re-feeds the HD font observer
     (`khdays_hd_font_bind_charmap`, text.c:948–955 -> `port/runtime/mods/fonts.cpp` atlas
     observe/preload).
   - `ButtonFont` is found by `(info, glyphs, map)` pointers (text.c:1004–1006); a new block means a
     new entry whose `f->head != head` always holds for a fresh zeroed slot, so the button-glyph
     table is rebuilt (text.c:1015–1050).
   - The text canvases' glyph ops are then re-emitted and their images rebuilt (`emit_op`
     text.c:1236; the display compare text.c:2025–2027 only helps while ops are unchanged).

3. **The text part re-collects and the compose pays for the changed tiles.** Measured per-second
   costs in the windows where text appears (log 957, 990, 1745, 2064, 2217, 2599, 2780, 2912, 6435):
   `collect: text 20.99–75.83 ms` with `collect: hud 52–68.75 ms` beside it (log 1905–2780) — vs
   `text 1.17–5.35 ms` with `hud 30.6 ms` in quiet seconds (log 3339–3941). The text canvases are
   rebuilt in those seconds: `ui text: text_diag: canvas 30046d10 ... detached 1 ... clears 114`
   (log 2125), and the second's compose worst is the 252.2 ms above.

### What it is NOT

- **Not the HD text path.** The canvas in the hitch window is `hd 0` (log 2125) = the fallback path
   ("FALLBACK: no captured glyphs", text.c:4078–4082), so no HD glyph atlas is drawn there.
- **Not slow file I/O.** file_cache reports 0.02–0.08 ms per font load (log 3112, 9811).

### Cause (one line)

A text box open re-loads + re-parses the NFTR font and, because text.c's font state is pointer-keyed,
rebuilds the charmap/button-glyph tables and the text canvases from scratch: identical bytes, full
rebuild — the hitch is that rebuild plus the re-collect of the text (and HUD) parts and the changed
tiles' compose.

### Fix plan (behind `ui_fixes`, later commit)

Keep the built font state across identical reloads (content-keyed, e.g. the existing `head` word
plus byte count, or a memcmp of the block) so a text box open only pays the glyph drawing itself.
Host test: synthetic font blocks in the `hd_text_test.c` style — rebuild from a second identical
block must produce byte-identical canvas/ops, and a *changed* block must rebuild; a
`-DUI_FIXES_SABOTAGE` build (cache serves the old state after a real change) must FAIL the test.

---

## Problem 2: HEART COUNTER LAG (counter changes/moves -> frame drops)

The counter is `port/ui/heart_points.cpp` ("Ov002's counter ... replacement animation lives entirely
in SEQD", heart_points.cpp:1). Its rows/glyphs/particles are SEQD clips; `submit()` (heart_points.cpp:208)
encodes each animated state into a KhdaysSequenceImage program with `KSI_CLEAR = 1` (heart_points.cpp:239)
and submits it as a 3D polygon (`khdays_g3d_sequence_polygon`, heart_points.cpp:~262). The package
copy is `khdays_heart_commands` (heart_points.cpp:439, called from
`port/runtime/display/display.c:870`).

### What a counter change/move triggers

1. **A whole-canvas CPU redraw of the counter's program, every change.** The Switch draws 3D
   sequence programs on the CPU ("seq_3d", `port/host/switch/sequence_switch.c:693–735`): only
   *unchanged* programs skip (hash gate `khdays_sequence_nx_3d`, sequence_switch.c:1455–1462), but
   every real change redraws the **entire canvas** — `draw_3d_job` (sequence_switch.c:700–735) has
   `rows.part = 0` and no memo, unlike the 2D pictures' `draw_job` whose memo/partial redraw
   (sequence_switch.c:576–670, 778–791) redraws only the changed quads' old+new boxes. Measured:
   `seq: the 3D sequences (seq_3d): 77 drawn on the CPU, 5.17 ms each (its worst 12.62)` (log 3237),
   `138 drawn, 1.89 ms each (worst 18.28)` (log 9223), `62 at 1.36 (worst 6.26)` (log 9025),
   `115/110/119/37` (log 9336, 9496, 9767, 9645). Per-program one-offs name the redraw size and
   cost: `program 2 (188x168, 6 quads) ... 2.81 ms` (log 2375), `program 5 (72x38, 5 quads) ... 1.26 ms`
   (log 8940), `program 0/1 (34x34, 6/8 quads) 0.19/0.25 ms` (log 9667–9668). A 12.6–18.3 ms redraw
   inside a 33.3 ms frame is 1–2 dropped frames; rows animating (motion tracks, heart_points.cpp Row)
   change the program on many consecutive frames.

2. **HUD picture refills beside it (yes, but not a whole-2D recompose).** The HUD pictures redraw
   7–126 times per 300-frame window at 16–41 ms each: `the drawing 41.26 ms each one drew (its worst
   94.15: output 56, 288x288, 3 quads)` (log 2239), `18.90/44.08` (log 3236), `19.40/50.75` (log 9024),
   `16.05/99.53` (log 9222), `15.90/95.01` (log 9335), `19.04/59.73` (log 9495), plus later `output
   62, 432x288, 28 quads` (log 14823, 38513, 39014) and `output 40, 1119x129, 12 quads` (log 15927,
   26310, 36600). Output 56 is the 288x288 minimap-radar picture (`minimap.cpp:416`
   `radar_output = khdays_ui_image_get(96 * resolution, ...)` = 288 at resolution 3; identified as
   "the 288x288 minimap" in sequence_switch.c:59), whose program is rebuilt whenever the map scroll
   moves (minimap.cpp:399–445). Partial redraws save only part of the work: `seq: partial redraws:
   30.8–62.2% of the redrawn pictures' texels drawn again` (log 3235 and later). Their texels then
   remap 2D windows: `hd2d: 0 pages mapped whole, 231–324 windows alone` in HUD-active seconds (log
   2065–2781) vs `42–154` quiet (log 3340–3545) — the 2D compose recomposes those windows (`window:
   81 frames composed, 19.8 ms each (worst 252.2)`, log 2148, one such second), but nothing
   recomposes the whole engine 2D.

3. **`collect: hud` spikes (yes).** 30.6–30.7 ms/second even with text idle (log 3339–3941) and
   52–68.75 ms/second where the HUD is active (log 1905–2780). The unchanged-part replay
   (`khdays_ui_collect` -> parts.c/elements.c:843–892) is defeated by `khdays_ui_part_mark
   (KHDAYS_UI_HUD)` callers; the run's own culprit tracer (`part_mark: HUD marked from %p (version
   now %u)`, elements.c:228, printed because the run set KHDAYS_PROFILE) shows 6 distinct callers
   (log 25, 1345, 1468, 2851, 8925, 9665) with the HUD version climbing to 1673. hp_hud and
   party_hud were gated by an earlier fix (docs/ai-tasks/fix-fps-and-lag.md "HUD part_mark storm");
   the marks still unconditional on `was || valid` are `port/ui/kh2_portrait_hud.cpp:249`,
   `kh2_enemy_hud.cpp:126`, `kh2_mission_2d.cpp:950/997`, `kh2_hud_labels.cpp:253`. The heart
   counter itself never marks (`heart_points.cpp` has no `khdays_ui_part_mark`/`khdays_ui_changed`),
   but its events land beside the widgets that do.

4. **Not an HD picture upload.** No `hd_deko3d.c fill()`/upload spike correlates with the counter in
   the log; the only per-second mapping evidence is the `hd2d:` page/window counts above.

### Cause (one line)

Each counter change/move rebuilds its SEQD program and the host redraws the whole counter canvas on
the CPU per change (no partial redraw on the seq_3d path), on top of the HUD pictures' refills and a
`collect: hud` that cannot replay because ungated HUD marks keep its version climbing.

### Fix plan (behind `ui_fixes`, later commits)

1. Give `draw_3d_job` the same memo partial redraw `draw_job` has (changed quads' old+new boxes;
   the existing `memo_check` proof is bit-for-bit vs the whole drawing and found no mismatch in this
   run). Host test: vanishing/moving quad scenarios vs whole draw, bit-for-bit (GHOST LESSON), plus
   `-DUI_FIXES_SABOTAGE` caught. Moves that change the header (KSI_VIEW_*) legitimately keep the
   whole-canvas behaviour.
2. Gate the remaining `was || valid` HUD marks on real content change (the pattern of the earlier
   hp_hud/party_hud fix), cutting the 52–68 ms/s active-window `collect: hud` back toward the 30 ms/s
   floor. Host test: probe/mark scenario, exact-equal mark counts vs reference; sabotage caught.

Both fixes leave the picture identical (the task's requirement); tutorial/movie scenes keep today's
behaviour (`p->situation.tutorial/.movie` gates where relevant).

---

## Note requested by the task (no fix)

The Day-72 giant-Heartless cutscene question: this run contains no movie at all — every `beat:` line
is `video 0+0 ... (movie 0, ...)` (412 beats, e.g. log 34–54), so no cutscene ran in this log and
there is nothing to correlate.
