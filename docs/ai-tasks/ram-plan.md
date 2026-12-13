# RAM plan: what to keep in memory, sized from real numbers

Task: evidence/PLAN.md part 2. There are **no hardware `mem:` numbers yet** (the log line landed
in step 0, commit `mem: step 0's report`); this plan is derived from the code and
`evidence/run-1213-latest.log`, and says at the end what the first `mem:` log must show before
the sizes below are trusted.

Goal: fewer hitches (load stalls 100+ ms; 4-6 per run; decode/PNG bursts) at stable 30 fps.
RAM only removes first-use spikes; steady-state frame time is GPU/CPU bound and is not this
lever's problem. Another agent owns model/HD-texture **decode** ahead (worktree
khdays-port-decode): nothing here touches decoding.

## What the log says is expensive (evidence/run-1213-latest.log)

The `file_cache <mode>:` lines time every file's loads per 300-frame window (rom.cpp's
read_region sums: loads, bytes, ms in the window that just ran). What they show:

| window | file | loads | bytes | ms | note |
|---|---|---|---|---|---|
| boot/title (log line 1141) | `snd/sound_data.sdat` | 18,217 (16,313 the game's thread) | 1.6 MB | **17,631.9** | one window; the game's thread scans the sound bank's index in tiny reads, each one an SD seek |
| boot/title | `db/db.p2` | 84 | 25 KB | 5.6 | |
| boot/title | `ttl/ttl.p2` | 244 | 265 KB | 0.1 | |
| boot/title | `text/font_eu_10all.nftr` | 149 | 151 KB | 0.1 | |
| later windows | `snd/sound_data.sdat` | 289-3,219 | 0.3-1.0 MB | 0.1-1.4 | kept-range hits: 0.4 us a load |
| later windows | `ev/EV_*.p2`, `UI/cm/cm.p2` | 200-800 each | 0.3-1.6 MB | <1 each | warm |

- The boot/title window alone loses **17.6 s** of game-thread time to `sound_data.sdat` cold
  reads (0.97 ms a load: a seek each). This is the "load stalls 100+ ms" run's biggest single
  cost. After warm-up the same loads are nearly free -- the cache is not the problem, the
  **cold phase** is: nothing is in RAM when the game starts asking.
- `hitch:` lines (45 of them, 33-72 ms into the game's frame): dense at boot/title (game frames
  1-1000, in the sdat storm), then recurring in play (~4-6 hitches per run).
- `phases:` lines show single **HD decode bursts** of 15-28 ms and capture bursts; the decodes
  are the other agent's area.
- With `file_cache` warm, play-time load windows cost ~5 ms total -- during play the file byte
  cache already works. The RAM wins are at **first use**: boot, scene entry, menu/screen first
  open.

## What the code already keeps in RAM, and its gaps

1. **file_cache** (`runtime/core/file_cache.c`, `file_cache_mb`, default 64 MB): file bytes
   kept LRU, a big file (`sound_data.sdat`) kept as the ranges its loads read. Warm it works;
   it is filled **on demand**, so the first pass of every load still pays the SD.
2. **Whole-file preload** (`rom.cpp` `start_preload`/`preload_files`): reads **every** extracted
   game file into RAM on a background thread, but only if their total is <= 768 MB
   (`kPreloadLimit`). Finding: this gate is **all-or-nothing** -- when the data set is bigger
   (a modded install), *nothing* is preloaded, **including the HD fonts'
   `khdays::hd_fonts::preload` and the Menu Overhaul's `khdays_camp_preload`, which sit behind
   the same early return** (rom.cpp:599-602). The camp pictures' first open costs 1.4 s of
   decode on the window's thread when they are not preloaded (the code's own comment).
3. **Game memory window** (`memory_switch.c`): ~1 GiB flat (or `lean_memory`). Not a candidate;
   it is the game itself.
4. **GPU pools** (`present_deko3d.cpp`) and HD texture replacements: on the GPU side; the
   `mem:` line names the pools.

## Candidates, ranked by (frames lost) / (MB needed)

