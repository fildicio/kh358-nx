# Prompt for the next agent — execute the SwitchGL migration

You are continuing work on **khdays-port** (`/Users/filippo/Desktop/khdays-port`), a native
Switch port of Kingdom Hearts 358/2 Days. Your job is to execute the **SwitchGL migration**:
replace the per-pixel 2D compute emulation with native raster rendering through a GL-on-deko3d
wrapper. Read these first, in this order:

1. `docs/SWITCHGL_MIGRATION.md` — the full plan. This is your spec; follow its steps and gates.
2. `HANDOFF.md`, the section **"1 Dec (the L2-quads campaign): an honest failure ledger"** — what
   went wrong before, and the discipline you must not repeat.
3. `docs/ai-tasks/L2-quads-campaign.md` — the failed band-mechanism campaign (context for why
   this migration exists).

## The situation you inherit

- The 2D is emulated **per-output-pixel in a compute shader** (`port/shaders/compose2d.hlsl`'s
  `kd_pixel`, shared CPU/GPU in `port/gfx/compose.h`). At 3x/4x upscaling this is the measured
  heavy-field bottleneck. The once-a-DS-dot optimization is disabled by construction
  (`KD_PLACE_USED()` fires on every HD tile sample, `compose.h:238,253,991`; a `pre`-buffer dump
  on 2026-12-01 showed every dot PRE_EACH).
- The 3D is **already native** (`port/host/switch/native3d_deko3d.c` draws the DS's 3D with the
  GPU's triangle rasterizer). **Do not touch the 3D** — it is out of the critical path.
- Two prior attempts to optimize the 2D emulation (the band mechanism, the span-raster3d rework)
  **failed on hardware and were reverted**. The tree is currently clean (both reverted to
  last-committed). The game boots and plays correctly with the current compute-emulation; it is
  just slow in the heavy field.

## Your task

Execute the steps in `docs/SWITCHGL_MIGRATION.md`, in order, **each gated on an offline
pixel-diff before any hardware session**:

- **Step 0** — vendor a GL-on-deko3d wrapper (on jak's `dkgl` model: host-testable shadow-state +
  Emitter split) into `port/host/switch/gl2d/`, and build the **offline frame-diff harness**:
  load a real captured frame (the existing dump format: desc + memories + HD texels), render it
  BOTH ways on the host (the current CPU emulator `compose_cpu.c`, and the new GL renderer's
  shadow-state logic with no GPU), and diff pixel-for-pixel. Gate 0: the harness reproduces the
  reference out.bmp exactly through the current emulator.
- **Step 1** — BG text layer as a textured quad (map entry -> tile -> texel -> palette in a GLSL
  fragment shader; scroll = UV offset). Gate 1: text-heavy frames match offline.
- **Step 2** — sprites as instanced quads with the DS priority-tie rule. Gate 2: sprite frames
  match offline.
- **Step 3** — elements as quads (generalize fix 4). Gate 3: element-heavy frames match offline.
- **Step 4** — DS effects as render state (windows, master brightness, BLDCNT, mosaic, the
  one-screen split form). Gate 4: effect frames match offline.
- **Step 5** — integrate behind `hd_2d_gl` (default OFF; the compute-emulation stays as the
  fallback). **The FIRST hardware session happens only after gates 0-4 all pass offline.** Boot
  the day-10 save, play the field and menus, confirm the picture is pixel-right and the heavy-field
  2D cost drops toward the <=10 ms budget.
- **Step 6** — default flip after a clean 20+ min hardware session; keep the compute path as the
  documented fallback.

## The wrapper to reuse

Build on **jak's `dkgl`** (`~/Desktop/jak-project-nx/game/graphics/deko3d_renderer/dkgl/`) — a
complete, local, ~7,800-line GL-subset-on-deko3d layer with a **host-testable shadow-state +
Emitter split** (without an emitter, entry points only update the shadow, so the GL logic is
unit-testable on the host with no GPU). Reuse its code where the licence permits; otherwise
re-implement the needed subset against `deko3d.h` 0.5.0. Do NOT use SwitchGLES for the core
wrapper — the local reference (`~/.local/share/deko3d-ref/github/switchgles/`) holds only the
deko3d backend slice, not the GL/EGL frontend; fetch its full upstream only if you need GL
features dkgl lacks. jak's verdict, which you adopt: extend the wrapper, don't rewrite native
renderers.

## Hard rules (the lessons of the failed attempts — follow them exactly)

1. **No hardware session without a passing offline gate.** This is the single most important
   rule. The band and span attempts broke on hardware because correctness was never verified
   offline first. Every step gates on an offline pixel-diff before any deploy.
2. **One layer type at a time, one lever, a clean revert point at every step.** Never couple two
   changes. The 3D is explicitly out of scope.
3. **Keep the current compute-emulation as the reference and the fallback** until the native path
   is proven pixel-faithful on every layer type. Do not delete the working renderer.
4. **Measure the bottleneck before optimizing it.** The per-pixel 2D compose is the measured
   cost; do not optimize anything else (the previous 0c change optimized the wrong stage and gave
   zero speedup).
5. **Verify every deko3d symbol against `deko3d.h` 0.5.0** before using it
   (`/Users/filippo/.local/share/deko3d-ref/include/deko3d.h`). Do not write deko3d calls from
   memory. The wrapper's host-testable shadow/Emitter split is what lets you test the GL logic
   without a GPU — use it.
6. **Build with `scripts/build-switch.sh`** (Docker `devkitpro/devkita64`); it must print
   `tls-check: PASS`. Deploy to the SD at `/Volumes/SWITCH SD` with the backup convention
   (`cp khdays.nro khdays.nro.bak-<tag>` first, then `cp` + `cmp` + `md5`). Record the
   `compose2d.comp, N bytes` discriminator in the boot log to prove which shader is running.

## How to work

- Start with **Step 0** and do not skip ahead. The offline diff harness is the foundation
  everything else is judged by; get it reproducing the reference exactly before writing any GL
  renderer code.
- When you capture frames for the offline comparison, use the existing dump tooling
  (`dump_frame` in `compose2d_deko3d.c`, the `b2-*.py` decoders in `scripts/`). The card's
  `logs/` may mix stale and fresh dumps — check file mtimes.
- Keep a short running log of what passed each gate, in `docs/SWITCHGL_MIGRATION.md` (append a
  "Progress" section) so the next session can resume.
- If a gate fails, stop and fix the correctness bug offline before moving on. Do not deploy a
  failing step "to see what happens" — that is exactly how the previous attempts wasted hardware
  sessions.

Begin with Step 0: vendor the wrapper skeleton and stand up the offline frame-diff harness, and
report when Gate 0 passes (the harness reproduces the reference frame exactly through the current
emulator).
