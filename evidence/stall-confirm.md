# Step 0's confirmation: which loads cause the stalls (run-1211-460mhz.log, 460 MHz)

Measured from the log's own lines (`game: %u ms without a wait, scene %u` is the stall itself; the
`beat2: ... file <serial> <path>` beside it is `khdays_beat_last_file`, the engine load begun last
and named before its first read -- a name that stands still is the load that stalled).

- 240 stalls in the 11 Dec run; 67 of them >= 100 ms (median 129, max 293, sum 10836 ms).
- Scene 2 (the field) holds 65 of the >= 100 ms stalls' cost: 9257 ms; scene 6: 1349 ms.
- The loads standing at the big stalls are the same files the beat2 lines name again and again
  (the serial beside the name rising: re-loads of the same file): `text/font_eu_10all.nftr`,
  `text/font_eu_10s.nftr`, `text/font_eu_08s.nftr`, `UI/btl/en/cmd.s.z`, `UI/nldg/nldg.pbg.z`,
  `ba/ma/f0_mo.p.z`, `UI/cm/cm_save.ui.z`, `ev/EV_S.p2`, `mi/mo/*.p2` entries. Qwen's table
  (stall-table.txt) shows the same set from the other direction (the names in the 40 lines before
  each stall): `snd/sound_data.sdat` 35 loads, `ba/ch/cp.z` 29, the fonts 29+15, `ba/ch/se.p2` 28.

Who calls: the game thread's synchronous read. The load's bytes come through the card bus
(`runtime/core/card.c` -> `khdays_files_read` -> `khdays_rom_read` -> `rom.cpp`'s GAME_FILE region,
an ifstream on the SD), on the thread that is parked in the stall sampler's chain
(`io_regs.c khdays_stall`). The sound thread reads `sound_data.sdat` through its own reader
(`khdays_rom_reader_read`), same regions.

What the logs do not hold: the size and the milliseconds **per load** -- no line carries them. That
is what step 0 adds: `file_cache <mode>: <file>: <loads> loads, <bytes>, <ms>` once per 300 frames,
behind the `file_cache` setting (`port/runtime/core/rom.cpp khdays_rom_load_stats_log`, printed at
the 300-compose boundary in `compose2d_deko3d.c`).
