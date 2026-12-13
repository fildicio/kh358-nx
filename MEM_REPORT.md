# MEM_REPORT: the RAM report, plan and preload lever

Task: evidence/PLAN.md, parts 1-3. Goal: fewer load stalls and decode hitches at stable 30 fps.
RAM only removes first-use spikes; steady-state frame time is not this lever's problem. The
model/HD-texture decode-ahead work (worktree khdays-port-decode) is another agent's: nothing
here touches decoding.

## What was done (3 commits)

1. **Step 0, logging only** (`mem: step 0's report ...`): `mem:` lines at boot and every 5
   minutes from `port/host/switch/memory_switch.c` (`khdays_mem_report` / `khdays_mem_tick`,
   tick called per frame in `onescreen_switch.c`). Nothing about play changes; runs whatever
   settings.ini says.
2. **The plan** (`ram-plan: ...`): `docs/ai-tasks/ram-plan.md` -- what the evidence log costs
   (`snd/sound_data.sdat`: 18,217 loads, 17.6 s of SD seeks in the boot/title window alone),
   what the code already keeps (file_cache; the all-or-nothing 768 MB whole-file preload that
   swallows the font/camp preloads), the ranked candidates and what the first `mem:` log must
   show before the sizes are trusted.
3. **The lever** (`ram_preload: the primer ...` + `ram_preload: the wiring ...`): a primer over
   the file cache (`port/runtime/core/ram_preload.c/.h`) that keeps the hot loads' bytes before
   the game asks -- `snd/sound_data.sdat`'s first 16 MB (the bank index's reads), the five
   `text/font_eu_*.nftr` fonts and `ttl/ttl.p2`, `db/db.p2` whole -- under a hard cap
   (`ram_preload_mb`), and the HD fonts' and camp pictures' preloads now run even when the data
   set is over the whole-file preload's 768 MB gate (the big/modded installs that need this
   most were the ones losing everything). Priming runs on the existing preload thread: no frame
   cost. The served bytes are the on-demand bytes by construction (the cache reads through the
   same stream), so the lever changes where a load's bytes come from, never which bytes.

## How to read it on hardware

Boot line and one line every 5 minutes, e.g. `mem: boot: ...`:

| line | what it says | what to check |
|---|---|---|
| `applet` | 0 = Application (full memory), 2 = LibraryApplet (applet mode) | must be 0; applet mode is a few hundred MB and changes every size |
| `process memory` | `svcGetInfo(InfoType_TotalMemorySize/UsedMemorySize)` on the process: total limit, taken, free | free at boot is the headroom the preload may use |
| `physical limit` | the process's ResourceLimit for `LimitableResource_Memory` (the plan's "physical memory budget"; libnx has no `..._PhysicalMemory`, `Memory` is it), privileged SVCs 0x30/0x31 asked only when `envIsSyscallHinted` says the loader grants them | should agree with process total; `n/a` is fine (the line says why) |
| `newlib heap` | `mallinfo()`: arena / allocated / free of the C heap (int bytes shown unsigned; wraps at 2 GiB) | arena minus window minus pools = the unnamed working set (HD textures, sound, mods) |
| `consumers` | game window (`WINDOW_SIZE`, flat or lean-mapped), file_cache used/cap, bytes read off the SD, deko3d pools | file_cache sitting at its cap with misses = grow `file_cache_mb`, not more preload |

Also in the log: `ram_preload: N bytes of the hot loads kept before the game asked (cap M MB)`
from the preload thread, and in `ram_preload = ab` one `ram_preload: the kept bytes on/off in
the window that just ran` line per 300 frames (the label is the window that JUST ran -- the
line prints after the turn flips).

## What to compare (expected gain)

The per-file costs to read are the `file_cache <mode>:` lines (each 300-frame window's loads,
bytes and ms). The win is the boot/title window's `snd/sound_data.sdat` line: **18,217 loads
costing 17,631.9 ms (17.6 s) in the window that just ran** (evidence/run-1213-latest.log line
1142), all cold first-reads of the bank index -- with the head primed those loads are answered
from RAM (the same file's warm windows already show 0.1-1.4 ms for the same reads). The
`hitch:` lines (45 per run, 33-72 ms into the game's frame, densest at boot) should thin out
with the storm gone. Boot-to-title time is the headline number: measure it with and without
`ram_preload = on` (or read the ab pairs, which compare the same run's windows).

## Tests (host only, no Switch build)

- `tools/tests/ram_preload_test.sh` -- **plain PASS**: every primed read is the straight read
  bit for bit (200 random offset/size loads, past the file's end included); a load inside the
  primed head answers without touching the source; a load past the head falls back on demand
  with the same bytes; the hard cap holds. **Sabotage FAIL** (`-DRAM_PRELOAD_SABOTAGE`: bytes
  primed under a name no load asks for, budget thrown away): 3 FAILs, exit 1, caught.
- `tools/tests/ram_preload_ab_check.sh` -- **PASS**: `ram_preload == 2` is inside the
  `++lever_turn` gate in `compose2d_deko3d.c` (the AB lesson), the ab line's label inverts to
  the window that just ran (the GHOST lesson's log rule), settings.ini's `ram_preload = ab`
  parses, and the new source is in the Switch build's list.
- `tools/tests/file_cache_test.sh` / `file_cache_ab_check.sh` -- still **PASS** / sabotage
  **FAIL** (the serve gate change left the cache's own behaviour untouched).
- New source listed for the Switch build (the rule the last agent got wrong), grep-proofed:
  `grep -n ram_preload.c port/switch/CMakeLists.txt port/CMakeLists.txt` ->
  `../runtime/core/ram_preload.c` and `runtime/core/ram_preload.c` both listed (the ab check
  re-proves this every run).
- `port/runtime/core/rom.cpp` syntax-checked with the tree's own shims (`-include
  khdays_gcc_cxx.h -I port/host/switch/include`); the Switch host files need libnx/deko3d
  (the architect's Docker build): their edits are pattern-mirrored from the file_cache lever.

## Risks

- The primer's kept bytes live in the file_cache budget: `ram_preload_mb` (default 32) must
  stay at or under `file_cache_mb` (default 64), as the settings.ini help says. Over the cap
  the primer stops and loads read on demand -- never more memory, never wrong bytes.
- Priming runs on the preload thread with its own FILE per file (never the shared reader the
  game thread uses); only the cache's own lock is shared. The cache key is the same one
  `read_cached` serves (`game_paths[id]`), so a primed load hits.
- With `ram_preload = on` and `file_cache = off`, loads route through the kept bytes (the
  primer's bytes are useless unless the serve gate consults them); the bytes are identical
  either way. With `ram_preload = off` the gate is exactly `khdays_switch_file_cache_on()`:
  byte-for-byte today.
- When the whole data set fits in 768 MB, the existing whole-file preload answers above the
  cache and this lever changes nothing there (by design: nothing to fix, nothing to double).
- The two resource-limit SVCs are privileged; they are asked only under `envIsSyscallHinted`
  and the line prints `n/a` instead of faulting when they are not the loader's.

## To turn on (settings.ini on the SD)

```
ram_preload = on
ram_preload_mb = 32
```

`ram_preload = ab` for the 300-frame on/off comparison (each window's mode in the log's
`ram_preload:` line); `off` (the default) is byte-for-byte today.
