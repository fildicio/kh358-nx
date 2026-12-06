# Nintendo Switch Port Plan — khdays-port on libnx + deko3d (AI-assisted)

> **Next agent: read `HANDOFF.md` first** (loop, pitfalls, current state, next steps).

**Status (2026-11-19): Phases 0–2 are built.** `scripts/build-switch.sh` produces
`build-switch/khdays.nro` (19 MB) from the whole game — 24,411 sources, every portable
file compiled unchanged behind the shims of `port/host/switch/include`, every
Windows-only file replaced by its counterpart in `port/host/switch/`. The remaining
hardware gates (boots on a console, 60 Hz present, audio, stylus) are Phase 2's
on-hardware pass; the native GPU compose is Phase 3.

**Goal:** build a native Switch homebrew `.nro` of Yokimitsuro's Kingdom Hearts
358/2 Days PC recompilation, targeting **60 FPS at stock clocks** — 720p
handheld / 1080p docked — mirroring the conventions of
[fildicio/jak-project-nx](https://github.com/fildicio/jak-project-nx)
(toolchain file, build/package scripts, docs style).

**Companion facts (verified 2026-11-19):**

| Item | Finding |
|---|---|
| Build (upstream) | `port/build.py` → MSVC x64 + Ninja; `port/tools/prepare.py` (pure Python, 6 kloc) generates `build/port/gen-x64` from `external/khdays-decomp` |
| Entry point | `main()` in `port/runtime/core/start.c`; includes `<windows.h>` **unconditionally** (needs a guard) |
| Windowing | SDL3 (static FetchContent, release-3.4.12) |
| Rendering | **Not D3D11** — SDL_GPU with HLSL compute shaders compiled to DXIL/SPIRV/MSL (`port/host/render/gfx_render.c`, `generated/*_cs.h`), presented through SDL_Renderer (`gpu_present.c`); CPU reference path `port/gfx/compose_cpu.c` |
| Frame | two DS screens, 256×192 each (`KHDAYS_FRAME_W/H`, `runtime/display/frame_package.h`) |
| Audio | software mixer (`port/sound`) → `SDL_OpenAudioDeviceStream` (`host/app/sound_output.c`), S16 stereo |
| Threads | cooperative contexts on ONE host thread: `host/app/context_win.c` + `context_x64.asm` (stack switching, fiber-like) |
| Memory | DS address space in a host window, 64 KB at a time (`runtime/core/window.h`, `memory.c`) — Windows `VirtualAlloc` based |
| Windows-only files | `context_win.c`, `context_x64.asm`, `files_win.c`, `instance_win.c`, `update_install_win.c`, `net_win.c`, `https_win.c`, `movie_hd_win.c` |
| Toolchain | Docker image `devkitpro/devkita64:latest` on this Mac: devkitA64 GCC 15.2.0, libnx, 94 portlibs (SDL2, freetype, libarchive, libconfig, EGL/GLESv2, …) |

**Architecture seam (why this is portable):** the port already splits the
"frame description" (`port/gfx/describe.c`) from its compositors: a CPU
reference (`compose_cpu.c`) and a GPU path (`gfx_render.c` + compute shaders).
The Switch port plugs into the same seam: **CPU compose first, deko3d
present; native GPU compose second.** jak-project-nx proved the same shape
(SDL3 code → Switch build → deko3d migration) works.

---

## Phase 0 — Build system on Switch (no gameplay yet)

1. **`cmake/toolchains/Switch.cmake`** (copy the pattern from
   `jak-project-nx/cmake/toolchains/Switch.cmake`): devkitA64 gcc, libnx
   `switch.specs`, `-DDEVKITPRO`, portlibs prefix, `.nro` production via
   `elf2nro`.
2. **`scripts/build-switch.sh`**: run inside
   `docker run -v repo:/work devkitpro/devkita64`; steps:
   - `python3 port/tools/prepare.py --out build/port/gen-nx`
     (the tool is pure Python; audit its MSVC-only rewrites — the "patches
     MSVC cannot take" — for `_MSC_VER` guards; aarch64/GCC differences:
     unsigned-char default, no `_beg/endthreadex`, no SEH).
   - CMake with the Switch toolchain → target `khdays_nro` producing
     `build-switch/khdays.nro`.
3. **`scripts/package-switch.sh`**: stage `khdays.nro` + `khdays-forwarder`
   layout at `sdmc:/switch/khdays/` (jak-project-nx layout).
4. Gate: the NRO builds and links with the *Windows* files excluded.

## Phase 1 — Platform layer (libnx replaces `*_win.c`)

All new files under `port/host/switch/` (mirroring jak-project-nx's
`game/switch/`):

| Replaces | Switch file | Notes |
|---|---|---|
| `context_win.c` + `context_x64.asm` | `context_switch.c` + `context_aarch64.S` | cooperative stack switch on one thread: save/restore x19–x30, sp (+ 16-byte alignment); aarch64 has no unwind-driven stack bounds to swap — simpler than x64 |
| `window.c` (SDL3 window) | `present_switch.c` | no windowing system: deko3d swapchain, 720p handheld / 1080p docked, detect via `appletGetOperationMode` |
| `files_win.c` | `files_switch.c` | `sdmc:` prefix, no `CreateFile`; ROM from `sdmc:/` (path from a settings file), saves to `sdmc:/switch/khdays/save/` |
| `instance_win.c` | stub | single-instance mutex → no-op |
| `update_install_win.c`, `net_win.c`, `https_win.c` | stubs | disable updater + netplay on Switch (upstream netplay is Windows-only anyway) |
| `movie_hd_win.c` | `movie_hd_switch.c` | decode via libav (portlibs has ffmpeg) or defer movies |
| memory window (`runtime/core/memory.c`) | `memory_switch.c` | one flat 64 MB heap mapping for the whole DS window instead of 64 KB `VirtualAlloc` pages (Switch has no partial COMMIT; the DS space is ~8 MB + overlays, so a flat reservation is fine) |
| time/clock (`hal`/`clock`) | `clock_switch.c` | `svcGetSystemTick` (19.2 MHz ticks ≙ DS 33.5 MHz virtual timers) |

Also: guard `<windows.h>` in `start.c` (`#ifdef _WIN32`), and add a Switch
entry (`khdays_context_trampoline` renamed accordingly) that calls the same
boot as `main()`.

## Phase 2 — Render: CPU compose → deko3d present (first playable)

- Use `port/gfx/compose_cpu.c` to produce both screens' RGBA8 (the path the
  port already uses for `KHDAYS_GFX=reference`).
