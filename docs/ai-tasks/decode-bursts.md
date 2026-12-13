# Decode bursts on the game/compose threads (Step 0, measured -- no code)

From `evidence/run-1213-alllevers.log` (243 `phases:` windows of 300 frames, ~72.9k frames)
plus the code each phase is timed in (`port/runtime/core/phases.h` names the source file).

## Every decode/import/load that runs ON the game or compose thread during play

| what (phase / log line) | where | total ms | calls | max single | max burst per 300-frame window | frames lost (burst/33.3) |
|---|---|---|---|---|---|---|
| file/sound-bank first loads (`game: N ms without a wait`) | rom.cpp/file first reads, `stall:` samples 9-24 frames | 9 events of 52-158 ms in scene 2 | 9 | 158 ms | 158 ms | **4.7** |
| sound bank loads (file_cache window: `snd/sound_data.sdat` 19423 loads) | sound, game's thread | 18003 ms (spread) | 19423 | ~1 ms each | n/a (steady) | (file_cache's lever) |
| **HD decode** (PNG of the 3D's mod textures at first draw) | `textures.c` `replacement_for` -> `khdays_png_read` (libpng) | 134.9 | 8 | **31.96 ms** | **52.17 ms (3 x 17.4)** | **1.57** |
| model load (a mod model read + set up) | `model_load.cpp` (game's thread part) | 3.2 | 3 | 2.56 ms | 2.56 ms | 0.08 |
| model pose / skin / cloth (first use and steady) | `models.cpp` | 15024 / 5332 / 2221 | 13563 / 13257 / 5259 | 5.03 / 0.84 / 2.13 ms | 113 / 40 / 14 ms (spread over 30-120 calls) | steady cost, not a burst |
| font raster / mod 2D layouts (libpng) | `font_raster.cpp`, `composition.c` | not phase-counted | — | (in `c2 hd2d` 40 ms/8 windows = mapping, not decode) | — | — |
| file_cache first reads | file_cache's own report | — | — | — | — | already its lever (FILECACHE) |

The plan's example lines from the log:

- `phases: ... HD decode 52.17 ms (3, 17.389 ms each), model load 2.56 ms ...` -- right after
  `stall: sample 66, 21 frames, the game's frame 790` (a character/room appearing in scene 2).
- `phases: HD decode 13.85 ms (2, 6.925 ms each)` at game frame ~650, `HD decode 25.65/31.96/11.26 ms`
  in later windows: 8 decodes whole run, 1-3 per appearance, 7-32 ms each.
- `game: 52..158 ms without a wait, scene 2` (9 of them) are file first reads -- file_cache's domain.

## Ranking by frames lost (burst ms / 33.3)

1. file/sound-bank first loads: up to 158 ms = 4.7 frames -- **not ours** (FILECACHE lever, merged).
2. **HD decode: 52 ms window burst = 1.6 frames, 32 ms single = 1 frame -- the 30 fps tail.
   ON the game thread at first draw of each texture** (the plan's example: 17-52 ms bursts).
3. model load 2.6 ms (a worker already exists for the slow part: `load_ahead`, `imported()`).
4. model pose/skin/cloth: steady per-frame cost, not decode bursts.

## Which can be done earlier/off-thread without changing results

**HD decode can.** The mapping name -> PNG file is known as soon as the game loads the
texture file into a texture bank (`texture_banks.c` `khdays_texture_banks_close` -> `upload()`
records the file each bank byte came from; `names.cpp` `names_of(file).textures` lists that
file's texture names). The decode is pure: `khdays_png_read(path)` returns the same bytes
whenever it runs. So: **decode the mod's replacement PNGs when the room/character's texture
file loads ("the room starts loading"), not when each texture is first drawn** -- on a worker
thread (the idle cores: the pinned census shows core 0/1 at 0%), copying how `model_load.cpp`
makes its import worker (`pthread_create` + `khdays_switch_sys_pin`, Switch only; `std::thread`
on the host, `no runtime std::thread` on the Switch).

First draw then serves the decoded bytes from `png_io.c`'s kept-picture list
(`khdays_png_preload`: "Decodes a PNG now (any thread) and keeps it for the next
khdays_png_read of the same path"), so the draw path's results are byte-identical -- the same
stb_image decode of the same file. Costs RAM for pictures that may never be drawn: capped by
`decode_ahead_mb`, fall back to on-demand past the cap.

Not chosen (kept for later): model import decode-ahead (already has `load_ahead`/`imported()`
workers and only costs 2.6 ms), font raster and mod 2D layouts (no measured bursts),
.kbc reads under `hd_bc` (a memcpy, no burst; the PNG path is what bursts).
