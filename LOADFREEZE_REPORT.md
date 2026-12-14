# LOAD_FREEZE report

Evidence: `sd-1214-run48.log`. `tools/analysis/load_freeze.py --named sd-1214-run48.stalls.txt`
lists every game-thread stall over 40 ms (39 of them), its cost split and the top frames of its
nearest hitch/stall stack sample, grouped by cause. Frames are named by `scripts/decode-stall.py`
against the run's own build (kept as `sd-1214-run48.stalls.txt`).

## Causes (39 stalls, grouped)
| cause | stalls | ms | worst | share |
|---|---|---|---|---|
| no stack sample near (the run's 120+300 samples ran out) | 24 | 1415 | 82 | 47% |
| save system attach + SD reads (`CARD_IdentifyBackup`, slots) | 1 | 807 | 807 | 27% |
| room/scene set-up (seq archives' VRAM set-up) | 4 | 226 | 58 | 7% |
| panel opening + refresh | 3 | 186 | 66 | 6% |
| UI text rows (fonts, glyphs) | 2 | 112 | 56 | 4% |
| 3D draws + DMA | 2 | 111 | 60 | 4% |
| SD dir scans (`list_folder`/`switch_mods_find`) | 1 | 64 | 64 | 2% |
| overlay/function lookup | 1 | 63 | 63 | 2% |

The stalls are the game's loads' set-up on the game thread. Behind them the dominant load cost is
repeated SD reads of files the loads ask for again and again: `snd/sound_data.sdat` **18,337 loads
(16,361 the game's thread), 27,257 ms in one window**, plus a long tail of **116–134 distinct
small UI/text/db archives, 2,385–4,923 loads per window**. `file_cache` keeps the bytes but a first
load still reads them off the SD; `ram_preload` primes a fixed hot list at boot but not that tail.

## Fix — `load_freeze` (default `off`)
`settings.ini load_freeze = off|on|ab`. On a file's **first** load, read it whole into the file
cache's kept ranges (per-file 4 MB cap, shared `file_cache_mb` budget) so its later loads are RAM
hits instead of more SD seeks. It reuses the primer's chunked fill (`khdays_ram_preload_head`)
through the same stream, so the kept bytes are **exactly** the on-demand bytes — only *when* they
are read changes, never *which* bytes — so the game's results are identical. Plumbing copies
`gpu2d_blocky` (field at the end of `KhdaysSwitchSettings`, default at the end of the initializer,
template line, parse case, settings log line; `ab=2` in the `++lever_turn` gate + an ab log line
labelled with the window that just ran).

## Expected saving
For the ~130-file windows, the ~4,900 loads collapse to ~130 SD fills (one per file) — the repeated
reads behind the "game's own (its loads' unpacking, set-up)" freezes go to RAM. It does **not**
address the one-time 807 ms save attach or the deep VRAM set-up (those are `hitch_io` / lazy-VRAM
territory); it targets the recurring repeated-read component of room/panel/UI load freezes.

## Tests (host)
- `tools/tests/load_freeze_test.sh`: **PASS (plain passes, sabotage caught)** — 9 checks (read-ahead
  bytes = on-demand bytes bit-for-bit; a file read ahead once; loads inside it answer from RAM;
  the shared cap holds). `-DLOAD_FREEZE_SABOTAGE` (kept under a wrong name + budget thrown away)
  is caught (3 FAIL).
- `tools/tests/load_freeze_ab_check.sh`: **PASS** (turn advances, ab label = window that ran,
  setting parsed, source listed in `port/switch/CMakeLists.txt`).
- `tools/tests/unpack_cache_test.sh`: **PASS** (regression).

## Risks
- Read-ahead spends SD + cache on a file a load may touch once. Mitigated by the per-file 4 MB cap
  and the shared budget; a file over the cap keeps only its head.
- Memory stays inside `file_cache_mb` (LRU eviction), so no unbounded growth.
- `ab` fills only in some windows, so its pairs include windows where repeats read on demand.

## Commit
`9b10140a` (this report is the next commit).
