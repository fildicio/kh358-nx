# Handoff — Switch port (next agent, start here)

Read this first, then `PORTING_PLAN.md` (phases, targets, conventions).

## Loop

1. Build: `scripts/build-switch.sh` (Docker `devkitpro/devkita64`, Release `-O3`).
   It must print `tls-check: PASS`; a FAIL means the composer will crash at boot.
2. Deploy (SD mounted at `/Volumes/SWITCH SD`):
   ```sh
   cd "/Volumes/SWITCH SD/switch/khdays/"
   mv present.log present.log.prevN   # next free N (prev13 is taken)
   cp <repo>/build-switch/khdays.nro . && cmp khdays.nro <repo>/build-switch/khdays.nro && sync
   ```
3. The user plays on hardware and brings the SD back. Evidence to read:
   - `sdmc:/switch/khdays/present.log` (frame times every 300 frames, thread pins/priorities, sound "dropped")
   - crash reports: `/Volumes/SWITCH SD/atmosphere/crash_reports/`
   - screenshots: `/Volumes/SWITCH SD/emuMMC/RAW1/Nintendo/Album/<yyyy>/<mm>/<dd>/`
4. Find the root cause from the evidence, fix it, and repeat.

## Rules learned the hard way

- **LP64:** the game's generated C assumed a 32-bit `long`. `scripts/normalize-gen-gcc.py`
  (`normalize_long`) rewrites `long` to `int` in the generated sources. Translator-level fixes go
  there; you can re-run it in place on `build/port/gen-nx/rewritten`. Sources are regenerated only
  if `build/port/gen-nx/sources.cmake` is missing.
- **3D registers:** `port/gpu/gpu3d.c` reads I/O as offsets from 0x04000000. A package's `io3d`
  starts at 0x04000300, so `onescreen_switch.c` builds a 0x400-byte register image (`raster_3d`).
- **Wide screen:** game 3D vertices are shifted by `(columns-256)/2`, and full-screen overlays are
  stretched (`placed_list` in `onescreen_switch.c`, ported from `port/host/render/gpu_raster3d.c`).
  `place_hud`/`place_all` (game-over and menu 3D shapes) are **not ported yet**.
- **Threads:** game on core 0, window on core 1, sound and the compose helper on core 2
  (`khdays_switch_sys_pin`). The sound thread is raised 2 priority steps
  (`khdays_switch_sys_raise`; lower number = higher priority on Horizon) so it isn't starved.
- **gpu3d state is `_Thread_local`:** the game thread (captures in `display.c`) and the window
  thread both rasterize.
- Controls (`window_switch.c` `pad_state`): the PC's KH2 preset by position (A attack/confirm, B jump, as KH 1.5 on Switch;
  R lock-on, ZR/ZL target, right-stick click = DS R, D-pad = command menu, right stick = camera);
  the DS layout, the two-screen present, diagnostics and the camera (rate, inversions, dead zone)
  come from `sdmc:/switch/khdays/settings.ini` (`profile_switch.c`, written with defaults when
  missing; the old flag files `dslayout`/`twoscreens`/`diagnostics` still work and win). No
  settings menu on the Switch beyond that file.
- Never commit game assets or the cover icon (`port/switch/resources/` stays local).
- The user's HD PACK (HD menus/HUD, KH2 models, fonts; built by the installer from their 1.5+2.5 and
  2.8) is in `data/mods/HD PACK` (gitignored). On the card it goes to `sdmc:/switch/khdays/mods/HD PACK`,
  but its pictures and models are only drawn once the Switch has HD 2D / GPU drawing (Phase 3).
- Commit trailer: `Co-authored-by: Copilot <223556219+Copilot@users.noreply.github.com>`

## State at handoff (2026-11-25)

Working on hardware: boot, intro, field, 3D drawing, origin shift, multicore compose.

Shipped in the last build but **not yet verified on hardware**:
- music breaking: sound thread priority raise
- occasional flashes: `gpu3d.c` statics made `_Thread_local`

## Next steps, in order

1. Verify the two fixes above from the next `present.log`: "dropped" should stay about 0, and a
   `priority:` line should show the sound thread raised. If the flashes remain, ask the user when
   they happen; suspects are the switch between one-screen and two-screen pictures
   (`window_switch.c` `one_screen_on`) and the `makes_picture` switching.
2. Confirm the black band on the right is gone and the day number sits in the right place.
3. Restore `sdmc:/.../newgame1_2_0.txt` from `.off` and retest the difficulty-screen subtitle freeze.
4. ~~Port `place_hud`/`place_all` into `onescreen_switch.c`~~ done; verify on hardware.
5. ~~Diagnostics behind a flag~~ done: the hang trap, stall sampler and script/load traces run
   only when diagnostics are on: `diagnostics = on` in `sdmc:/switch/khdays/settings.ini`, or the
   old flag file `sdmc:/switch/khdays/diagnostics` (which wins) (`khdays_switch_sys_diagnostics`).
   `present.log` is always written; never turn it off.
6. **Phase 3, for 60 fps:** move the 3D raster, then the 2D compose and the one-screen pass, onto
   deko3d (see `PORTING_PLAN.md` Phase 3, M1–M4). Today only the present uses the GPU. Current
   frame costs are about 36–77 ms for compose+raster and 5–10 ms for the pass.