- `present_switch.c` (deko3d, following the verified patterns in
  `~/.local/share/deko3d-ref/`):
  - one code memblock, one CPU-writable data memblock ring
    (`DK_MEMBLOCK_ALIGNMENT` rounding), one RGBA8 image per screen
    (`dkImageLayout*` for size/alignment),
  - upload both 256×192 textures per frame (`dkCmdBufCopyBufferToImage`),
    barrier `DkInvalidateFlags_Image`, sample bilinear, upscale to the
    swapchain (top screen above bottom, or side-by-side config like
    `onescreen.c`),
  - frame loop: `dkQueueAcquireImage` → submit → `dkQueuePresentImage`.
- Input: libnx `hid` directly (or SDL2 GameController as a shim — jak-project-nx
  routes SDL3→SDL2 through `game/switch/sdl3_compat.h`; here input is the only
  SDL3 surface in the hot loop after present is replaced). Touch on the bottom
  screen for the stylus.
- Audio: the mixer's output goes through a thin `audren` sink
  (`SDL_OpenAudioDeviceStream` equivalent, S16 stereo @ `KHDAYS_SOUND_RATE`) —
  or devkitPro SDL2 audio, which already wraps audren.
- **Gate: game boots on hardware, both screens visible at 60 Hz, audio plays,
  stylus/buttons work. Perf budget: CPU compose of two 256×192 screens per
  frame must stay under ~8 ms (it is the same work the PC reference path does
  in <1 ms on x64; Tegra A57 is ~1/6 of that — expected ~2–4 ms).**

## Phase 3 — Hybrid rendering: DKGL for the port's overlays, native deko3d for the core

Upstream's PC renderer is **SDL3 SDL_GPU with HLSL compute shaders** (not
D3D11, as is often assumed — `port/host/render/gfx_render.c` compiles the
same HLSL to DXIL/SPIRV/MSL per backend). The Switch port replaces that whole
backend with a two-track native stack, with **no stubbed draw calls**: every
path that draws on the PC has a real Switch counterpart.

