# Fix FPS + input lag (Zexion-walking frame)

## Diagnosis (from present.log evidence)
- Normal frames: GPU 3D draws 5.06 ms, whole window frame 4.2 ms, CPU idle ~59%.
  The engine is NOT bound in normal scenes; ~47 presents/sec already.
- The Zexion-walking frame spikes 3D compute to ~178 ms (was 204) at scale 3.
  2223 polys, 1032 tiles, 13.3 polys/tile, heavy overdraw.
- Watchdog (raster3d_deko3d.c:1064) trips at total_ms>100 -> slow_at_n=1 ->
  onescreen_switch.c:1395 forces scale3d 3->1 "until Ns quiet", then climbs back.
  This 3x<->1x FLAPPING is the "slow + ridiculous input lag", not a steady low fps.
- y-reject: no help. x-reject: 204->178 (marginal). Vertex-load halving: deployed,
  helps some but will not reach 16 ms. cover() re-walks every edge per pixel; the
  real fix is a span-based rasterizer (large).

## Tasks (in order) — see also Task 6 (stable 30) below
1. [x] Stop the watchdog flapping: require SUSTAINED slowness (SLOW_TRIP_FRAMES=3
       consecutive frames over 70 ms) instead of a single `total_ms>100` spike.
       The lone 178 ms Zexion frame now rides through at 3x — no 3x<->1x flapping.
2. [x] hd_serial: SD ini had `ab` (alternating every 300 frames = jitter). Set to
       stable `off` (backup: settings.ini.bak-preflapping).
3. [x] (merged into 1) Raise/soften the watchdog trip.
4. [ ] Replay Zexion walk, capture present.log; confirm no 3x<->1x flapping.
5. [REVERTED 2026-12-01] Span-based rasterizer: a thread was one tile's row of at
       most 64 target pixels; each entry's edge walk (cover) ran once per row and
       its covered pixels carried across the row in drawing order over per-pixel
       state in 16 KB of groupshared. Built, deployed (nro cfe4e8b5, kept as
       khdays.nro.span) -- and it REGRESSED ~5x on hardware. Same Zexion-walk
       workload, one present.log, old boots vs span boot:
         old per-pixel build:  raster3d compute 15.3-20.8 ms, GPU 3D 21-38 ms/frame
         span build:          raster3d compute 98.9-120.9 ms, GPU 3D 158-225 ms/frame
       Why (post-mortem): the evening's other fixes (native3d taking the HD polys
       + hd_3d_slim shrinking the DS list) had ALREADY tamed the 178 ms c3 spike
       the span rewrite targeted -- the old boots run the same scene at 15-21 ms.
       And the span shape is latency-starved on the Switch: [numthreads(8,1,1)]
       = a quarter warp, 16.7 KB groupshared caps residency, so each SM holds a
       handful of mostly-idle warps running long serial per-row entry walks with
       nothing to hide texture/memory latency. ROLLED BACK to the per-pixel
       build (nro bab79a71, khdays.nro on SD). Shader + dispatch sites stay in
       the repo (raster3d.hlsl, gpu_raster3d.c, raster3d_deko3d.c) but are NOT
       the deployed path; do not redeploy without a hardware A/B of compute ms.
       If the compute pass ever spikes again, the fix direction is either a
       two-pass span (prep pass writes per-(entry,row) spans to a buffer, then a
       full-occupancy per-pixel pass consumes them) or nothing at all -- the old
       path is already in the 15-21 ms band where the CPU and the 2D are the
       bottleneck, not this compute.

## Task 6 — STABLE 30: the GPU 2D compose is the frame (2026-12-01, user: "I want a fix — 30fps stable")

Where the rolled-back build actually spends the heavy Zexion-walk frame (boot 10 of
the 11-boot present.log, lines 16166-19481 — the CURRENT deployed build, all evening
fixes in). The scene degrades as content grows:

| window (300 fr) | whole frame | GPU 2D | GPU 3D | picture | elements/fr |
|---|---|---|---|---|---|
| light | 16.0 | 4.9 | 2.1 | 5.3 | ~0 |
| early field | 32.7 | 38.9 | 12.0 | 6.5 | 15.4 (layer-above 10.3) |
| mid field | 63.4 | 77.2 | 38.6 | 8.9 | 28.5 (layer-above 17.8) |
| heavy field | 109.0 | **92.7** | 27.3 | 9.5 | 28.5 |

- `gpu2d:` splits it: total 24.8 -> 88.8 ms at Nx, of which the **dots pass is only
  3.9-8.3 ms — the per-HD-pixel "pixels pass" is ~20-80 ms**. PASS_READ composes every
  PRE_EACH dot's pixel with the FULL `kd_pixel_wide` walk (compose2d.hlsl:390/396), and
  in a walking field every dot over the 3D is PRE_EACH (the 3D moves). ~591k threads
  x the whole layer/sprite/element/mask walk = the 92.7 ms.