1. **`sound_data.sdat`'s hot ranges, in RAM before the game starts** (sound banks / the SDAT
   index). Frames lost: the boot/title storm's 17.6 s plus every scene's first bank scan
   (the later windows still show 289-3,219 loads each). MB needed: the reads' distinct bytes
   are only ~1.6 MB per window (the bank index/header area); a preload of the file's first
   8-16 MB covers the index with margin, or the whole file when it fits in `ram_preload_mb`.
   Cost/benefit: by far the best. **Implement (Part 3, lever #1).**
2. **The small hot set that the 768 MB gate throws away**: HD fonts (`text/font_eu_*.nftr`
   and `hd_fonts::preload`'s decoded PNGs), `ttl/ttl.p2`, `db/db.p2` + `db_en.p2`, the
   save-screen `UI/cm/*` archives. Frames lost: the boot window's ~6 ms of loads plus the
   first text-box/menu/save-screen opens (a font's first use decodes its PNG on the game's
   thread; the camp pictures cost 1.4 s). MB needed: well under 10 MB. **Implement (Part 3,
   lever #2): run the fonts/camp preloads and prime these files' bytes even when the whole
   data set is over the 768 MB limit**, under `ram_preload_mb`.
3. **Mod layout PNG atlases (the overhaul's HUD/menus/save screens) kept decoded**: first-use
   libpng decode bursts on the window's thread. The camp subset is already covered by
   `khdays_camp_preload`; the rest (HUD atlases) needs decode to stay out of the frame --
   bordering the decode-ahead agent's area and the `room_preload` lever's PNG work. Ranked
   below 1-2: the bursts are smaller than the sdat storm and the fix is more cross-lever.
   Defer until the `mem:` numbers show the atlases matter.
4. **Theater music** (`music_stream.c`): streamed chunk by chunk by design; keeping whole
   tracks would be tens of MB for a burst that overlaps the music thread. Keep on demand.

## Sizes and the stall each causes (today's evidence)

| asset | size to keep | stall it removes | source |
|---|---|---|---|
| sdat hot ranges (head 8-16 MB or whole file within cap) | 8-16 MB | 17.6 s at boot/title (0.97 ms x 18,217 loads), hundreds of loads per later window | `file_cache:` line 1142 and later windows |
| fonts + HD font PNGs | ~1-2 MB | a text box's first-use PNG decode on the game's thread | rom.cpp's `preload_files` comment |
| `ttl/ttl.p2`, `db/db.p2`, `db_en.p2`, `UI/cm/*` | ~2 MB | the boot window's 5.6 ms + first menu/save open | `file_cache:` lines 1143-1147 |
| camp pictures (decoded) | ~10 MB | 1.4 s first open of the camp menu | rom.cpp's `khdays_camp_preload` comment |

## Part 3's shape (the top two, one lever)

`ram_preload = off|on|ab`, `ram_preload_mb` (hard cap; when the cap is reached the rest falls
back to on-demand reads, today's path):
- **on**: before play, on the background preload thread, (1) read `sound_data.sdat`'s head (or
  whole file within the cap) and (2) the small hot set above, into the file cache's kept bytes
  (`khdays_file_cache_read` fills it; preloaded bytes are exactly the on-demand bytes by
  construction, host-tested). The HD-font and camp preloads run even when the data set is over
  768 MB.
- **ab**: the primed bytes answered in one 300-frame window and the loads read on demand in the
  next (`++lever_turn` gate, the label of the window that JUST RAN in the log).
- **off**: byte-for-byte today (nothing primed, the 768 MB gate untouched).

## What the first `mem:` log must show (before the sizes above are trusted)

From the boot line and the 5-minute lines of a real run:

1. **process total/used/free** -- how much RAM the preload may actually take. If free at boot
   is under ~100 MB in applet mode, `ram_preload_mb`'s default must shrink (and the port
   should stay in application mode: the `applet` field of the line says which).
2. **applet type** -- applet mode means a few hundred MB total and changes every size here.
3. **physical limit** -- the kernel's own cap; it should agree with process total.
4. **heap arena vs the named consumers** -- whether the flat window's ~1 GiB is really the
   dominant block (arena minus window minus pools = the mods/textures/sound working set the
   named counters do not see yet).
5. **file_cache used/cap** -- whether 64 MB is holding (if used sits at the cap and misses
   persist, `file_cache_mb` should grow instead of adding preload).
6. **gpu pools** -- the GPU side's fixed cost, to subtract from what the CPU side may use.

Once a hardware log is on record, revise the sizes in the table above with its numbers before
turning `ram_preload` on by default.