**Staged delivery (each milestone runs on its own; `window_switch.c`'s
`wants`/`widen`/`KHDAYS_HOST_ONE_SCREEN` flip on only when the composer that
draws them exists — until then the CPU-composed two-screen picture keeps
working):**

- **M1 — one screen, widescreen** (`onescreen.c` compiled in behind the
  SDL3 shims; `raster3d.hlsl`'s DS rules as a deko3d vertex+fragment
  rasterizer — *corrected 2026-11-25: deko3d has compute (`DkQueueFlags_Compute`, `dkCmdBufDispatchCompute`, `uam` compiles compute GLSL), so the HLSL compute shaders port 1:1 as GLSL compute*; `onescreen.hlsl`'s assembly as
  textured quads + fragment rules; 2D from the CPU-composed screens at 1x,
  upscaled). Flip `khdays_host_frame_wants` to
  `KHDAYS_WANT_2D|3D|COMPOSITION|SITUATION`, `widen` to the list's width,
  `khdays_host_graphics_flags` gains `KHDAYS_HOST_ONE_SCREEN` (its fallback
  pages can wait: with the flag off the game keeps drawing them DS-style).
  *(2026-11-23: the first half is in the NRO — `onescreen.c` +
  `onescreen_images.c` compile and link behind the shims, with the camp's
  and shop's own screens stubbed "none of it" in `host_stubs.c`. Nothing
  calls them yet, so the port presents exactly as before. The route that
  the code itself lays out: the window thread software-rasterizes the 3D at
  342 columns (`gpu3d.h`'s per-thread wide targets), composes the 2D from
  the package (`compose_cpu.c`, already thread-local), decides the picture
  (`khdays_onescreen_prepare`), and assembles it with `gfx/onescreen.h`'s
  `KO_STEPS` — the same C the shader includes, run on the CPU as
  `tests/onescreen_test.c` runs it; M2 moves the 3D onto the GPU.)*
  *(2026-11-23, later — the save fix is proven on hardware, and the
  cutscene is not: the first New Game run says the erased 32-byte chip was
  formatted anew and grew back through seven whole writes to the full
  41,144 bytes, but scene 11 (`ov012_opening`, MobiClip) came up black and
  silent, ~4 s of card reads into it (`4028 ms without a wait`, the DS's
  own 4,875 ms stretch — the Switch answers the 0x200-byte card reads at
  DS speed, not the PC's), and skipping it left the field load
  unfinishing. Every stage of the movie's pipeline is shared code the PC
  walks play, so the next NRO carries a window-thread heartbeat
  (`window_switch.c` → `khdays_beat_line` in `events.c`, every 5 s into
  `present.log`): the scene, the alarm timer's timer-1 IRQs (the movie's
  frame alarm — its pace carries the picture *and* the kind-3 sound), the
  movie frames decoded and blitted (`video.c`'s counters, counted even on
  the `movies = ds` track), and the card's reads all told (`rom.cpp`'s
  counters — a load that hangs has them standing still). A stream's open
  says itself (`video_mod.c`). The PC walks' story-walk evidence says what
  to expect there: alarms and movie flips both advance; whatever of the
  four stands still on the Switch names the stage to fix. The build note:
  `build-switch` is configured inside the Docker image at the repository's
  own path — a host CMake against it poisons the cache (`/opt/devkitpro`
  exists only in the image); `scripts/build-switch.sh` is the only way in.)*
  *(2026-11-23, later still — the heartbeat's answer: the movie is not the
  problem. The day-255 run's beat lines show the whole opening cutscene played
  (stream `/mv/802.mods` opened, 587 frames decoded and 578 blitted, 597 alarm
  IRQs pacing them), the day card came up, and the game then died inside
  scene 2's field load: every count the game's thread feeds frozen — card
  reads, alarms, its own `game:` lines — while the window and sound threads
  carried on, a wait nothing wakes, not a slow load. The cutscene's silence is
  the whole game's: audout cycles buffers from boot yet nothing is heard, so
  the NRO now tries every device the service lists, sets the opened out's
  volume (`audoutSetAudioOutVolume`, 6.0.0+) and says which one it opened,
  and the sound health line gains the mix's peak — `peak 0` while the game
  plays is the mix itself silent, a peak unheard is the route or volume. For
  the field's hang the heartbeat grew a second line (`khdays_beat_threads`,
  `events.c`): the controller's pending scene id, the last overlay
  `FS_StartOverlay` began, the last engine load `origin` named, and the SDK's
  thread list — each thread's state and the pc/lr its saved register image
  stopped at, which the decompilation's symbols turn into the name of the
  wait to fix. md5 db63912b69245151fc7d3b3dea7f573c.)*
  *(2026-11-23, night — the beat2 run answered both questions. The audio
  one first: the mix is NOT silent — `peak 23168` while the cutscene plays —
  and `audout: 1 listed, opened 'DeviceOut' at 48000 Hz, volume 1.00`, so
  the failure was in how the port used the service, read straight from
  libnx's own source: `audoutInitialize` itself opens a default session and
  binds the buffer-released event to IT, and the port's second
  `audoutOpenAudioOut` by name replaced the session the appends went to
  while the event stayed with the first, whose queue is never touched;
  `audoutAppendAudioOutBuffer` passes the struct's ADDRESS as the buffer
  id, so the port's stack-made struct gave all eight in-flight buffers one
  id that died at return; and Start fired before the first buffer was
  queued. All three fixed in `switch_sys.c`: the default session is the one
  kept (its negotiated rate/channels/format now in the log line — watch
  the channels), the descriptors are eight persistent structs, and
  `audoutStartAudioOut` waits until the lead is queued. The health line
  gains the service's own view — `played` (`GetAudioOutPlayedSampleCount`),
  `held` and `fails`: a played count that advances with a peak unheard
  leaves only the route or the system volume; one that stands still names
  the session (audren is the fallback then). For the hang: beat2's thread
  list showed every game thread parked — card `CARDi_TaskThread`, loader
  `FileLoader_ThreadMain`, `StrmThread`, `JobQueue_WorkerLoop`, idle — all
  idle, no work asked, `pending 0`; and a discovery: the pc column has
  only ever shown each thread's ENTRY (every value matches the symbols'
  entry addresses; `OS_SaveContext` writes no pc — `sdk_thread.c`), so the
  stuck main thread's wait was never in it. The park is now recorded where
  it happens: `OS_LoadContext` notes the return addresses above it — the
  SDK's wait function and its own caller — per thread slot
  (`khdays_thread_parked`, `threads.c`), and beat2 prints them as offsets
  from `khdays_thread_park_anchor`; the whole Switch build keeps frame
  pointers for the chain. Decoding them offline is
  `scripts/decode-park.sh`: OS_LoadContext's ELF address plus the offset,
  named in `khdays.elf`'s symbols.)*
  *(2026-11-24, small hours — the park's second run says the builtins were
  the flaw: GCC folds `__builtin_return_address(N>0)` to zero on this
  target (the built capture stored nulls, every heartbeat `park -`), and
  both ways into `OS_LoadContext` are tail calls anyway, so the frame it
  owns already holds the wait's own return address. The capture now walks
  `x29` by hand (`threads.c`), one frame up the SDK's wait function, two
  its caller, verified in the built ELF's disassembly. The audio went the
  same way: the mix had its peak, the service its `played` count and zero
  fails, and still nothing was heard — the one contract the port broke was
  `AudioOutBuffer`'s, `buffer_size` named the raw 960-byte span instead of
  the 0x1000-aligned page it must (`switch_sys.c`), and `data_size` carries
  the span now with the page's tail zeroed. A one-shot test asks the rest
  of the route: `sdmc:/switch/khdays/audtest` plays a second of pure 440 Hz
  before the game ever mixes and deletes itself, so the next boot's
  speakers name the one at fault. And M1's second half is in the NRO:
  `onescreen_switch.c` (the window thread's stage) composes both screens
  from the package's records on the CPU (`compose_cpu.c`, the code the
  PC's GPU runs), rasterizes engine A's 3D in software at the widened 342
  columns (`gpu3d.c`), runs the one-screen pass's own steps
  (`gfx/onescreen.h`'s KO_STEPS, the C the PC's compute shader includes)
  into one widescreen picture, and `present_deko3d.cpp` draws it as a
  single quad fitted to the display (720p handheld, 1080p docked — the
  swapchain takes whichever the console gives). The wants are the PC's
  one-screen set with `KHDAYS_HOST_ONE_SCREEN` on; `sdmc:/switch/khdays/
  twoscreens` puts the old two-screen present back without a rebuild. The
  known gaps of the CPU route, marked in the file: over-2D polygons
  composed as the rest of the 3D, screen-blend capture frames from their
  records, and the timing line `one:` on the SD names the pacing pass's
  numbers (the plan's gate: compose ≤ ~8 ms; over that the mailbox shows
  every other frame, 30 FPS graceful).)*
- **M2 — HD 3D**: the same pipelines at 2–3x targets (1026x576+), the
  shrink pass (`shrink.hlsl`) for the window's size, smooth scaling.
- **M3 — HD 2D**: `compose2d.hlsl` as a deko3d pass at scale — sharp HUD,
  menus, text, HD fonts from the frame package's records (`desc2d`,
  `mem2d`, elements).
