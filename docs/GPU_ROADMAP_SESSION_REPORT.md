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

---

## GPU Roadmap Session — Steps 1–5 + frame-gen groundwork (2026-07-07)

For the 5-step frame-gen plan on `wip-gpu-3d` (LSFG is our implementation — job 5). Everything below
is behind settings.ini flags **off by default**; nothing raises clocks.

### 1. `ko_pixel` shape walk cut — `shape_cache` flag (off by default)

The walk is per-texel and re-read: every one of a tile's 64 texels re-walks the tile's shapes, each
field a `shapes` buffer round trip — `KO_SHAPE(i, w) = shapes.Load((shape_at(i) * KO_WORDS + w) * 4)`
≈ 100+ loads per texel, all cached away inside one 8×8 tile. Cut: the tile's shapes' 20 words are read
**once per tile** into `groupshared uint shape_words[1280]` (64 shapes max × KO_WORDS) before the
barrier; `KO_SHAPE` reads the cached word. Bit-identical by construction: the cache stores the same
words the load would return (guarded by `shape_cached`; past TILE_SHAPES or flag off, the walk reads
the buffer exactly as before — same values, same order). All 64 threads reach the barrier (the fill is
before the out-of-bounds early return — a divergent barrier once hung this GPU).

Diff (`port/shaders/onescreen.hlsl`; GLSL regenerated via `port/tools/build_shaders.py` →
`scripts/gen-switch-compute.py`, dxc 1.9.2609.5 — the version recorded in the generated headers,
now runnable from this repo via `~/tools/dxc/shim-gpu/dxc`; `onescreen_lean.comp.glsl` hand-patched
with the same Params slot):

```diff
-#define KO_SHAPE(i, w) shapes.Load((shape_at(i) * KO_WORDS + (w)) * 4u)
+#define KO_SHAPE(i, w) ((i) < shape_cached ? shape_words[(i) * KO_WORDS + (w)] \
+                                          : shapes.Load((shape_at(i) * KO_WORDS + (w)) * 4u))
 groupshared uint tile_shapes[TILE_SHAPES]; ...
+groupshared uint shape_words[TILE_SHAPES * 20u];
+static uint shape_cached;
 ...
     } else { all_shapes = true; all_pieces = true; }
+    shape_cached = shape_cache != 0u ? min(all_shapes ? shape_count : tile_shape_count, TILE_SHAPES) : 0u;
+    if (t < shape_cached) {
+        const uint base = shape_at(t) * KO_WORDS;
+        [unroll] for (uint w = 0u; w < KO_WORDS; ++w)
+            shape_words[t * KO_WORDS + w] = shapes.Load((base + w) * 4u);
+    }
+    GroupMemoryBarrierWithGroupSync();
     if (id.x >= width || id.y >= height) return;
```

Params gains `shape_cache` (word-aligned in HLSL, C struct and the hand-written lean GLSL):
settings.ini `shape_cache = off|on` (`switch_sys.h`, `profile_switch.c`, `onescreen_switch.c` feeds it).

**Before/after picture GPU time: to be measured on device** (measured, not calculated — per your rule).
`khdays_onescreen_nx_idle` already logs "picture pass (300)" runs; a/b on `shape_cache` gives the cut's
number. Bit-identity: both settings in one boot and the picture buffers compare equal (the cull's
`picture differs` check); by construction the read values are identical.

### 2. Per-frame GPU time by reuse2d group — measurement code in, numbers from device

`hd_timeline` (onescreen_switch.c) now tallies each frame's gpu2d + gpu3d + picture into two groups —
**the composes ran** vs **reuse2d skipped a wanted compose** (`khdays_compose2d_nx_reused()`, new getter
on the existing `reuse2d_last`) — and every 300 frames logs median + p95 + mean per pass and the sum:

```
gpu frame (the composes ran, N of 300): gpu2d med .. p95 .., gpu3d med .. p95 .., picture med .. p95 .., sum med .. p95 ..
gpu frame (reuse2d skipped a compose, N of 300): ...
```

