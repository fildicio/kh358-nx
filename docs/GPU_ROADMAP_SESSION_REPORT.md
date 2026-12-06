# GPU-perf roadmap — session work report (Kingdom Hearts: Days Switch port)

Working copy: `/Users/filippo/Desktop/khdays-port-gpu`, branch **`wip-gpu-3d`**.
The original `/Users/filippo/Desktop/khdays-port` is untouched. Nothing here is deployed to the SD
unless explicitly marked. Every code change is behind a `settings.ini` flag and each job is its own
commit so it can be reviewed and reverted in isolation.

Concept: *"optimise the bottleneck, not the biggest number"* — the largest phase is not always what
limits the frame rate. Everything below was measured on hardware before any claim.

---

## 1. The measured baseline (the A/B number GPU skinning had to beat)

From a clean hardware run (`KHDAYS_PROFILE`, `session_log = on`):

| Phase | Cost | Share |
|---|---|---|
| `skin` (skinning) | **2.19 ms avg per skinned model** (1.19–4.13, 111 samples) | ~106–116 ms CPU/sec = **22–25 % of active CPU** |
| model pose | 1.41 ms | |
| cloth | 0.41 ms | |
| GPU whole-frame | 6–15 ms | headroom at 30 fps / 33 ms |
| game thread | runs ~450 ms/sec (waits ~550 ms at the 30 fps cap) | steady |

2–3 skinned models on screen ⇒ `skin` runs 2–3× per frame. This is what GPU skinning would remove.

## 2. The bottleneck pivot — what actually limits 60 FPS

The brief's core lesson, confirmed from the logs: **skinning is the biggest game-thread phase, but the
game thread is not what limits 60 FPS.** The window/GPU path is.

| Thread | Behaviour (measured) |
|---|---|
| Game thread (skinning lives here) | **steady** — longest frame ~16 ms, ~419 ms/sec running. No scene-driven spikes. |
| window/GPU | **spikes with scene complexity** — compose 2 ms (light) → 11–24 ms (busy fights), worst 35–1082 ms. The 39 hitches (31–81 ms) line up with these, not the game thread. |

### The GPU budget for 60 FPS (16.7 ms) — from `hd: the GPU's own timeline`

| Scene load | 2D (compose2d) | 3D (native) | picture (one-screen) | 2D∩3D overlap | **Total span** |
|---|---|---|---|---|---|
| Light | 6.9 | 6.0 | 3.1 | 0.7 | **15.8 ms** |
| Light-med | 8.8 | 8.0 | 5.5 | 1.3 | **21.5 ms** |
| Busy | 9.6 | 11.4 | 9.6 | 1.4 | **29.8 ms** |
| Busy | 11.9 | 10.9 | 9.8 | 2.0 | **31.1 ms** |
| **Busy** | 10.5 | 12.6 | 9.6 | 2.1 | **31.3 ms** |

**Verdict:** in a busy fight the GPU span is **28–31 ms** — a 30 FPS envelope, not 60. Even the reduced
"3D + picture" is ~19–22 ms (over 16.7 ms). The only 60 Hz path is the Vita recipe: full frame at 30 FPS
+ a **3D-only** redraw (9.5–12.6 ms) at the intermediate refresh. **Biggest single lever = the one-screen
"picture" pass at a flat ~9.6 ms** (more than half the 60 FPS budget by itself).

> Premise correction (verify before doing): the one-screen pass **already had** a GPU-time log
> (`hd: the GPU's own time for the picture`) *and* `hd: the GPU's own timeline`. No instrumentation was added.

## 3. GPU skinning kernel (parked on the reviewer's call)

- `port/shaders/skin.comp.hlsl` (commit **`c7fa7273`**): a faithful HLSL translation of `skin_vertices`
  (models.cpp) — skin→project→clip→light per vertex, up to 4 blended bone matrices, column-major `Mat`
  indexing. **Verified offline:** glslang clean + `spirv-val` PASS (valid Vulkan 1.1 SPIR-V).
- Self-review caught a real divergence: `khdays_g3d_light` clamps only the *upper* bound; fixed
  `clamp(...,0,31)` → `min(...,31)` for an exact reference match.
- **Parked** after the reviewer's pivot: GPU skinning is the biggest game-thread phase but not the
  bottleneck (see §2). The kernel stays on `wip-gpu-3d` as a reviewed starting point. Its data layer
  must move to raw `ByteAddressBuffer` before any wiring (std430 can't express the nested arrays).

---

## 4. The extra jobs (5–8)

Each behind a `settings.ini` flag, its own commit, all build gates PASS (tls / dksh / bindings), **not
deployed**. Jobs 5 and 8 are small testable wins; 6 and 7 are the "measure, then build" **spike** for
frame interpolation.

### Job 5 — `reuse2d`: reuse an unchanged 2D picture ✅ (commit `257ee07a`)
- **Finding:** the reuse already existed — `engine_same()` (compose2d_deko3d.c) already skips an engine's
  compose when its inputs (descriptors, VRAM/OAM/palette dirty state, HD buffer) match the last frame.
- **Added:** the `reuse2d` flag + the every-300 **`reuse2d: N of M frames reused`** log.
- `reuse2d = on` (default): unchanged behaviour, a matching engine's image is reused, its compose skipped.
- `reuse2d = off`: the *"if in doubt, compose"* mode — a matching image is composed again (a stale HUD is
  worse than a slow frame).
- **Number to look for on hardware:** `reuse2d: N of M frames reused` in `present.log`. `off` should show
  `0 of M`.
- *Concept:* a default-OFF flag here would have disabled existing reuse (a perf regression); the default
  was chosen ON (per the user) to preserve behaviour, with OFF as the safe "always compose" A/B.

### Job 6 — the Vita's in-between-frame pairing ✅ (commit `1dd246e3`, read-only)
- Wrote a comparison table into `HANDOFF.md`. **KH-DAYS-VITA** pairs 3D vertices *model-by-model* — same
  model **type** + same **texture coordinates**, the **nearest** candidate (not draw order, not a model ID);
  particles skipped; scrolling textures (water/sky) interpolated in position; blend fraction from the
  hardware VBlank counter (~98 % vertices paired).
- **Ours** (`g3d_interp.c`): a newer model *drawing* matches the nearest older drawing of the same model
  (within `FAR`); polygons match by `same_key` (texture+palette+attr); texcoords take the newer's; and we
  already **snap, not blend**, on `camera_cut` (rot > 14° or move > 1) / `logic_cut` (game cut, screen
  switch, backwards time).
- *Concept:* the pairing key must identify "the same thing across frames" robustly; a wrong match blends
  unrelated geometry, so on ambiguity you **snap**.

### Job 7 — `frame_interp`: keep two 3D frames + pairable % ✅ (commit `32dbb735`, data only)
- The window thread (`onescreen_switch.c`) keeps the **previous and current `list3d`** snapshots and pairs
  them with `g3d_interp`'s rule (step 6's), logging **`interp: X% pairable`**. Nothing new is drawn — the
  blended list is discarded and only `matched / polygons` is read. This measures whether interpolation is
  possible *before* building it.