- **M4 — the PC setup's long tail**: the host-drawn pages (newgame's
  language pages, charselect), the Moogle Shop's screens composed apart, HD
  videos + subtitles, HD texture mods (`gpu_hd`), FXAA, smooth-60 pacing
  (`khdays_present_smooth`).
- **M1's known widescreen pitfalls — the game hands the window a 4:3
  picture in four places once the 3D widens past the DS's 256 columns
  (342 at 16:9). Three are fixed in the Android fork's beta10–12
  (`sonofskywalker3/khdays-358-android` commits `02a67c8`, `05c8e53`,
  `fccede18`); the fourth is open there. None can show on the Switch today
  (`window_switch.c` keeps `widen` at 1.0 and the two-screen picture whole
  and centred in `picture_rects`), so they are M1's to carry over — as
  rules, not patches: the commits sit on the fork's kept-copy machinery
  (`KHDAYS_KEPT_VBLANKS`, capture banks, the 150 ms wait), which is in
  neither this 0.1.5 base nor upstream's development branch:
  - a room change's wipe quad covers only the DS's 256 columns — the black
    beside it in the wide frame is the window's to draw, clamped to the
    screen (`02a67c8`, `gpu_present.c`'s `draw_wipe`; the 0.1.5
    `draw_wipe` at line 751 is the pre-fix shape);
  - at a change of scene engine A drops to the lower screen and the upper
    keeps a still of its last picture: kept only 4 VBlanks, the DS's 4:3
    capture then showed between black bars — a whole 8 VBlanks are kept
    (`05c8e53`), and a camera-blend capture is taken once a package or the
    blend steps ahead of the game;
  - that still ends by the clock (150 ms), not by a capture arriving, and is
    kept only if it was of a whole screen (`fccede18`);
  - still open there, a test target here: a cut right after a crossfade can
    show the DS's small 4:3 picture on the widened screen for a few frames
    — check the M1 path's crossfade cuts before calling it done.

