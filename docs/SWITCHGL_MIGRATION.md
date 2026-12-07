# SwitchGL migration — native raster rendering for khdays-port

**Status: IN PROGRESS (updated 2026-12-04).** Steps 0-4 are built and their offline gates ALL
PASS; Step 5 (hardware) is where the work stands — see the **Progress** section at the end for
the exact state and what blocks Gate 5. This is the architectural answer to the
heavy-field performance problem, written after the L2-quads campaign's band mechanism and the
span-raster3d rework both failed and were reverted (see HANDOFF.md "1 Dec: an honest failure
ledger"). The lesson from those failures is baked into every step below: **verify correctness
offline before any hardware session, keep a working fallback, change one thing at a time.**

## The problem, precisely

The port emulates the DS's 2D compositing **per-output-pixel in a compute shader**
(`port/shaders/compose2d.hlsl`'s `kd_pixel`, shared CPU/GPU in `port/gfx/compose.h`). Every
output pixel walks the full BG-layer stack, the element records, and the sprite table, sampling
HD texels. At 3x (768x576 = 442k pixels) or 4x upscaling that is the dominant frame cost.

Two structural facts make this unfixable *within* the emulation model:

1. **The "compose once a DS dot" optimization is disabled by construction.** The dots pass
   (PASS_DOTS) marks a dot PRE_SAME only when nothing in it varies. But `KD_PLACE_USED()` fires
   on every replaced-HD-tile sample (`compose.h:238, 253, 991`), so every dot that samples an HD
   texel is forced PRE_EACH. The 2026-12-01 diagnostic (the `pre`-buffer dump) confirmed it:
   **every dot is PRE_EACH, every composed-once colour is 0** — the once-a-dot path never runs.
   You cannot make per-pixel HD sampling cheap by adding a cache on top of it.
2. **The two attempts to optimize the emulation both failed.** The band mechanism (pre-render
   elements into images, read as texels) kept the per-pixel compose for everything else and added
   expensive full-block raster passes + sync (~770 ms composes, and a past-the-read correctness
   bug). The span-raster3d rework introduced the green-dithered-box artifact. Both reverted.

**The 3D is NOT the problem.** `port/host/switch/native3d_deko3d.c` already draws the DS's 3D
polygons with the GPU's own triangle rasterizer (native vertex + fragment shaders). The 2D is
the part still emulated per-pixel, and it is what this migration replaces.

## The architectural answer

**Render the 2D natively, as textured quads, through a GL-on-deko3d wrapper — the same approach
jak-project-nx settled on.** The DS's 2D is, at its heart, textured quads: each BG layer is a
tilemap sampled into a quad, each sprite is a quad, each element is a quad. The GPU's raster
pipeline draws textured quads in hardware, for free. The port currently computes them per-pixel
in software (compute), throwing away the entire raster/texture hardware advantage.

This is "native" where it matters: the GPU does native raster work. The only non-native part is
the thin CPU-side GL→deko3d command-emission layer, which jak measured as cheap (and which diffs
state to emit only what changed). jak's own verdict, which we adopt: *"All remaining work goes
through the dkgl wrapper, no new native renderers — extend the wrapper with the missing GL calls
instead of rewriting."*

### The wrapper we reuse

Two candidates were evaluated:

- **SwitchGLES** (`~/.local/share/deko3d-ref/github/switchgles/`): a complete, MIT-licensed
  OpenGL ES 2.0/3.0 + EGL implementation on deko3d, 99.2% dEQP-GLES2 conformant. **Caveat:** the
  local reference holds only the deko3d *backend* slice (`source/backend/deko3d/`); the GL/EGL
  frontend (`context/`, the shader transpiler) is not in the trimmed copy. Using it means
  fetching the full upstream repo.
- **jak's `dkgl`** (`~/Desktop/jak-project-nx/game/graphics/deko3d_renderer/dkgl/`): a complete,
  local, ~7,800-line GL-subset-on-deko3d layer with a **host-testable shadow-state + Emitter
  split** (without an emitter, every entry point only updates the shadow — so the GL-side logic
  is unit-testable on the host with no GPU). Exposes textures, FBOs, VBOs/VAOs, indexed/array
  draws, blend/depth/raster state, UBOs, samplers. This is the more practical reuse: it is
  complete, local, proven on hardware across three games, and designed for host-side testing.

**Decision: build the wrapper on the dkgl model (shadow-state + Emitter, host-testable), reusing
its code where the licence allows, and pull SwitchGLES's full frontend only if we need GL
features dkgl lacks.** The host-testable shadow/Emitter split is the single most valuable design
property — it is what lets us verify the GL renderer's *logic* offline, which is exactly the
verification the band/span attempts lacked.

## What the migration replaces, and what it keeps

**Replaced (the per-pixel 2D emulation):**
- `kd_pixel`'s per-pixel layer/element/sprite walk in `compose2d.hlsl` / `compose.h`.
- The dots pass, the verdicts, the `pre` buffer, the once-a-DS-dot machinery — all of which exist
  only to make per-pixel emulation affordable, and all of which is unnecessary when the 2D is
  drawn as quads.
- (The band atlas and the span rework are already reverted and stay gone.)

**Kept (working, measured, or correct):**
- `native3d_deko3d.c` — the native 3D rasterizer. Untouched. (Optionally ported onto the same
  wrapper later for code uniformity, but that is a simplification, not a perf requirement, and is
  explicitly OUT of the critical path.)
- `tools/tests/band_exactness.c` — the offline exactness harness, the one durable result of the
  L2 campaign. Its diff-the-two-forms methodology is the model for this migration's offline gates.
- The dump/replay tooling (`dump_frame`, the `b2-*.py` decoders) — reused to capture real frames
  for the offline comparison.
- The current compute-emulation 2D — kept as the **reference** and the **fallback**, behind a
  lever, until the native path is proven pixel-faithful on every layer type.

## The target rendering model

Each frame's 2D becomes a sequence of GL textured-quad draws with DS-correct state:

| DS concept | Native mapping |
|---|---|
| BG text/affine layer | One full-screen textured quad; tilemap + tileset as GL textures; a GLSL fragment shader does map-entry -> tile -> texel -> palette. Scroll registers = UV offsets. |
| BG bitmap layer | One textured quad sampling the bitmap directly. |
| Sprite (OAM) | Instanced textured quads, one per shown sprite, sorted by DS priority (sprites win ties over same-priority layers, per `kd_top`). |
| Element (the port's UI) | Textured quads (generalizes fix 4, the one measured win: field 2D 17.4 -> 10.87 ms). |
| Priority / stacking | Draw order (painter's algorithm — the DS already composites back-to-front). |
| Windows (WIN0/1/OUT) | Scissor rects, or a stencil mask for the non-rectangular cases. |
| Master brightness | A final full-screen multiply (or a blend constant). |
| BLDCNT alpha blend | GL blend func / blend equation (SwitchGLES handles the deko3d blend-factor hardware bug). |
| Mosaic | UV quantization in the fragment shader. |
| The 3D layer | The existing native 3D, composited as one more textured quad in the stack. |
| The one-screen split form (kd_split: K + F*3D) | A two-target draw, or a second pass, matching the current split semantics. |

The hard part is **fidelity**, not speed: a native 2D renderer is fast by construction. The work
is making each layer type *pixel-faithful* to the DS — tile formats (text/affine/bitmap, 16/256
colour, extended palettes), priority ties, window semantics, the split-alpha one-screen form.
That is why every step below has an offline diff gate.

## The migration steps (each with an offline gate)

### Step 0 — Foundation: vendor the wrapper + the offline diff harness
- Vendor the dkgl-model wrapper (shadow-state + Emitter) into `port/host/switch/gl2d/` (new
  directory; the native 2D backend). Reuse jak's code where the licence permits; otherwise
  re-implement the subset we need against `deko3d.h` 0.5.0 (every symbol verified against the
  header, per the deko3d rules).
- Build the **offline frame-diff harness**: it loads a real captured frame (desc + memories +
  HD texels, via the existing dump format), renders it BOTH ways on the host — the current
  compute-emulation (CPU, `compose_cpu.c`) and the new GL renderer's *logic* (the shadow-state
  path, no GPU) — and diffs the two pixel-for-pixel. This is the gate every later step must pass.
- **Gate 0:** the harness renders a captured frame through the current emulator and reproduces
  the reference out.bmp exactly. (Proves the harness itself before we trust it to judge the new
  renderer.)

### Step 1 — BG text layer as a textured quad (the biggest single per-pixel cost)
- Map the DS text-layer format (map entry -> tile -> 16/256-colour texel -> palette, extended
  palettes) to a quad + a GLSL tile-lookup fragment shader. Scroll = UV offset.
- **Gate 1:** for a set of captured frames heavy on text layers (menus, the day card), the GL
  text-layer output matches the emulator's pixel-for-pixel offline. No hardware session until
  this passes.

### Step 2 — Sprites as instanced quads
- OAM sprites -> instanced textured quads with per-sprite UV, position, flip, palette, and the
  DS priority-tie rule (sprites beat same-priority layers).
- **Gate 2:** frames with sprites match offline.

### Step 3 — Elements as quads (generalize fix 4)
- All elements become quads by default; the hard cases (blend, window, brightness) become render
  state, not a reason to fall back to per-pixel.
- **Gate 3:** element-heavy frames (the field's HUD, the day card) match offline.

### Step 4 — The DS effects as render state
- Windows (scissor/stencil), master brightness (multiply), BLDCNT (GL blend), mosaic (UV
  quantization), the one-screen split form (two-target draw).
- **Gate 4:** frames exercising each effect match offline.

### Step 5 — Integrate behind a lever, on hardware
- Wire the native 2D backend as `hd_2d_gl` (default OFF), keeping the compute-emulation as the
  fallback. The 3D stays on `native3d_deko3d.c`.
- **Gate 5 (the FIRST hardware session, only after gates 0-4 pass):** boot the day-10 save, play
  the field and the menus with `hd_2d_gl` on, confirm (a) the picture is pixel-right everywhere
  and (b) the heavy-field 2D cost drops toward the <=10 ms budget. Revert the lever if anything
  is wrong; the fallback is the proven compute path.

### Step 6 — Default flip + cleanup
- Once the native path is pixel-faithful and faster on hardware across a 20+ min session, make it
  the default; keep the compute path as the documented fallback. Only then consider (optionally,
  separately) porting the native 3D onto the same wrapper for code uniformity.

### Step 7 — The camp's Panels grid native (the menu ownership question, agreed 1 Dec)
- Today the Menu Overhaul draws its pages while the game's own menu runs underneath: the camp's
  Panels grid icons/headers/cursor are the GAME's DS 3D quads (`Ov025_DrawGridMenu` ->
  `Ov025_DrawMenuQuad`, the geometry FIFO on BG0, `UI/pnl/3d_en.pak.z`), which the native 3D path
  must reproduce — and that path is where the open Panels-icons bug lives.
- This step moves that one draw to the port: the grid's icons, headers and cursor become port-drawn
  pieces in `overhaul_camp_screen.c` (the mod already ships `layouts/campstory/<lang>/panels.png`;
  the placement is already read by `runtime/menus/camp.c` `read_panels` / `khdays_camp_field`), and
  the game's quads are suppressed on that page. The game stays the state source (input, sounds,
  page logic, the save); the port owns the pixels.
- **Why this step exists:** it deletes the Panels bug by construction (no native3d quad handling
  left to be wrong on that screen), and it is the measured first slice of "the port owns the menus"
  — the full ownership of every menu (ov025/ov008, save, shop, day card) is a 1-3 month project,
  deliberately not taken now; this slice tells us whether the pattern pays.
- **Gate 7:** the Panels page's captures (the existing dump tools) match the emulator's reference
  for the parts the port now owns, and the game's quads demonstrably no longer draw (the
  `native3d: disp3dcnt ... camp screen` log line's poly count drops to the page's non-grid 3D).
  Estimate: 2-4 working sessions, after the open Bug 1 / FPS hardware runs.


### Step 6b — The picture pass (NOTED, out of the critical path)

Recorded 2026-12-01 so it is not rediscovered later as a surprise. **Not part of Steps 0-6; do not
start it until the native 2D is default and soaked.**

The one-screen picture pass (`port/host/switch/onescreen_deko3d.c` -> `onescreen.comp.glsl`,
18 110 lines, generated from `port/shaders/onescreen.hlsl`) is the **second-largest GPU cost and
the largest one nobody has ever attacked**:

| measurement | value | source |
|---|---|---|
| field, shipping config | **8.4 ms** | `hd_bench` scene-robust, HANDOFF 27 Nov 16:5x |
| frame with **no shapes**, 4x | 11.56 ms for 1368x768 = 1.05 Mpix | HANDOFF "Why remove work has run out of road" |
| per pixel | **~1 080 core-cycles** | the same line |

1 080 cycles to place a handful of rectangles is the same signature as the 2D's: per-pixel compute
doing what the raster/texture hardware does for free. The pass places shapes (rectangles of 2D
images, keys, pieces, the backdrop) onto the output and upscales -- **every one of those is a
textured quad plus a blit.**

Why it belongs to this migration: it is **the same wrapper**. `gl2d` built for Steps 1-4 already
emits textured quads, scissor and blend state; the picture pass needs exactly that and nothing
more. Doing it a second time from scratch would be wasted work.

**Why it is nonetheless out of the critical path:** the measured order of remaining targets is
2D (17.5) > 3D (10.9) > picture (8.4), and the 3D's DS slim ALU (-5.4) is cheaper and already
benched. Chasing the picture pass before the 2D is proven would break rule 2 (one change at a
time) for a smaller prize.

- **Gate 6b:** offline frame-diff of the picture pass alone -- captured frames (shapes, keys,
  pieces, backdrop, widescreen and the split form) rendered both ways on the host, pixel-for-pixel.
  No hardware session before it passes.

## What the native 2D deletes (the ledger)

Every item below exists **only** to make per-pixel emulation affordable. When the 2D is drawn as
quads they are all dead code. Recorded here so the Step 6 cleanup is a checklist, not a hunt --
and so nobody spends an hour optimizing a pass that is going to be deleted.

| artifact | where | today's cost / status |
|---|---|---|
| `PASS_DOTS` (the dots pass) | `compose2d.comp.glsl`; `compose2d_deko3d.c:55, 1126` | **4.70 ms/frame, and it never does its job** (below) |
| the verdicts (`PRE_SAME` / `PRE_EACH`) | `port/shaders/compose2d.hlsl:67-68, 321, 387-399` | -- |
| the `pre` buffer (512x192 `R32_Uint`) | `compose2d_deko3d.c`; every dot's verdict + composed-once colour | its write **and** its read |
| `KD_PLACE_USED()` | `compose.h:238, 253, 991` | forces every HD-sampling dot to `PRE_EACH` |
| the once-a-DS-dot machinery | `hd_2d_once` (`profile_switch.c:93, 162`) | **0 benefit today** |
| `hd_2d_ab` (the once/rows A/B harness) | `compose2d_deko3d.c:277, 1929`; `profile_switch.c:168` | debug only |
| `hd_2d_rows` | `profile_switch.c`; `HANDOFF` 1083 | measured, superseded |
| `kd_pixel`'s layer/element/sprite walk | `port/shaders/compose2d.hlsl` -> 47 920-line `compose2d.comp.glsl` | **the rest of the 17.4 ms** |

### Why deleting the dots pass costs nothing

The doc's own finding (`## The problem, precisely`, item 1): `KD_PLACE_USED()` fires on **every**
replaced-HD-tile sample, so every dot that samples an HD texel is forced `PRE_EACH`. The
2026-12-01 `pre`-buffer diagnostic confirmed it -- **every dot is `PRE_EACH`, every composed-once
colour is 0: the once-a-dot path never runs.** It is 4.70 ms of provably useless work.

### Consequences to handle at Step 6, in the same commit

1. **Dead settings must go with it.** `hd_2d_once` and `hd_2d_ab` are documented in the boot help
   (`profile_switch.c:162, 168`) and printed in the settings log line (`:551`). Remove them from
   `profile_switch.c` and from the `settings.ini` docs, or users keep knobs that do nothing.
2. **`hd_2d_dump = capture` is already dot-free** -- `profile_switch.c:180` instructs capturing
   with `hd_2d_once = off` and `hd_2d_quads = off`, so Step 0's captures are unaffected. But
   `hd_2d_dump = on` currently also dumps the `pre` buffer for diagnostics; that path dies with the
   pass and must stay only behind the compute **fallback**.
3. **`tools/tests/band_exactness.c` must be KEPT, not deleted.** It is the only test of the
   `PASS_DOTS` branch (`"the branch no platform has ever executed"`), and it stays meaningful
   against the compute fallback. The `## What the migration replaces` section already lists it
   under **Kept** as *"the one durable result of the L2 campaign"*. Deleting the pass must not
   take its test with it.
4. **Do not budget the dots as additive.** The 4.70 ms is **inside** the 17.4-18.1, not on top of
   it: the wrapper removes the whole 17.4 including the dots. "-16 then -4.7" would double-count.

## Rules for this migration (the lessons of 2026-12-01)

1. **No hardware session without a passing offline gate.** The band/span attempts went wrong on
   hardware because correctness was never verified offline first. Every step above gates on an
   offline pixel-diff before any deploy.
2. **One layer type at a time, one lever, a clean revert point at every step.** Never couple two
   changes (the 3D is explicitly out of the critical path).
3. **The current compute-emulation stays as the reference and the fallback until the native path
   is proven on every layer type.** We do not delete the working renderer to make room for the
   new one.
4. **Measure the bottleneck before optimizing it** (0c's mistake): the per-pixel 2D compose is
   the measured cost; the 3D is already native and is not the target.
5. **Every deko3d symbol verified against `deko3d.h` 0.5.0** before use (the deko3d rules); the
   wrapper's host-testable shadow/Emitter split is what makes the GL logic testable without a GPU.

## The honest expectation

This is a rewrite of the 2D backend, not a patch. It is the right architecture — it is how the
DS's 2D should have been rendered from the start, and it is the approach jak validated. The
payoff is large: it removes the per-pixel emulation cost entirely rather than shaving it, and it
deletes the dots-pass/verdict/pre-buffer complexity that exists only to make that emulation
affordable. The risk is correctness, and the offline gates are how we contain it — the exact
discipline that was missing when the band and span attempts broke on hardware.

## What the KH-DAYS-VITA port contributed to this migration (3 Dec, recorded)

The other port of the same decomp (ggdrn/KH-DAYS-VITA, Vita, playable at 30 fps) was studied
end to end. Nothing of its CODE was copied (no license on that repo, and its stack is
Vita-specific); what it contributed, in order of value to THIS migration:

1. **The evidence-dump habit.** Their `kh_gpu2d_dump_layers` (each BG/sprite layer photographed
   separately for debugging) is the pattern behind our gl2d target readback
   (`dumpNNN-gl2d-t0..3.bmp` + `khdays_gl2d_target()`): the tool that finally showed the GPU was
   drawing NOTHING, after five builds of theory. Making the machine show the evidence instead of
   guessing is the single habit this campaign was missing.
2. **Validation of the reference path.** Their whole game runs on a CPU-side, GBATEK-faithful
   2D compose (their `gpu2d.c`) — the same family as our compute path — with no GPU-raster 2D
   anywhere. Ours is therefore a legitimate ship state, and their per-layer scanline structure is
   the same shape our gl2d targets+stack take (the cheaper structure, if we ever restructure).
3. **The pre-hardware test discipline, completed on our side.** Their synthetic host test
   (`tools/gpu2d_test`) matched our existing offline gates; what we lacked was build-time shader
   sanity, which the 2 Dec root cause turned into `scripts/check-dksh.py` (now in
   `scripts/build-switch.sh` beside the tls check): decode every .dksh header with deko3d's own
   dksh.h struct and fail on any unproven driver constbuf-1 — the exact class that killed five
   builds, now one red build line instead.
4. **Parked for after the correctness gate:** their 60 fps technique (present every VBlank with
   the 3D models' vertices interpolated between the game's 30 Hz frames, plus dynamic 3D
   resolution), and their one-screen menu designs (title/New Game/story/Theater/Save — read the
   game's own state, draw our own composition; a per-screen adaptation, not a code copy). Both are
   recorded in HANDOFF.md's reference sections with their measured numbers.

## Progress (the running gate log — append, never rewrite)

### 1 Dec — Steps 0-4 built and gated OFFLINE: Gates 0-4 ALL PASS (plus Gate 4b)
- Step 0: the wrapper skeleton (shadow-state + Emitter, `port/host/switch/gl2d_switch.c`,
  `gl2d_ctx`), the offline frame-diff harness (`tools/tests/frame_diff.c`, `element_diff.c`,
  `stack_diff.c`), the dump extension. Gate 0 closed to a characterized residual (a real
  dump-referencing bug found and fixed on the way).
- Steps 1-3: text layers, sprites (Gate 4b: the sprites' selection as a depth test), elements —
  each PASS on real captured frames offline.
- Step 4: the whole-frame stack gated — windows, BLDCNT, brightness, the split form (Gate 4 +
  Gate 4b). The gl2d shader set aligned to the target contract, uam-clean; the emitter written.
- Build-time harnesses born here: `scripts/check-dksh.py` (dksh headers vs the driver-constbuf
  whitelist) and `scripts/check-gl2d-bindings.py` (declared bindings vs the emitter's bind calls,
  firstId offsets included) — both in `scripts/build-switch.sh`, both PASS.

### 2-3 Dec — Step 5 on hardware: the raster path draws, the faults named
- The CB1 driver-constbuf was the five-builds killer (dksh-check exists because of it). After it:
  the first gl2d fragments landed (the magenta canary), then the text-draw fault, the shadow
  table-leak (gen_* returning 0 after 64/16/8 objects — release_frame_objects per frame), the
  stale-page fix, and kd_udiv/kd_umod (exact integer division for the HD sheets).
- **3 Dec 10:25: gl2d HD tiles confirmed on hardware** (NRO 16e31e25): the field ran 154 s clean.
- **3 Dec 15:31/19:56/20:43: the field died three times** with `GPU page fault (info 0x00001040),
  Address: 0x0000000000, Read` on the compose queue 4.3-5.3 s after `scene 5 -> 2`. By elimination
  the element-bearing frames' raster draws are what is left (the 20:43 A/B had the overlay
  screens OFF and died the same). **Mitigation (committed): `khdays_gl2d_can` refuses any
  element-bearing frame** — the heavy field's 2D is back on the compute path; element-free frames
  (title, menus) stay on the raster path. This is why Gate 5's second half is unclaimed.

### 4 Dec — the element path root-caused and fixed offline; back on the raster path
- **The Saix box's missing draw was an off-by-one, not the fault.** The replay indexed the
  shadow's object tables by raw GL2D name (`buffers[vao->vertex_buffer]`) while `gl2d_state.c`
  keeps name N at slot N-1. A sprite/element draw whose VAO was the last used read the NEXT,
  unused (zeroed) slot, resolved its vertex/index buffers to nothing, and drew nothing (the box).
  Layers were immune — they bind the corner buffer directly, never `d->vao` — which is exactly
  why the title/menus (element-free) ran clean while element-bearing frames looked wrong.
- **Defence in depth: no draw may bind a zero address.** `vao_named`/`buffer_named` convert a
  1-based name to its slot (NULL = none/unused/out of range, never a wild read); each sprite/
  element draw skips-and-logs rather than bind a zero address — including the window pass whose
  `spr_index` is still 0 (no colour pass before it), which would have made `dkCmdBufBindIdxBuffer`
  bind address 0 and the index fetch READ it. That is the address-0 signature's shape.
- **`khdays_gl2d_can` restored to the plan's test rule `elements > 128u`** (the stream's cap) —
  kept elements back on the raster path now the draws are guarded.
- Offline gates **PASS**: tls-check, dksh-check, bindings-check (build 45c1d59f, commit 9bc89cf0).
  This is the offline gate green that unblocks the next hardware session (plan rule 1).
- **Honest caveat:** the field's address-0 READ was never in the binds, so a residual fault is a
  new signature to chase. That is why the first field run arms `hd_2d_dump = on`: if it still
  faults, `dumpNNN-cmd.bin` + `queue_died`'s summary name the draw. If it runs clean, the fix is
  proven and the overdue `hd_2d_gl = ab` A/B follows with the dump off.

### 4 Dec (the panels' white + the pause's black box) — two separate bugs, both fixed offline
- **The gl2d elements' white UI panels were a sprite-palette bug, not the layer path.** `gl2d_elements.frag.glsl`'s
  indexed path always read `pal16(texel & 0xff)` — the **BG** palette — and routed sprite-slot texels through
  `kd_ext_color` with a *layer's* `kind`. But `kd_element_sprites` (compose.h) reads `KD_PAL16(256u + (t & 0xff))` —
  the **sprite/OBJ** palette at offset 0x200 — and never walks the extended palette. Sprite-slot elements (the
  portrait frame, the map panel) took a wrong, often solid-white, colour. Fix: a sprite-slot early branch
  (`slot & 0x4u`) reads `pal16(256u + (texel & 0xff))` and skips ext. The layer-indexed path was already a faithful
  port (`pal16` ≡ `KD_PAL16`; `KET_OPAQUE/EXTENDED`, `KET_EXT_PAL_SHIFT`, `KES_DIRECT`, `KDL_EXT_SLOT_SHIFT` all match).
- **The pause's black box was `SDL_RenderFillRect(renderer, NULL)` under a logical presentation.** `khdays_movie_pause_draw`
  wraps the KH2 pause in `SDL_SetRenderLogicalPresentation(1920, 1080, LETTERBOX)`, and `draw_kh2`'s 50% shade did
  `SDL_RenderFillRect(renderer, NULL)`. Under a logical presentation `NULL` fills only the output's own pixel size
  (1280x720) read in *logical* units — so the shade stopped at logical (0,0,1280,720) (window 853x480), blacking the
  dark top-left under the dim while the bright wall stayed lit. That hard 853x480 boundary is the 4 Dec pause shot's
  "misplaced black box"; the panels' black tops were it overlapping them. Fix: `fill_logical()` queries the logical
  bounds and fills them, dimming the whole scene as KH2's pause should. Pixel evidence: the box was pure (0,0,0) with
  a sharp edge at exactly x=852/y=479 (the 1280x720-in-1920x1080 signature) and the scene behind was *undimmed*.
- Both offline gates **PASS** (build 77705747711ce9870a9c541666051b96: tls-check, dksh-check, bindings-check). The
  elements shader and the pause fill are independent (different subsystems), committed separately for clean reverts.
  Hardware proof still owes: the mission panel no longer white (elements on raster), the pause scene uniformly dimmed.

### Gate 5's blockers (the current work, top first)
1. **The address-0 read inside an element-bearing frame's raster draws — FIXED offline 4 Dec**
   (see the 4 Dec entry: the VAO/buffer off-by-one + the never-bind-zero guard, `elements > 128u`
   restored). NOT the binds (bindings-check PASS). The remaining proof is hardware: run the field
   with `hd_2d_dump = on`. Clean = the fix holds and Gate 5's second half is claimable; a fault =
   `dumpNNN-cmd.bin` names the draw, a NEW signature to chase (not this one).
2. **The gl2d A/B speed test (`hd_2d_gl = ab`) was armed 3 Dec 10:47 and never read back** — the
   campaign pivoted to the overlay screens. It is the single measurement Gate 5 is judged on.
   (Read it together with the known numbers: compute-only 14.10/33.34 ms at Nx on 2 Dec;
   `hd_2d_gl = on` 19.48 (dots 7.49) on 3 Dec 10:47's log.)
3. Gate 5's acceptance as written: boot the day-10 save, field + menus pixel-right everywhere,
   heavy-field 2D toward the <=10 ms budget. Only then Step 6.

### Step 7 (the Panels grid) — its bug is root-caused, the ownership move NOT started
- The missing-icons bug was not native3d's and not the overlay's: `lower_whole` cards need the 3D
  inside engine A's compose (the new `KHDAYS_WANT_LAYER3D` want; committed 4 Dec), and the slots'
  colours were the 6-bit layer3d read as 8-bit (`KDF_FINE` kept on in whole_a; committed 4 Dec).
  The step itself — the port drawing the grid's icons/headers/cursor and suppressing the game's
  quads — is still ahead, after Bug 1 / the FPS runs.

### Step 6b (the picture pass) — parked as planned. Not started.

### 4 Dec (the plan from here) — one ordered list: run the shelf, measure, then cut work per frame (never CPU cores)
The review's verdict on "have we maxed the cores?" (recorded so it is not re-litigated): the
**scheduling headroom is spent and measured** — the thread map (game core 0, log/window/SDL core 1,
sound + compose helper + split helper + tasks core 2, core 3 free for the system) is deliberate,
the queues overlap and the frames pipeline (3 staging slots), occupancy is closed (59/56
registers). The stall was never CPU ("four cuts, one win"). What is left is **work per frame on
the GPU**. This is the ONE ordered plan: the 2D is this migration's Gate 5; the 3D/latch/pacing
items come from `docs/ai-tasks/fix-fps-and-lag.md` "Perf leads" (that file owns each lead's own
numbers; this list owns the order). **Drift rule: a lead that changes there changes steps 3-6
here in the same commit.**

Phase 1 — prove the shelf (Gate 5; blocks everything below)
1. **Run test build 81fd76b9 on hardware FIRST.** It carries the two 4 Dec correctness fixes
   (sprite-palette panels, `fill_logical` pause dim) and the re-enabled `elements > 128u` gate
   (c99009b8, the Gate 5 perf claim). Verdicts, all visible: the mission panel no longer white,
   the pause scene uniformly dimmed, the field clean >60 s with `hd_2d_dump = on`. If the panel is
   still white, revert **c99009b8 alone** (elements back to compute) — that is why the gate is its
   own commit.
2. **Then the A/B: `hd_2d_gl = ab`, `hd_2d_dump = off`** — the single measurement Gate 5 is judged
   on (raster vs compute per 300-frame turn). It answers T03's question — is the 2D cost the walk
   or the shape — with numbers. Rule of 26–28 Nov: measure the container before its contents.

Phase 2 — the GPU-work cuts (after Gate 5's verdict; never couple 2D and 3D work in one change)
3. **The `hd_3d_once` double-draw** (Perf lead 1: ~2093 polys a frame drawn twice, "replacement
   not opaque"). First verify from the log's own draws/pack split what the second draw costs — a
   lead, not a claim — then the data-side fix (opaque replacement art where it allows; only if
   that fails, one blended pass). **If its verified cost is below step 4's 5.4 ms, do 4 first.**
4. **The wrap cascade** (HANDOFF item 13: the DS slim shader's last 5.4 ms of ALU; the 28 Nov
   (t+1)(v+1)−1 folds took the first slice, this is the measured remainder).
5. **The `hd_3d_keep` watchdog latch** (Perf lead 2: scale recovery never climbs back, so the
   card runs `hd_3d_keep = on` and eats the ~176 ms HD dialog close-up — the worst remaining
   hitch class). Fixing the latch makes the ROADMAP's 30 fps latch usable.
6. **Dynamic `hd_scale` on heavy frames** (Perf lead 3: drop the scale on a frame that misses
   33.4 ms — dynamic resolution scaling; companion: present every VBlank with interpolated 3D
   vertices, the Vita port's recipe). The 3D-res + FSR knob is this step's user-facing face
   (EASU already runs when the base is grown, `present_deko3d.cpp:977`; accept the ring on pixel
   art). After Gate 5 by that file's own scope rule.
7. **Loading hitches** (item 6, 200–900 ms when entering areas) — only if a session shows them
   hurting play.

Phase 3 — in parallel, cheap
8. **T04's true free-memory print** (`events.c:384`) — it stops the stall line lying ("0 MB
   free"), so every future log is trustworthy.

**Do not, measured dead ends or user calls:** CPU core/thread work (including `seq-core` and core
3: documentation items, not FPS), 60 fps / clocks (`gpu_mhz` withdrawn and `fast_clocks` closed by
user rule; Perf lead 4 in the task file repeats it only because it looks like the cheapest lever
on every log), per-layer caches (item 17) before step 2's verdict exists.

### 6 Dec — GPU skinning (roadmap job 2): the contract extracted; the coupling that caps it, named
- `skin_vertices` extracted (1276d78e, offline, gates PASS): draw()'s per-vertex skin/place/light loop is now one
  named function — the contract the GPU skinning kernel matches (neutral vertex + skin matrices in, clip-space
  `KhdaysG3dClipVertex` + the view sides it is past out) and the CPU fallback for shadows, clip volumes and
  `[graphics] gpu3d off`. Behavior unchanged (extract-function refactor).
- **The finding that reshapes the order:** GPU skinning is coupled to the DS 3D CPU pipeline. The skinned clip
  verts feed four CPU consumers (sort `into_drawing_order_with`, interp `g3d_interp`, character shadows, clip
  volumes). Skinning to the GPU alone either reads back (the pipeline stall eats the gain) or forces those four to
  move too — which is job 3 (drop the DS 3D emulation). So the skinning CPU win is capped until job 3 lands; the
  two are one combined GPU-3D path, built skinning-kernel-first.
- **Reviewer corrections (each verified against the code):** the loop blends up to 4 glTF weights (not DS 1-joint)
  and already skips zero weights (`models.cpp:1142-1144`), so no CPU micro-opt is left; and "3.5 ms" is an
  estimate, not a measurement — the `skin` phase (`KHDAYS_PROFILE`, `present.log`) is ~1.28–3.3 ms/frame, scene-
  dependent, and is the before/after line. Work is on its own branch `wip-gpu-3d` (was `wip-b2-alignment`).
- Next: the GPU skinning kernel (native3d vertex shader skin→project→light) behind `hd_skin`, CPU path kept. Every
  GPU stage is hardware-verified (no offline shader run); batched tests, no SD deploy while videos are tested.

**Baseline measured (6 Dec hardware, `present.log`, build gpuskin-2de907bf — the "before" for job 2).** Run clean;
the extraction held. `skin` phase: **2.19 ms avg per skinned model** (1.19–4.13 ms, 111 samples) = ~106–116 ms CPU
per second; the game thread runs ~450 ms/sec (waits ~550 ms at the 30 fps cap), so skin ≈ **22–25 % of active CPU**,
while the GPU whole-frame is only 6–15 ms. This confirms the bottleneck is CPU skinning — exactly what the GPU
kernel removes. model pose 1.41, cloth 0.41 ms each. This number is the A/B line: the kernel is only worth it if it
cuts it. Per-call = per skinned model (2–3 on screen ⇒ 2–3× per frame).

### 6 Dec — GPU-perf roadmap's extra jobs 5–8 (the "measure, then build" spike toward 60 fps)
The reviewer's pivot (measured, not assumed): **skinning is the biggest game-thread phase but the game thread is
not the 60 fps bottleneck — the window/GPU path is.** From `hd: the GPU's own timeline`, a busy fight spans
**28–31 ms** of GPU (2D ~10 + 3D ~9.5–12.6 + one-screen "picture" ~9.6, minus 2D∩3D overlap) — a 30 fps envelope,
not 60. Biggest single lever = the one-screen picture pass (~9.6 ms flat). GPU skinning is **parked** (kernel kept at
`c7fa7273`). All jobs below are behind a `settings.ini` flag, one commit each, gates PASS, **not deployed**.
- **Job 5 `reuse2d` (on by default), `257ee07a`.** The 2D reuse already existed (`engine_same`); gated it behind
  `reuse2d` (default ON so no regression; `off` = force the compose) + a `reuse2d: N of M frames reused` log.
- **Job 6 (read-only), `1dd246e3`.** KH-DAYS-VITA pairs in-between 3D frames model-by-model (same type + texcoords,
  nearest), skips particles, interpolates scrolling textures in position, blends on the HW VBlank counter (~98 %
  verts). Comparison table in HANDOFF. Ours (`g3d_interp.c`) already snaps on cuts; two rows to settle before building.
- **Job 7 `frame_interp` (data only), `32dbb735`.** The Switch window thread keeps prev+current `list3d`, pairs them
  with `g3d_interp`'s rule, logs `interp: X% pairable` — measures whether interpolation is possible before building
  it. The blended list is discarded; nothing new drawn. (`g3d_interp.c` was already in the Switch build.)
- **Job 8 `present60`, `8299f07f`.** Frame doubling: the window thread re-presents the last finished picture on each
  VBlank no new frame came for (`khdays_present_again()`), so a picture reaches the display at 60 with no visual
  change (~0.25 ms GPU present). Watch the existing `present:` pacing log reach 60.
