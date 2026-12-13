# DECODE_AHEAD -- the HD replacement pictures decoded ahead, off the game thread

The 30 fps tail's decode bursts: the mod's HD PNGs drawn instead of the game's 3D textures were
decoded **on the game thread at each texture's first draw** -- 7-32 ms each, 17-52 ms when a
character or room appeared (measured from `evidence/run-1213-alllevers.log`, ranked in
`docs/ai-tasks/decode-bursts.md`: `phases: ... HD decode 52.17 ms (3, 17.389 ms each), model load
2.56 ms ...` right after `stall: sample 66 ... the game's frame 790`; up to 1.6 frames lost).

## Hardware result: the warm queued NOTHING -- which step yields zero (task 2's measurement)

Measured from `evidence/run-1213-decode-test.log` (the last boot; `decode_ahead = ab`,
`decode_ahead_mb = 16`, HD mods on): 12 windows, every `decode_ahead:` line says
`0 pictures (0.0 MB) decoded ahead, 0 past decode_ahead_mb left to their first draw`, while the
game thread still paid the first-draw bursts -- `phases: ... HD decode 12.64 ms (2, 6.321 ms each)`
(line 867), `29.95 ms (3, 9.982 each)` (1469), `12.90 ms (1, 12.903 each)` (7000),
`30.79 ms (1, 30.787 each)` (8142). Seven decodes through textures.c's `replacement_for ->
khdays_png_read`, zero warmed. Code-traced where the funnel drops:

- **The bursts are bank/seen textures, not model/glTF art**: `grep -rn khdays_png_read port/` shows
  the `KHDAYS_PHASE_HD_DECODE` seam is only textures.c's `replacement_for`, reached only from
  `khdays_textures_mod_replacement` (texture_banks.c `mod_texture`) and `khdays_textures_shown`'s
  seen table. model_load/glTF never touches it. Both paths name textures through
  `khdays_names_texture`: `"<label>/tex/<texture>@<palette>"`.
- **THE zero (name-form mismatch)**: `replacement_for` (textures.c 480-491) asks
  `graphics/<name>@<palette>.png` **first** and falls back to `graphics/<name>.png`. The dump
  writes the full name `"<name>@<palette>.png"` (textures.c `dump()`), so that is the form the
  mods ship -- and the warm queued **only the fallback form** (`decode_ahead.cpp` `each_name`).
  `khdays_mods_find` therefore missed every palette-suffixed PNG: the exact `0 pictures` in every
  window while first draws kept decoding. (The task-1 report's assumption "the fallback name is
  what mods ship" was wrong.)
- **A second zero behind it**: the warm ran only inside `khdays_texture_banks_close`'s
  bank-allocation success branch, with `uploads[i].file` (set only when `origin.c` resolved the
  upload's source). A file whose bank fails to allocate -- or whose upload origin is unknown --
  never warmed, although its textures still decode at first draw via the seen table.
- **What to switch on to name the 4 decodes**: `KHDAYS_TRACE_TEXTURES=1` (textures.c's `trace`:
  `textures: <name> drawn instead from <path>` at each replacement) plus `KHDAYS_TRACE_ORIGIN=1`
  for the origin spans. The run had neither: the log holds only the startup `textures: entry ...`
  lines, and `texture memory:` (khdays_log) goes to the session log, not this one.

## The lever

`decode_ahead = off|on|ab` (default **off**), `decode_ahead_mb = 16` (the cap).

- **on**: when a texture bank's file loads (texture_banks.c `khdays_texture_banks_close`, the
  game's `Tex_LoadVram` hook -- "the room starts loading"), the file's texture names are listed
  (names.cpp `khdays_names_file_textures`) and the mod's PNG for each ("graphics/<name>.png" the
  name textures.c's own fallback uses) is resolved and decoded **on a worker thread of its own**
  (model_load.cpp's import-worker pattern: a detached thread -- the Switch's pthreads, no runtime
  `std::thread` -- pinned to core 1 and raised down, cores 0/1 idle in the log's pinned census).
- The draw path is **untouched**: `png_io.c`'s kept-picture list answers the first draw's
  `khdays_png_read(path)` with the very bytes decoded at the warm -- the same call, the same
  resolved path string, the same stb decode of the same file. Byte-for-byte the same result.
- **`decode_ahead_mb` (default 16 MB)**: the cap is kept *before* each decode from the PNG's IHDR
  header (w*h*4); a picture past the budget is left to its first draw as before. **The cap is never
  exceeded** (counted whole-run; nothing is freed early -- the bytes would be entries anyway, only
  pictures never drawn are extra cost).
- **off**: nothing of this runs (byte-for-byte today). **ab**: turns with `lever_turn`'s bit 0
  (file_cache's idiom) every 300 frames; the `decode_ahead:` line prints after the flip and labels
  the window that **just ran** (the inverted reading, file_cache's idiom).

## Files changed

- `port/runtime/mods/decode_ahead.h` / `decode_ahead.cpp` (new): the queue, the worker, the cap,
  the stats line. In `port/switch/CMakeLists.txt` (line with `../runtime/mods/decode_ahead.cpp`,
  grep-proven by the ab check) and `port/CMakeLists.txt`.
- `port/runtime/mods/names.h` / `names.cpp`: `khdays_names_file_textures` (one file's texture
  names, the palette-free form).
- `port/runtime/display/texture_banks.c`: the hook at the bank's file load (two lines).
- `port/host/switch/compose2d_deko3d.c`: `khdays_switch_decode_ahead_on` (the ab turn), the
  `decode_ahead == 2` entry in the `++lever_turn` gate, the 300-frame `decode_ahead:` line.
- `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c`: the settings
  (defaults 0/16, the ini text, `decode_ahead = ab` parses to 2, `khdays_switch_decode_ahead_mb`).
- `port/tests/texture_banks_test.c`: the new call's stub (its target still passes: `ok`).
- `tools/tests/decode_ahead_test.c`, `decode_ahead_test.sh`, `decode_ahead_ab_check.sh`,
  `decode_ahead_stub/` (the test's deterministic PNG codec over png_io's real kept-list code).

## Tests

- `sh tools/tests/decode_ahead_test.sh` -- **plain PASS** (6 checks): the warm's data byte-identical
  to the on-demand decode of the same file; the first draw takes the bytes decoded at the warm even
  after the file changed on disk; a picture past the cap decodes at its first draw; with the lever
  off nothing runs; a file's names are queued once.
  **Sabotage FAIL** (`-DDECODE_AHEAD_SABOTAGE` in decode_ahead.cpp: the picture queued under its
  relative name, so the read takes no kept picture and decodes at first draw): case 2 catches it,
  exit 1 -- exactly the bug class the warm is for.
- `sh tools/tests/decode_ahead_ab_check.sh` -- **PASS**: the `== 2` gate entry, the label of the
  window that just ran, the settings parse, and `runtime/mods/decode_ahead.cpp` listed in
  `port/switch/CMakeLists.txt`.
- `port/tests/texture_banks_test.c` target still passes (`texture_banks_test: ok`).
- GHOST lesson: not a kept-pixels path (no compose change) -- no vanishing-box scenario applies;
  tutorial/movie scenes and the whole compose are untouched (no edit outside the decode seam).

## Expected gain and the log lines to read

The 17-52 ms decode bursts leave the game thread: at a character/room appearance the frame no
longer pays up to 52 ms (1.6 frames) of PNG decode -- the worker pays it at the file's load, before
the textures are first drawn. With `decode_ahead = ab`:

- `decode_ahead: on|off: N pictures (X.X MB) decoded ahead, M past decode_ahead_mb left to their
  first draw` -- once per 300 frames, its label the window that just ran (pair the windows).
- `phases: ... HD decode ...` -- with the lever on (and the worker keeping up) its ms should drop to
  ~0 in the windows that load a character/room; the bursts move to the load, off-thread.
- `cores: ...`/`cpu: busy ...` -- a `decode ahead` pinned thread on core 1 (idle before).
- `file_cache:`/`stall:`/`game: N ms without a wait` -- unchanged (that is FILECACHE's territory).

## Risks and limits

- A PNG named only "<texture>@<palette>.png" (palette-specific art) still decodes at first draw:
  the warm covers "<texture>.png", the fallback name textures.c itself resolves to. Its burst is
  unchanged (rare; the fallback name is what mods ship).
- If a texture is first drawn before its warm finishes (a file loaded and drawn in the same frame),
  the draw falls back to on-demand as today -- identical data, no worse.
- `.kbc` files under `hd_bc` are not warmed (they are a memcpy read, not a burst).
- Memory: at most `decode_ahead_mb` (16 MB default) decoded ahead whole-run, checked from the PNG
  headers before decoding; pictures never drawn are the only extra cost (the drawn ones' bytes
  would be entries regardless).
- The Switch build is not run here (the architect builds): decode_ahead.cpp's `KHDAYS_SWITCH`
  branch (pthread worker pinned to core 1, `log_present` line) is copied from model_load.cpp's
  import worker and re-read; the host tests cover the data path both branches share.

## How to test on hardware

1. `settings.ini`:
   ```
   decode_ahead = ab
   decode_ahead_mb = 16
   ```
   (or `decode_ahead = on` for a steady run; `decode_ahead_mb` up to 512).
2. Play until a character/room appears a few times in scene 2 (the bursts' place), ~30 s more after
   each; stop and read the log.
3. Read: each `decode_ahead:` line's label (the window that just ran), the paired `phases:` line's
   `HD decode` ms in the same window, and the `stall:`/`game: N ms without a wait` lines near the
   appearances. Win = on-windows show `HD decode ~0` and no 17-52 ms phase bursts at first draws,
   with `N pictures (X MB) decoded ahead` in the same windows' decode_ahead lines.
4. `decode_ahead = off` must behave exactly as the build before it (byte-for-byte today): the
   decode_ahead line is gone and HD decode bursts return at first draws.