1. **Native deko3d — the game itself (primary track, done first):**
   - Phase 2's present already draws the fully composed DS screens as real
     deko3d textured quads (both screens, every frame, no shortcuts).
   - Port `compose2d.hlsl` / `onescreen.hlsl` semantics to GLSL → `dksh`
     fragment passes (*corrected 2026-11-25:* deko3d has compute — port each HLSL compute
     shader 1:1 to GLSL compute via `uam`, no fragment-pass rewrite needed; the frame-description model in
     `port/gfx/elements.h` is resolution-independent and small).
   - Then `gpu_raster3d.c` (engine A's 3D) as a native deko3d rasterizer
     (vertex format from `port/gfx/g3d_interp.h`).
2. **DKGL (Mesa GLES2 over deko3d, devkitPro portlibs `EGL/GLESv2`) — the
   port's own overlay UI (secondary track):** the settings menu / mod screens
   written against an SDL_Renderer-style 2D API are served by DKGL's GL
   wrapper (scissor, blend, texture streaming) rather than hand-writing a
   second deko3d pipeline. DKGL is *additive*: nothing in the frame path
   depends on it, and the build works without it (its absence is detected at
   boot, not per draw call).
3. Known stock-deko3d-0.5.0 bugs to avoid: separate alpha blend factor
   ignored (keep dst factors equal for color/alpha); `dkCmdBufClear` leaks
   control memory (clear via a fullscreen quad, or a patched deko3d build —
   see `switchwaker-hd PATCHES.md` in the local reference);
   `dkQueueSignalFence` does not submit — always follow with `dkQueueFlush`.

## Performance targets (measured gates, not aspirations)

| Mode | Resolution | Target | Gate |
|---|---|---|---|
| Handheld | 1280×720 | 60 FPS | CPU compose ≤ ~8 ms/frame on A57 @1.02 GHz (upstream's reference path is <1 ms on x64; A57 ≈ 1/6 → expected 2–4 ms), present ≤ 1 ms |
| Docked | 1920×1080 | 60 FPS | same compose cost (it is DS-resolution work), upscale is free (GPU) |
| Both | audio | 0 dropouts | audren sink keeps ≥ 30 ms lead, dry runs reported once a second |

Frame pacing: the DS game runs its own 60 Hz VBlank clock (`clock.c`); the
present thread runs at the display's vsync and shows the newest finished
frame (upstream's mailbox already guarantees no tearing and no blocking).
If a frame overruns, the port falls back gracefully to showing every other
frame (30 FPS) rather than queuing.

## Assets on the Switch — `sdmc:/` layout and the missing-asset check

The port ships no game data; everything is read from the SD card at runtime
(`scripts/package-switch.sh` stages exactly this tree):

```
sdmc:/switch/khdays/
    khdays.nro                (the port itself)
    data/                     (the player's extracted game data, as on the PC)
    mods/                     (optional)
    saves/                    (created on first save)
    settings/                 (created on first run)
```

- `take_working_folder()`'s PC logic (own-folder fallback) maps to
  `sdmc:/switch/khdays/` — `SDL_GetBasePath` shim returns `"rom:/"` for the
  NRO's RomFS and the port's working folder is fixed at the package path.
- **Missing-asset check at boot** (the seam `khdays_host_tell_no_data`
  already defines): if `data/extracted` is absent or the ROM/extracted files
  fail validation, the port refuses to boot and tells the player *which*
  path it searched and *what* was wrong, drawn on-screen (a deko3d notice
  screen, not just stderr — a TV has no console). The registered EU ROM is
  never bundled, never committed, never downloaded by any script.

## Phase 4 — Polish & ship

- Docked/handheld resolution switch on `appletGetOperationMode` change;
  60 FPS perf pass (frame pacing with vsync; drop to 30 gracefully).
- **HD cutscenes — `movie_hd_switch.c`** (todo; `movie_hd_stub.c` refuses
  every open today, so the DS's MobiClip movies play). The HD collection's
  videos are 142 files `hdNNN.mp4` (~6 GB) in `data/cutscenes/cinematics/`,
  as on the PC (`sdmc:/switch/khdays/data/cutscenes/cinematics/` on the
  card): H.264 High 1280x720 30 fps (~4.6 Mbit/s) with AAC-LC stereo 48 kHz.
  Implement `movie_hd.h` the way `movie_hd_win.c` does (shared
  `runtime/movies/movie_hd.c` unchanged): decode with FFmpeg — first NVDEC
  through an nvtegra-enabled FFmpeg (as NXMP uses), software
  `switch-ffmpeg` from devkitPro portlibs as the fallback (720p30 fits in
  three A57 cores, tight) — upload frames as a deko3d texture (YUV→RGB in
  the shader) and feed the audio to `sound_output_switch.c` at the movies'
  gain (`khdays_hd_set_gain`).
- `README.md`: Switch section (build with the Docker image, package, no
  copyrighted assets shipped — the ROM stays on `sdmc:/:` and is never
  bundled or committed).
- Conventional Commits, push to `git@github.com:fildicio/khdays-port.git`.

---

## Repo hygiene (applies throughout)

- The registered EU ROM
  (`4262 - Kingdom Hearts - 358-2 Days (Europe).nds`) is **never** committed;
  on Switch it is read from `sdmc:/` at a user-chosen path.
- Upstream `port/build.py` (Windows) must keep working: every Switch file is
  *added* behind `KHDAYS_SWITCH` / toolchain guards, never an unconditional
  edit.
- Build/test loop lives in Docker (`devkitpro/devkita64:latest`); no host
  toolchain is installed.