- `frame_interp = on`: logs `interp: X% pairable (M of N polygons over 300 pairs)` every 300 pairs.
  `off` (default): no snapshots, no overhead.
- **Number to look for on hardware:** `interp: X% pairable` — a high X means the Vita-style 60 FPS recipe
  is viable here.
- *Reuse:* `g3d_interp.c` was already compiled into the Switch build (`libkhdays-gfx.a`); no CMake change.

### Job 8 — `present60`: present every VBlank ✅ (commit `8299f07f`)
- **Goal:** make the present path re-present the **last finished picture** every VBlank (~0.25 ms GPU per
  present), proving the swapchain + pacing work at 60 with **no visual change**. Check pacing with the
  existing `present:` log line.
- **Where it lands:** the window thread already "presents each newest frame at the display's refresh"
  (window_switch.c), and the HD-video path already re-presents a kept picture when no new one is due
  (`khdays_present_movie(NULL, …)`). `present60` extends that "re-present the kept picture" pattern to the
  game picture on the intermediate VBlank.
- **Number to look for on hardware:** the `present:` pacing log (frames, fence/acquire/build ms) — presents
  should reach the display's 60 Hz refresh with stable pacing and unchanged visuals.
- *Status:* **done** (`8299f07f`) — the kept picture is captured in `present_deko3d.cpp` and re-shown by `khdays_present_again()`; `window_switch.c`'s idle branch calls it on each VBlank (`present60 = on`). Frame doubling proves 60 pacing before real interpolation is built.

---

## 5. Rules honoured
- One change per commit, clean revert points. **Not deployed**, **no game-thread changes**, **no clock /
  dynamic-resolution changes**, **no game-data commits**.
- Every change behind a `settings.ini` flag (reuse2d default ON to avoid regressing existing reuse;
  frame_interp and present60 default OFF).
- All builds pass `tls-check` / `dksh-check` / `bindings-check` (each build reported PASS: tls 301,
  dksh 63, bindings 7).
- No perf/correctness claim without a measurement; premises verified against the code before acting
  (e.g. the one-screen GPU log already existed; `engine_same` reuse already existed).

## 6. Where to review
- Repo `/Users/filippo/Desktop/khdays-port-gpu`, branch **`wip-gpu-3d`**, base `bc232778`.
- Commits (oldest→newest): `2de907bf` (skin_vertices extract) → `6b0fe894` (HANDOFF) → `afb71baa`
  (baseline logs) → `c7fa7273` (GPU skinning kernel) → **`257ee07a`** (reuse2d) → **`1dd246e3`**
  (HANDOFF, job 6) → **`32dbb735`** (frame_interp) → **`e8b2d903`** (this report) → **`8299f07f`**
  (present60).
- Highest-value review: `skin.comp.hlsl` vs `skin_vertices` (models.cpp 457–517) — is the translation
  faithful? And job 5's `engine_same` gating (default path must stay byte-identical).

## 7. What's next
1. Hardware A/B the flags: `reuse2d` on/off (`reuse2d: N of M`), `frame_interp` (`interp: X% pairable`),
   `present60` (`present:` pacing at 60).
2. Only after the spike numbers come back: decide whether to build the Vita-style 60 FPS interpolation
   (jobs 6+7 answer "is it possible"; job 8 proves the pacing), and revisit GPU skinning's
   ByteAddressBuffer data layer.

## Job 4 — cheaper picture pass: the backdrop lever (2026-12-06, measured then reverted)

The one-screen picture pass, `hd: the GPU's own time for the picture`, measured on hardware:

| scene (plain tiles) | before | after the backdrop-lazy lever (e803bf4d) |
|---|---|---|
| busy (~52% plain) | 9.2–10.1 ms | 9.6–10.0 ms |
| 75% plain | 6.1–6.9 ms | 6.1 ms |
| 100% plain | 3.2–6.6 ms | 3.2 ms |

**No measurable gain on the busy scene (~0.1 ms, within noise).** The backdrop's 4-tap filter was cheap
all along. The cost scales almost purely with the % of complex (shape-heavy) tiles (3.2 ms at 100% plain →
9.7 ms at 52% plain): it is **ko_pixel's per-texel shape walk** on the complex tiles.

**Verdict (reviewer-accepted):** the backdrop lever is reverted (no gain → no extra code). The shape walk is
the real cost; Job 5 sidesteps it with the 2D-overlay decomposition instead of making the picture faster.