- Budget for 30 fps: 33.3 ms of GPU a frame, all passes summed. 3D 21-27 + picture 9.5
  are the floor -> **the 2D must land at ~10 ms or below** in the heavy field.
- CPU is NOT the limiter (440-510 ms/s busy, 30 waits/s held; the "sequences 50.6"
  in the window split is fence-wait absorbed while the GPU is behind — seq:'s own timer
  says the pass is 0.00-0.03 ms). c2 wide/cap collect/c3 copy are ms-class, leave them.
- NOT the fix: B2 bands (user-closed: banded = invisible, the band read bug was never
  fixed — HANDOFF 518-546; do not re-propose), and the raster path (15-21 ms, fine).

### The frame budget (heavy field, handheld 3x) — every GPU phase gets a target

Measured (boot 10, 290-frame heavy window): span 102.7 = 2D 92.7 + 3D 27.3 − overlap 26.9
+ picture 9.5. Budget 33.3 (30 fps). Targets: **2D ≤ 10, 3D ≤ 18, picture ≤ 6, with ≥ 4
overlap -> span ~30-33**. CPU is already fine (~50% of one core, 30 VBlanks held) — no
core/thread work pays; no overclocking either (user rule, fast_clocks stays off).

### The path (stages, each: measure -> fix -> hardware A/B; no deploy without the log)

1. **PROBE RUN (no rebuild, ini already set)**: `hd_2d_probe = ab` flips off
   elements / HD tiles / sprites in turn every 300 frames, each turn timed by the
   `gpu2d:` line. Boot, load the day-10 save, replay the Zexion walk 3-4 min so every
   probe turn lands a 300-frame window inside the heavy part, quit, bring the log.
   Expect visible 2D pieces missing in turn while it runs (it is a probe; revert after:
   `hd_2d_probe = off`). This ranks stages 2a-2d.
2. **2D pixels pass: ~80 -> <= ~8 ms (the big one, ~70% of the frame)**
   - 2a. PRE_3D dot verdict: the dots pass (8.3 ms, already running) proves "no 2D
     anywhere in this dot"; PASS_READ pixels of such a dot do read3d + bright + write
     only. The 3D-visible area (most of the 591k threads while walking) stops paying
     the `kd_pixel_wide` walk entirely.
   - 2b. per-cell element coverage masks (24x32, CPU-written from the element rects):
     the element loop (28.5 elements/fr, 17.8 layer-above) skipped outside covered
     cells; also speeds the dots pass.
   - 2c. `hd_2d_bilinear = on` (zero code): 4-tap bilinear instead of 16-tap
     Catmull-Rom on HD tiles, "~4x less 2D sampling, near-identical at 3x" per the ini's
     own comment. A/B for both time and user-visible quality.
   - 2d. if still > 10: cell-local layer stacks — CPU precomputes per cell the short
     list of layers/sprites/elements covering it; the per-pixel walk iterates that list
     instead of the global desc walk. This is the sanctioned "large chunk rewrite" of
     kd_pixel_wide, kept inside the compute pass's shape (full 64-thread groups, no
     groupshared bloat — the span post-mortem's lesson).
3. **3D pass: 27.3 (worst window 38.6) -> <= 18 ms.** First pull the 3D's own split
   (raster3d compute vs native draws vs hud) per window from the log; then by what
   dominates: overdrawn tiles, the wide-target flood, or one effect (the 38.6 window is
   a spike to explain, not a constant). The raster path itself measured 15-21 ms and
   is off limits (span post-mortem).