The table you asked for fills from that log on one normal-scene run (the form below; "sum" = the frame's
real GPU work; reuse2d-off runs force-compose every frame so the skippers' 2D row is 0/0):

| group | gpu2d med / p95 | gpu3d med / p95 | picture med / p95 | sum med / p95 | n |
|---|---|---|---|---|---|
| composes ran | (from log) | | | | |
| reuse2d skipped | (log: 2D 0.00) | | | | |

### 3. GPU clocks: gow's ~10 ms scaled to ours (nothing raised)

From gow-collection-nx's own logs: generation **~9.5–10 ms at GPU 460.8 MHz** handheld — their `apm
0x92220008` "official handheld profile, no overclock"; docked profile 768 MHz. Ours: `switch_sys.c`
keeps GPU at 384 MHz handheld (fast_clocks; never raised past), 768 docked (CPU 1785, mem 1600).

Scaling the 10 ms by clock ratio (a planning number — flow is ALU+bandwidth mixed, so step 2's
measurement is the truth):

| | GPU clock | gow's gen time | scaled to ours |
|---|---|---|---|
| handheld | 384 MHz | ~10 ms @ 460.8 | **~11.5–12 ms** |
| docked | 768 MHz | ~10 ms @ 460.8 | **~5.8–6 ms** |

Docked it fits a 60 fps half-slot (generation on the alternate half); handheld it does not fit 30 fps
alongside a ~10 ms picture + the game — hence the pause rule below. (Their resolution 1271×720; ours
720p similar, so no resolution correction.)

### 4. Keeping the HUD sharp

Generate **from the 3D/world image only, then draw the HUD on top of the generated frame**:

1. The real frame's 3D/world is the LSFG input (history image — no HUD in it).
2. Present `outputFor(realFrame, 0)` (or the generated frame) as usual.
3. After the generation dispatches (same command buffer, fenced before display), draw the HUD (seq_gpu's
   picture/overlay stage) **over the presented image at real-frame cadence** (30 Hz), not interpolated.
   The HUD's screen positions come from the world-space anchors of that real frame — the same projection
   LSFG's motion vectors are consistent with.

Why sharp: interpolation smears fast-moving small glyphs (the worst case for flow — thin high-contrast
edges); drawing them at real cadence keeps them pixel-exact. Interpolation artifacts (haloing on
overlap/occlusion) live in world content, where they read as motion and are masked.

**Cost**: one extra full-screen HUD pass per generated frame (~0.5–1 ms GPU at 720p with seq_gpu's
batched quads; +1 fence: the HUD pass must wait the generation it overlays) and 1 frame of HUD lag
(already traded by frame-gen); minor: HUD pixels bypass the flow so its occlusion must not cover HUD —
draw order settles it. If the HUD's own CPU part (seq_split) is the bottleneck, this pass reuses
seq_gpu's existing overlay path — no new pipeline.

### 5. "Pause generation when over budget" — exact rule

Model (matches how the log already works): each real frame costs `G` ms of GPU; generation costs `F`
ms (measured per frame by the FrameGen stamps, like gow's "geracao (gpu)"). Budget: **33.3 ms of GPU
work per real frame at 30 fps** (60 fps halves — a generation half-slot and a game half-slot).

Per real frame, on CPU after the fences (timeline numbers, 614.4 MHz stamps):

```
cost = gpu3d + gpu2d + picture + last_measured_F
```

- **Pause** when `cost > 33.0 ms` for 3 consecutive frames (0.3 s at 30 fps) → generation off for 5 s
  (gow's values).
- **Resume** only when `gpu3d + gpu2d + picture + F_reserve <= 30.0 ms` — `F_reserve` = the p95 of the
  last 300 generation times (not the mean: a flow spike must not be the frame that re-trips the guard).
  Resume needs the condition true 3 consecutive frames (so it can't flap with a single light frame).
- **Never** a mid-frame switch: the flag is sampled at a frame boundary and the generation's frame
  slot is either full (generated frame) or a plain re-present — never a half-updated image.
- **Anti-flicker**: when paused, don't present the last generated frame (stale motion); re-present the
  real frame (present60's repeat) so cadence drops to real 30 fps without tearing artifacts, and keep
  the history image advancing (LSFG `input()` still fed each real frame) so resume doesn't interpolate
  across a time hole — the first frame after resume uses the last real pair, and its `outputFor` is
  presented only if `ready()` (the API's own guarantee: on a failure/first frame it returns the current
  frame — same-image present = plain re-present, no flicker).
- **Why these numbers**: 33.0 catches the budget with 0.3 ms margin for the present copy; 30.0 = 33.3
  minus the p95 delta between the frame's mid-frame estimate and its final measured cost; 3 frames of
  hysteresis both ways makes the on/off period ≥ 5.3 s worst case — visually a mode change, not a
  flicker. gow's reference: pause at ~32 ms observed GPU, resume when game + last generation fits 30 ms.

### Frame-gen prototype progress (this session)

- `third_party/lsfg-deko3d/` **vendored**: GPL-3.0-or-later source, 33 files byte-identical to
  NaGaa95/Cemu-nx `2979481d` ("Bump version to 1.3.4"); `VENDOR.md` (URL, commit, tar SHA, MISSING:none),
  `LICENSE`, `.gitignore` for the runtime outputs. Headers pin GPL copyright; LICENSE/LICENSE-pixelate
  retained as the README requires.
- Runtime vs host-only split identified: the NRO needs `error, image_graph, pe_resources, shader_set,
  sha256, cache_format, cache_store, cache_load, binding, layout, schedule` (all std-only); `spirv_module,
  translate, compile_uam, prepare` are the host-side DLL→cache tools and stay out of the NRO build.
  Runtime entry: `lsfg::backend::load(root, key, request, cache, plan, why)`.
- Cache path will be `sdmc:/switch/khdays/lsfg/Cache/` (not celosia's); cache absent ⇒ log once, run
  without generation. `Lossless.dll`/shaders never committed — same rule as the ROM.
- **Next**: the compat shim (celosia's `lsfg.cpp` FrameGen wrapper on this API) + CMake option
  `KHDAYS_FRAME_GEN` + `frame_gen = off` flag wired to `khdays_present_again`, generation GPU-time
  logging, then the screenshot pair (generated vs real, camera pan). No build config touched yet —
  until the option exists, the default build is untouched.

Deploy remains on your go — the a/b runs (step 1) and the step-2 table are on-device work.

---

## GPU Roadmap Session — shape_cache measured, piece/key caches, frame-gen build gate (2026-07-07, 2)

Hardware measured `shape_cache` (Filippo's runs, same scene): picture med **13.42-14.01 ms off ->
11.76-11.79 ms on** (~1.7-2.2 ms, ~13-15%); gpu3d unchanged. A field-order bug (c217993d) corrupted
Params (`text` before `shape_cache` in the C struct vs the cbuffer); fixed in e9321643 and locked
down in 23a700fc: **every** KhdaysOneScreenNxParams field is a _Static_assert against its cbuffer
word (53 words pinned), so drift fails the build. Picture-identity A/B on hardware still pending.

**piece_cache + key_cache** (18bb2eae, both off by default, same bit-identical fill/fallback pattern):
the piece walk's per-piece index+rect loads (5 loads x 128 pieces x 64 texels of the same words) and
the per-tap colour keys (KO_KEY_AT, new optional spelling in the shared onescreen.h) are now read
once per tile. What remains per-texel is genuinely per-texel (source taps) or measured not to be the
cost (the backdrop's 4-tap filter: job 4, e80d3300). Measure each with the gpu-frame tally, one flag
at a time.

**Frame-gen groundwork** (CMake gate): KHDAYS_FRAME_GEN (OFF) compiles the vendored lsfg-deko3d
runtime subset (libkhdays-lsfg.a; the DLL->cache host tools stay out). ON verified to build+link,
OFF verified unchanged. Note to self: build-switch.sh re-execs in docker without env forwarding --
flags must be passed with -e (the first ON run silently stayed OFF; CMakeCache.txt is the truth).
Next: the FrameGen wrapper, the frame_gen settings flag (off), khdays_present_again wiring,
generation-time tally + screenshot pair.
