# Project memory for AI agents (khdays-port-switch)

Read `HANDOFF.md` next: it holds the current plan, todo list and hardware test notes.

## What this repo is
- A Nintendo Switch build (libnx + deko3d) of Yokimitsuro's `khdays-port`. All credit for the
  game port goes to Yokimitsuro and upstream contributors; this fork owns only
  `port/host/switch/`, `port/switch/`, `scripts/*switch*` and the docs `HANDOFF.md`/`PORTING_PLAN.md`.
- `README.md` is this fork's own Switch README (`merge=ours` in `.gitattributes`); upstream's is linked, not copied.
- Remotes: `origin` = fildicio/khdays-port-switch, `upstream` = Yokimitsuro/khdays-port
  (follow its `development` branch), `dexedrne` = an iOS fork, for reference only.

## Copyright: never publish game material
- Never commit or push ROMs, `data/`, extracted files, saves, built `.nro`, mods (HD music,
  voices, models, videos, maps), official art/covers (`port/switch/resources/`) or anything a
  user supplied. They stay local and gitignored.
- `scripts/check-no-game-data.sh` checks this; `scripts/install-git-hooks.sh` installs it as the
  pre-push hook. Never bypass it (`--no-verify`).

## Build, check, deploy
- Build: `scripts/build-switch.sh` (Docker `devkitpro/devkita64`). It must print
  `tls-check: PASS` and `Built .../khdays.nro`.
- The Switch build lists every source explicitly in `port/switch/CMakeLists.txt`: when upstream
  adds files to `port/CMakeLists.txt`, add them there too.
- Generated game sources live in `build/port/gen-nx` and are only made when missing: after an
  upstream merge that touches `port/tools/prepare.py`, delete that folder and rebuild.
  `prepare.py` needs pycparser 3+.
- PC-only host functions (`port/host/app/window.c`) need Switch versions in
  `port/host/switch/window_switch.c`; Windows APIs are shimmed in `port/host/switch/include/windows.h`.
- Deploy (always replace `khdays.nro` itself, never a side NRO): SD card at `/Volumes/SWITCH SD`, game folder `switch/khdays/`. Rotate `present.log`,
  keep the previous NRO as a backup, copy the NRO, `cmp`, `sync`, then
  `scripts/stage-switch-mods.py --sd "/Volumes/SWITCH SD"`.

## Runtime facts
- The game always runs in application mode (title takeover, ~3.2 GB RAM), never applet/Album
  mode; budget memory against that.
- Today the CPU compose draws the frame (~13-27 FPS in the field). Phase 3 = GPU path on deko3d:
  the SPIR-V in `port/host/render/generated/*_cs.h` -> spirv-cross -> GLSL -> `uam`.
- Replaced models, textures and rooms (HD PACK, Twilight Town, KH2 models) only draw on the GPU
  path: do not stage world/model mods before Phase 3. Sound mods work now.
- Sound mods: `mods/<Mod>/sounds/{seq,strm,wave,seqarc}/...` as wav/flac/ogg; FLAC loops via
  `LOOPSTART`/`LOOPLENGTH` tags.

## Working with Filippo
- He is a junior developer: short answers, explain the why in one line and name the concept.

## GPU compute shaders on the Switch (Phase 3)
- `scripts/gen-switch-compute.py` turns the PC's SPIR-V (`port/host/render/generated/*_cs.h`) into
  `port/switch/shaders/<name>.comp.glsl` (committed; rerun after upstream shader changes).
- It runs `scripts/spirv-exact-idiv.py` first: uam's integer division is a float estimate and can be off by one.
  Hand-written GLSL for uam must divide only by powers of two (use shifts).
- `port/host/switch/raster3d_deko3d.c` drives raster3d + finish3d; `settings.ini` `gpu3d = on|off`.
- `port/host/switch/native3d_deko3d.c` ports `gpu_native3d.c` (hardware triangles, then `native3d_pack.comp`) ahead of raster3d, which finishes the rest (`resume`); `settings.ini` `native3d = on|off`. Its `to_clip` y matches the PC (`-2/H`, `+1`): the other sign drew the 3D upside down.
- GPU timestamps (`dkCmdBufReportCounter`, 614.4 MHz ticks) log each pass's own GPU time (`gpu3d: the GPU's own time`, `gpu2d: the GPU's own time`). compose2d (~12-17 ms) is the GPU's biggest cost; routing its `desc` reads through a uniform buffer broke the 2D, so it was reverted.
- The one-screen frame is pipelined (`onescreen_switch.c`): a package's 2D goes to the GPU, the last picture's CPU pass
  and present run meanwhile, then the package's 3D and 2D wait; its pass stays pending until the next package (or the
  window's 100 ms idle flush). The pass must read no package (the game refills it): only the window's own buffers.
- `port/host/switch/compose2d_deko3d.c` runs compose2d for both engines asynchronously (submit, CPU draws 3D, wait); its queue's scratch size is read from the .dksh; `settings.ini` `gpu2d = on|off`.
- `port/host/switch/hd_deko3d.c` holds the HD replacement textures in one GPU buffer (gpu_hd.c layout) shared by raster3d and compose2d; `khdays_hd_nx_sync(p)` runs once per frame while the GPU is idle. `settings.ini` `hd_graphics = on|off` sets `KHDAYS_HOST_HD_GRAPHICS` only when gpu3d works, because the CPU 3D skips mod models.
- The Switch has no SDL GPU, so `port/host/switch/sequence_switch.c` runs `kh2_sequence.hlsl` on the CPU into the KH2 HUD UI images (call before `khdays_hd_nx_sync`); raster3d_deko3d binds `sequence3d_images` at SSBO 5. Skipping these shows raw atlas junk.
- Switch `settings.ini` also has `fast_clocks` (clkrst: CPU 1785/GPU 768/EMC 1600 MHz, restored at exit) and `session_log` (khdays_log to sdmc:/switch/khdays/logs/session-*.log; needed to see models:/mods: messages). compose2d hides elements whose image is not in the HD buffer (`khdays_hd_nx_holds`), else the shader reads other pictures.
- Switch speed: the game steps once per finished frame, so game-thread cost = slow motion. `khdays_display_vblank`
  (display.c) throttles full captures on the Switch: HUD-only or 2D-only changes while 3D is live are owed to the
  next 3D frame (at most every 8 VBlanks). `KHDAYS_PROFILE` (on with `session_log`) logs `wait:`/`phases:` lines.
