# Nintendo Switch Port Plan — khdays-port on libnx + deko3d (AI-assisted)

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

1. **Native deko3d — the game itself (primary track, done first):**
   - Phase 2's present already draws the fully composed DS screens as real
     deko3d textured quads (both screens, every frame, no shortcuts).
   - Port `compose2d.hlsl` / `onescreen.hlsl` semantics to GLSL → `dksh`
     fragment passes (deko3d 0.5.0 has no compute queues — express the 2D
     compose as a full-screen fragment pass; the frame-description model in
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
