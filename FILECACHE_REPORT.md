# FILECACHE_REPORT — file_cache (off|on|ab): the repeated loads answered from RAM

Branch `lever-stallcache`, worktree `khdays-port-stallcache`. Named after the lever
(FILECACHE_REPORT.md, as PARTIAL2D_REPORT.md after gpu2d_partial). No Switch target was
configured or built; no shader source touched; nothing outside this worktree touched.

## What the stalls are (step 0, measured first)

Confirmed from `evidence/run-1211-460mhz.log` (see `evidence/stall-confirm.md`): 240 stalls
(`game: N ms without a wait`), 67 of them >= 100 ms (median 129, max 293, sum 10 836 ms),
9 257 ms of it in scene 2 (the field). The load standing at each stall is named in the
`beat2: ... file <serial> <path>` beside it (`khdays_beat_last_file`): the same files again and
again -- `text/font_eu_*.nftr`, `UI/btl/en/cmd.s.z`, `UI/nldg/nldg.pbg.z`, `ba/ma/f0_mo.p.z`,
`ev/EV_S.p2`, and (Qwen's table) `snd/sound_data.sdat` 35 loads, `ba/ch/cp.z` 29. Who calls: the
game thread's synchronous read -- `runtime/core/card.c` -> `khdays_files_read` ->
`khdays_rom_read` -> `rom.cpp`'s GAME_FILE region, an ifstream on the SD; the sound thread reads
the same regions through its own reader. Per-load size and ms were nowhere in the log; step 0
added them (below).

## Files changed

- `port/runtime/core/file_cache.c`, `file_cache.h` — the cache: whole small/medium files kept
  after their first load (any later read of any part hits), a big file (`sound_data.sdat` and
  kin) kept as the **ranges** its loads read (never whole past `file_cache_mb`), touching ranges
  merged; key = path+offset+size; LRU under the byte budget (`file_cache_mb`, default 64);
  `khdays_file_cache_write`/`_drop` leave nothing kept for a written file (writes bypass).
- `port/runtime/core/rom.cpp` — GAME_FILE reads answered through the cache behind the setting
  (`khdays_switch_file_cache_on()`, so `ab` alternates per 300-frame window); a miss reads the
  same open stream the direct path uses (byte-identical, the tail past EOF untouched like the
  stream's read). Plus step 0's measurement: per-file loads/bytes/ms summed per window,
  `khdays_rom_load_stats_log(label)`. `khdays_rom_file_cache_written` drops what is kept for a
  file the host writes.
- `port/runtime/core/rom.h` — the two declarations.
- `port/host/switch/files_switch.c` — `khdays_host_write_file_atomic` calls
  `khdays_rom_file_cache_written` after a successful save write.
- `port/host/switch/include/switch_sys.h`, `profile_switch.c` — settings `file_cache`
  (off|on|ab, default 0) and `file_cache_mb` (1..512, default 64), their parse, the
  settings.ini template text, and the boot echo `settings: file_cache=... file_cache_mb=...`.
- `port/host/switch/compose2d_deko3d.c` — `khdays_switch_file_cache_on()` (the ab turn's
  resolution), `file_cache == 2` **inside the `++lever_turn` gate** (the lesson), and the
  `file_cache` line printed once per 300 frames after the flip with the label of the window
  that just ran (the flipped turn's inversion, gpu2d_partial's rule).
- `port/CMakeLists.txt` — `runtime/core/file_cache.c` in the sources.
- `tools/tests/file_cache_test.c`, `file_cache_test.sh`, `file_cache_ab_check.sh` — the tests.
- `evidence/stall-confirm.md` — step 0's log confirmation.

## Tests (host only)

- `tools/tests/file_cache_test.sh` — **plain PASS** (7 checks: random reads through the cache
  == the straight reads bit for bit, 5000 random offsets/sizes incl. past EOF; a repeated read
  stops touching the source; a small file kept whole serves other parts; eviction keeps the
  budget and bytes stay right; writes bypass and a written file is read fresh; a dropped file
  is read again), and the **`-DFILE_CACHE_SABOTAGE` build FAILs, caught** (its
  `khdays_file_cache_write` keeps the cached old bytes: a stale read after the source changes --
  case 5 fails, exit 1).
- `tools/tests/file_cache_ab_check.sh` — **PASS**: `file_cache == 2` is in the `++lever_turn`
  gate (its ab turns for real), the ab label is the window that just ran, and tutorial/movie
  scenes (`!p->situation.tutorial && !p->situation.movie`) keep composing whole.
- Regression: `arm7_test.sh`, `frameskip_test.sh`, `gpu2d_dirty_test.sh`, `partial2d_test.sh`
  (its own tutorial/movie whole-compose case), `reuse_verdict_test.sh`,
  `theater_music_test.sh` — all PASS (plain passes, sabotage caught).
  `gpu2d_empty_proof.sh` FAILs without its captured dump dirs (it proves over hardware dumps:
  "0 frames"); unrelated to this lever.
- `rom.cpp` syntax-checks clean with `-DKHDAYS_SWITCH` on the host compiler (C++20);
  `file_cache.c` compiles clean with `-Wall -Wextra`.

## Expected gain

The repeated loads are the stalls: of the 67 big stalls' 10 836 ms, the great majority sit in
loads of files that load 15-35 times a session. With `file_cache = on` every load after the
first of a file comes from RAM (~0 ms): expect the >= 100 ms stall count and ms in scene 2 to
drop by roughly 60-85%, the field scene's 9-11 s of stalls down to the first load of each file
per scene (a few hundred ms each). `snd/sound_data.sdat`'s repeated archive loads (7 s in
Qwen's table) become RAM reads after their first load; its streamed blocks are kept as ranges
(no read amplification: a range is exactly what a load read) and evict by LRU if they churn.

## Risks

- The Switch target was not built (the rule): `profile_switch.c`/`files_switch.c`/
  `compose2d_deko3d.c` changes follow the files' own patterns exactly and are grep-checked, but
  only the host tests above prove behavior. `rom.cpp`'s Switch path compiles on the host.
- Threads: the game's and the sound's readers share the cache under lock trampolines
  (a std::mutex in rom.cpp); a miss reads outside the lock, so a slow SD read never blocks the
  other thread.
- Memory: the cache mallocs up to `file_cache_mb` (64 MB default) from the host heap, outside
  the game's window and heaps (`memory_switch.c`) -- no 3D/texture/heap budget is touched. The
  existing preload already mallocs up to 768 MB of file bytes; the boot's `rom:` line prints
  the free memory to check against. Lower `file_cache_mb` on a tight card.
- `file_cache = ab` toggles mid-load at a 300-frame boundary: a load can be served cached in
  part and straight in part; both paths return the same bytes.
- `khdays_file_cache_drop` matches names loosely (equal, or one the other's tail from a `/`):
  it can only drop too much (a needless re-read), never keep stale bytes.
- Off (the default) is byte-for-byte today: every new path sits behind the setting.

## Step 2 (optional): skipped

Warming during loading screens was left out deliberately: the LRU learns a scene's hot files
within its first seconds (their first load is the only cost left), and a warm needs a worker
thread plus a guess at the next scene's file list (per-scene learning) to move -- not remove --
the same SD bytes. If wanted later: record the file ids `khdays_origin_loaded` names per scene
id, and warm that list into the cache on the next visit's load, on the preload thread's pattern
(`rom.cpp preload_files`), never on the game's thread.

## The log lines to read (a hardware run with `file_cache = ab`)

- Boot: `settings: file_cache=ab file_cache_mb=64`
- Every 300 frames (the label is the window that just ran):
  `file_cache off: 41 files read, 912 loads (900 the game's thread), 83.4 MB, 4210.7 ms in the window that just ran`
  `file_cache on: 41 files read, 912 loads (900 the game's thread), 83.4 MB, 38.2 ms in the window that just ran`
  `file_cache: snd/sound_data.sdat: 35 loads (35 the game's), 36700160 bytes, 201.38 ms`
  (per file, by cost; more than 24 files: one `file_cache: and N more files: ...` line)
- Compare the alternating `on`/`off` windows' ms; and watch `game: N ms without a wait, scene 2`
  and the `stall[...]` samples shrink in the `on` windows.

## The settings.ini line to enable

    file_cache = on        # or "ab" for the A/B hardware run (alternating 300-frame windows)
    file_cache_mb = 64     # optional, the kept-bytes budget (default 64)