7. Later: the HD cutscene player (`movie_hd_switch.c`, Phase 4), HD 2D, optional PS3-asset mods
   (`mods/<Mod>/sounds/strm/X.ogg` already works; the user supplies their own assets).

## Mods to bring to the Switch (all gitignored, in `data/`; on the card under `sdmc:/switch/khdays/mods/`)

- [x] **HD Music** (`data/mods/HD Music`): 37 field/battle tracks, title + ending, system SFX. Names all
  match the game's SDAT. `scripts/stage-switch-mods.py [--sd "/Volumes/SWITCH SD"]` stages it as FLAC
  (747 -> 423 MB, `smpl` loops kept as LOOPSTART/LOOPLENGTH, checked identical with `replace.c`) and
  unpacks the `.7z` to `sounds/wave/SE_SYS_WAVE/`. To do: copy to the card and test on hardware.
- [x] **Walk** (HD PACK `days-mods/walk.txt` + `animations/walk`): staged by the same script as its own mod
  `mods/Walk` (it uses the game's own skeletons, no GPU needed). To do: test on hardware.
- [x] **HD Voices** (`data/mods/HD Voices`, 14 MB: 73 voice archives, Roxas/Xion/Axel/Org/Pete/Sora...) and
  **HD Soundpack V1** (`data/mods/HD Soundpack V1`: footsteps, 2 event sounds): names checked against the
  SDAT, all 239 files decode with `replace.c`; staged as-is. To do: test on hardware.
- [ ] **HD PACK `kh2-prizes`, `menu-overhaul`, fonts**: need models / HD 2D (Phase 3); not staged.
  Its `menu_sounds` are for the PC settings menu only (`settings_sample.cpp`), so not needed on the Switch.
- [ ] **Twilight Town** (`data/mods/Twilight Town`, 404 MB): KH2 Twilight Town maps (tt02-tt37) replacing 13
  of Days's `tt` rooms: `files/mi/wd/wd_tt` (the world rebuilt, new collisions), `graphics/mi/wd/wd_tt#*/mdl`
  (gltf + PNGs, 200 MB), `studio/` (sources, 202 MB, the port ignores it: leave off the card).
  **Do not stage before Phase 3**: the CPU path draws the DS rooms, but `wd_tt`'s KH2 collisions would
  still load (invisible floors/walls). Stage `files/` + `graphics/` once the GPU draws replaced rooms.
- [ ] **HD PACK menus/HUD layouts** (5 languages): need HD 2D / GPU drawing (Phase 3).
- [ ] **HD PACK KH2 models**: Roxas only (outfits/forms, `P_EX110`/`W_EX010` motions), his keyblades
  (`ro_w*`), treasure boxes per world, prizes. Need GPU drawing (Phase 3).
- [ ] **HD cutscenes** (`data/cutscenes/cinematics`, 6 GB): 140 `.mp4` + subtitles + 105 theater
  BGM `.ogg` (`music/`). Need the HD movie player (Phase 4).
  Videos are 131x 720p, 2x 1080p, 7x 912x512 (avg 5.4 Mbps): re-encode H.264 720p ~2.5-3 Mbps (~3 GB);
  MPEG-1/`pl_mpeg` would need ~2x the bitrate, so plan on H.264 (hardware decoder or FFmpeg).
- [ ] Optional: map the 105 theater `bgm_*.ogg` to in-game track names as extra HD music.

## Useful work in upstream and other forks (checked 2026-11-25)

- **Upstream `Yokimitsuro/khdays-port` `development`**: 175 commits past our base (0.1.5). A trial merge has
  only 2 conflicts (`runtime/input/input.c`, `runtime/menus/newgame.c`). Worth taking:
  - KH2 models for the rest of the Organization, bosses and party (#60); KH2 enemies/effects/corridors.
  - Faster 2D compose shader (#46, #67: `compose2d.hlsl` once per DS dot, only the parts one screen reads,
    unchanged screens kept); port the new shader, not the old one, in Phase 3.
  - Input latency + eased turning (#59), auto lock-on (#48), widescreen blink fix (#41), sound fixes.
- **Phase 3 shortcut**: `port/host/render/generated/*_cs.h` already hold SPIR-V (`*_spirv[]`) beside
  DXIL/MSL. SPIR-V -> GLSL with `spirv-cross`, then `uam` -> deko3d, instead of hand-porting the HLSL.
- **`dexedrne/khdays-port` `ios`** (338 commits): iOS port on SDL3 GPU/Metal (the MSL headers), ARM64,
  one-screen portrait layout, touch, pad label checks, perf caps (2D at 5x). Read for ARM/mobile fixes.
- **`sonofskywalker3/khdays-port` `us-rom-support`** (4 commits): US release (YKGE) support.
- **`Disgustor/khdays-port` `feature/add-more-character-replacements`**: replacement models load 3-5x
  faster, cloth savings (Phase 3+).
- **`Kiyuno813/khdays-port` `Map-Workshop`**: studio map-import tool (KH2 maps -> rooms), for world mods.