4. **picture pass: 9.5 -> <= 6 ms.** Audit its internal split (log: "raster compose
   pass ms each") — FSR EASU 768x576->960x720 + HUD quads + present. Options: fold the
   HUD quads into the compose output, cheaper EASU placement, or (user call, softer
   image) present at render res and let the compositor grow.
5. **pipeline + input lag:** once GPU ~ 33, lag = pipeline depth. Try `hd_serial = on`
   (clean 3D-then-2D order, better overlap with a short 2D) and re-measure end-to-end;
   target <= 2 frames perceived (~66 ms). The 10-fps lag the user feels is mostly the
   109 ms frame itself — stage 2 removes it.
6. **hold 30 under everything:** replay the worst field moments (battle, sprite max),
   watchdog silent, 30 sustained; only then re-enable anything sacrificed (quality,
   features) one lever at a time.

### The L1–L3 ladder (2026-12-01, "can it fly architecturally?")

30 fps held, mods on, stock clocks — the plan the user signed off ("do all 3 levels
step by step"):

- **L1 — stage 2 (2D 92.7 → ~10 ms):** dot-granular reuse where reuse is real. 2a
  DONE below; 2b/2c/2d picked by the probe's ranking, not by guess.
- **L2 — quads, not interpretation (2D → ~5 ms):** `hd_2d_quads = on` is the
  existence proof (measured 2D 10.87 ms, frames at cadence). The 17.8 layer-above
  elements convertible via GPU per-fragment alpha; the DS blend/brightness/window
  semantics are the hard 20%. The B2 band concept (pre-composed regions) closed on a
  read-back bug, not on the idea.
- **L3 — the rest of the span: 3D 27.3 → ~18, picture 9.5 → ~6, `hd_serial`
  overlap → span ~30–33 = 30 fps held.**
- **Not promised:** 60 fps in the heavy field (needs a 16.6 ms span; post-L2,
  docked-first, separate campaign). Light scenes already run 16 ms with all mods on
  — the Switch is not the wall; one algorithm is.

### Level 1 implemented (2026-12-01, session 2) — 2a PRE_3DONLY, built and deployed

The discovery that made it exact: within a DS dot everything DS-level (tiles at the
dot's place, sprites, windows, masks) is constant; only the wide 3D — which is
rendered HD (`layer3d_read` at `* scale + g_fx`) — and HD-sampled art vary inside a
dot. That is why `source3d == 2` forced PRE_EACH across the field: the per-pixel
walk existed to re-fetch a 2D stack whose result never changes inside the dot.

- `PASS_DOTS` composes each dot as before and now also asks `KD_STACK_SEEN` (the
  `g_only_3d` proof, called from `kd_pixel_wide` too). No 2D shows + no HD texel
  sampled (`g_place_used` false — `kd_hd`/`kd_hd_bitmap`/`kd_element_texel` set it,
  so Catmull-Rom neighbour spill cannot hide in a "transparent" dot) + wide →
  verdict **PRE_3DONLY** (value 3, the free slot of the 2-bit verdict space).
- `PASS_READ` for such a dot: `read3d_once` at the pixel's finer place +
  `kd_pixel_wide_3d` — the same `kd_pixel_wide_core` with `with_2d 0` (layers,
  sprites, elements left out; piece logic, windows, blend, brightness verbatim).
  Exact by construction: there is no second implementation of the semantics to
  drift, the fast form IS the full form minus fetches proven absent.
- Files: `port/gfx/compose.h` (core split + STACK_SEEN), `compose2d.hlsl`
  (PRE_3DONLY, PASS_READ branch, verdict chain), `compose2d_deko3d.c` + 
  `switch_sys.h` + `profile_switch.c` (the kill-switch).
- **Kill-switch: `hd_2d_pre3d`** (default on; `off` sets `part` bit 31 →
  `KD_PRE3D_OFF` → verdicts stay PRE_EACH → byte-identical to the old path).
  Use it to bisect any visual oddity in one boot.
- Built twice (devkitA64 + uam), TLS PASS, zero errors. Deployed:
  SD `khdays.nro` (old one saved as `khdays.nro.bak-pre3d`), `hd_2d_pre3d = on`
  line added to the SD's settings.ini, **probe still armed**.
- The pending probe run now measures BOTH: its "real" turns vs the recorded
  gpu2d 92.7 / span 102.7 give the fast path's win; its ablation turns
  (−elements / −HD tiles / −sprites) rank what still walks in the remaining
  PRE_EACH dots (HUD element boxes, HD side art) → picks 2b/2c/2d.
- After the run, revert `hd_2d_probe = off` (standing rule).
- ~~PC note: `port/host/render/generated/compose2d_cs.h` is stale w.r.t. the hlsl
  change (regenerate on the MSVC side; the Switch build never reads it).~~
  **That note was wrong and it cost the first deploy (1 Dec, found the same
  night): the Switch chain reads exactly that header — `scripts/gen-switch-compute.py`
  extracts its SPIR-V to make `port/switch/shaders/compose2d.comp.glsl`. The 00:55
  NRO therefore shipped the C side of L1 with the OLD GPU shader (every boot logged
  the old dksh's 537088 bytes, including the probe session; the real turn's 58.97 ms
  was the old path in a lighter scene, not the L1 win). Fixed through the documented
  chain — `PATH="$HOME/tools/dxc/shim:$PATH" python3.15 port/tools/build_shaders.py
  compose2d`, then `python3.15 scripts/gen-switch-compute.py compose2d`, then
  `scripts/build-switch.sh` (dksh 537088 -> 730368, tls PASS) — and redeployed
  (NRO 23,082,175 bytes, md5 49138361c492ee950bbaef1ea4c08848; the stale-shader
  build kept as khdays.nro.bak-staleshader). Any shader change must go through the
  whole chain; "Built PASS" from build-switch.sh alone proves nothing about the GPU
  shader.**

### Considered and parked (2026-12-01, asked again) — why they are not THE fix
- **Whole-frame / page-hash reuse ("skip frames where nothing changed")**: the
  machinery exists (same_colours_again, KHDAYS_UI_ALIKE, track_pages) and it works —
  in menus/dialogs. In the field it never fires (measured: engine_same/two_d_same
  0 hits while walking): the camera scroll, the moving 3D, HUD clock and sprites
  change the compose every frame, and a VRAM-page checksum does not see the scroll
  offset, which alone forces recompose. The lever is right but the granularity is
  wrong — the field version of "reuse what did not change" is stage 2a's dot-granular
  verdict (the codebase's own PRE_SAME idea, extended to "only 3D shows here").
  Keep page-hash reuse as a later menu-scene polish, not a field fix.
- **Move cap 2d / c2 wide / cap collect to the window core**: CPU is not the wall —
  game thread ~50% of one core with all 30 VBlank waits held, while the GPU span is
  102.7 vs 33.3. The move buys the game thread ~ms of headroom and removes ZERO GPU
  ms; fps stays ~10. Park it for stage 5 (only if, with the GPU at ~33, the game
  thread's VBlank budget becomes the second limiter or for last-mile latency).

## 2026-12-01 (evening): perf3 validated on hardware; T06 found already shipped; the campaign set

- **User report, full session on perf3 (md5 c21e622b): everything as before, the green box
  GONE.** The span raster3d rework is convicted of the green box; the revert is permanent;
  perf3 is the confirmed baseline. The 58.97 ms "old path" number stays suspect (the span
  C side was in that build too) until the clean probe log lands.
- **T06 found already shipped, by audit:** `third-party/deko3d` (jak-switch patch 1: the
  separate alpha destination blend factor; patch 2: `dkCmdBufClear` links the whole
  used-chunk list, ending the control-memory leak) was vendored and linked as
  `deko3d_patched` in `1856ba21` (29 Nov; `port/switch/CMakeLists.txt:634`). The build
  dir's `libdeko3d_patched.a` is Nov 30 21:15, so every card build after it — perf1
  (21:50), perf2 (22:04), **perf3 (23:01)**, span, pre-span, staleshader, L1 — contains
  both fixes. What remains of T06 is its acceptance measurement only (the 10-minute
  free-memory delta + the dump canary) — fold into the next hardware session.
- **Consequence, honestly paid: the deko3d leak cannot explain the L1 run's session
  degradation** (scene 2 104->448 ms) — the leak fix was live in that build. Real suspects
  again: the compose kept-image invalidation thrash, the L1 slowdown's own mechanism, or
  genuine content growth. Do not re-cite the leak as the degradation cause.
- The user committed the campaign: **L2 quads** (the L2 rung above; plan:
  `docs/ai-tasks/L2-quads-campaign.md`) **+ the T06 acceptance measurement**. Deploys stay
  blocked until the span and L1 bugs are fixed offline (standing rule).

## Deploy
- DEPLOYED NOW: nro md5 c21e622b0b44b361b5c880dc30fcb8dd (perf3, built Nov 30 23:01 —
  contains the patched deko3d; validated on hardware 2026-12-01: clean, green box gone).
  Before it: bab79a7116fa56db3d6510a916d906c4 (pre-span per-pixel build, restored
  2026-12-01 after the span regression, superseded by perf3 the same night)
- span build nro md5 cfe4e8b593a6f94305e798faccdf3c86 kept on the SD as
  khdays.nro.span (do not boot it as-is; it is the regressed build)
- backup of the same per-pixel build: khdays.nro.bak-pre-span
- older: nro md5 84462f19c12f63aacf49443c7d339ceb (watchdog build), backup tags
  khdays.nro.bak-perf1/2/3, bak-bilinear, bak-vertexdedup, bak-xreject, bak-yreject2

## Rollback
- DONE (2026-12-01): khdays.nro = the per-pixel build again (bab79a71), after the
  span build measured 5x slower on the Zexion walk (compute 99-121 ms vs 15-21)

## HUD part_mark storm (2026-11-30 — separate from raster cost)
The ~63 ms/sec hud collect was self-inflicted: kh2_hp_hud.cpp / kh2_party_hud.cpp marked
KHDAYS_UI_HUD every VBlank (HP: `previous_hp` was never re-snapped after damage, so the
inequality lasted for ever; party: `was || s.valid` marked with no content comparison).
Fixed by gating marks on real content change plus `gauge::hp_gauge_animating` (damage flash
while <100, Alert pulse which is the only looping idle animation; Normal/Dead clips are
static, intro/fade unreachable today). Details and clip inventory in HANDOFF.md
"The every-frame HUD part_mark call sites". Needs a fresh present.log: hud collect should
drop far below 63 ms/sec and the Alert pulse must still animate.
