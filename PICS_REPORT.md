# PICS_REPORT — the raster 2D path's picture and plain-element corruption (9 Dec field runs)

Scope: `gpu2d_quads` / `hd_2d_gl`'s raster compose (gl2d) vs the per-pixel compute compose.
Evidence: hardware sessions 9 Dec 18:43 (`evidence/sd-1209-1855.log`, first run) and 9 Dec 22:30–22:47
(`logs/sd-1209-2245.log`, the quarantine build, `gpu2d_quads = ab`) with their screenshots; the host
harness `tools/tests/quads2d_test.c`; the code at `a8de1129` + this branch.

**Bottom line: `gpu2d_quads` should stay `off` for playability. There is no evidence-backed narrower
safe scope.** The quarantine of KES_PICTURE frames is not enough (plain-element frames corrupt too),
and every surface the host can prove is now proven *exact* — the fault is in raster-only GPU
realization, which no frame-class predicate can exclude. `ab` is for measurement runs only; the
instrumented Gate-5 run below is the decisive next step.

---

## 1. The two composes' state, side by side

One engine's frame, both paths, from the same package `p` and the same fixed-buffer areas:

| stage | per-pixel compute | raster (gl2d) | verdict |
|---|---|---|---|
| desc, records (write_desc) | reads `fixed + AT_DESC` | same buffer | **identical** — write_desc depends only on `hd_2d_quads`/`text`, never on the raster take |
| palettes / bg / obj / bgext / vram / layer3d | bound areas | same `fixed` areas, same sizes | **identical** |
| HD buffer (element images) | `hd` binding | `gpu.hd` = same addr/size | **identical**; `check_elements` (hdcheck) logged `differ 0` throughout |
| layers (text/affine) | per-dot walk (compose.h) | one full-screen quad per layer, gl2d_text/affine.frag | algebra model-verified (eval_text gate); **realization unproven** |
| sprites | per-dot walk | one stream draw (+ window pass), gl2d_sprites | earlier field runs clean; **realization unproven** |
| elements | per-dot walk (kd_element_layer/sprites) | per-record quads into the 8-block fold atlas, over_cover / replace blends, merged by the stack | algebra + stream **host-proven pixel-exact** (this branch's tests) |
| fold placement of elements | kd_element_layer/_sprites algebra | draw order + blends (topmost-first fold-under; sprite reverse replace) | recomputed equal to the walk (see §2) |
| output form | K + 1 + F×254 split (KDF_SPLIT) | gl2d_stack stores every pixel, split or direct | **identical contract**; unconditional stores |
| kept-dot reuse (hd_2d_reuse/dirty) | allowed (`clean`) | **never** (`clean` requires `!gl_done[e]`) | by design: a raster compose resets the keep state |
| quads/text passes over the out | run | run, same draws over the raster out | same split-form blending |
| picture pass (KES_PICTURE pieces) | over the out | over the raster out | quarantined off raster frames by the gate (see §4) |

So the paths share every input byte. The corruption appears on raster turns only. Therefore the
fault is in the realization column — or in the post-compose passes over a raster out.

## 2. Symptom → cause table (22:45 screenshots, `gpu2d_quads = ab`)

| # | symptom (raster turns only) | class | excluded causes (proof) | remaining suspect |
|---|---|---|---|---|
| 1 | pause menu: solid flat gray bar, full width, ~32 px tall (≈ 158,158,158) | wrong panel geometry/colour | stale textures (`hdcheck differ 0`); fold blend (over_cover recomputed == walk); stream w/h (host-exact) | layer or element quad realization at N×; split-form interplay |
| 2 | full-width 1–2 px stray horizontal light lines | squeezed quads | stream geometry host-exact incl. 1–3 px strips | rasterization/viewport realization |
| 3 | "PAUSE" title: final glyph E displaced right/up (sheared quad) | per-glyph placement | corner words verified against the flat-word invariant (new checker) | GPU interpolation/fetch, or text-layer tile fetch |
| 4 | tutorial: many label strings at scattered wrong positions at once | piece visibility/placement | drop rule turn-independent at desc level (§3-C); keeps impossible (§3-A) | picture/text-image interplay over raster out |
| 5 | tutorial popups not shown during play; stuck once opened | piece drop/stuck | same as #4 | same as #4 |
| 6 | gameplay: thin jagged diagonal + white speckle chain | squeezed/mis-transformed element | stream host-exact; room skips: none logged | realization |

## 3. What is proven NOT to be the cause

- **(A) clear/stale — DISPROVEN.** `gl2d_stack.hlsl` computes and stores every output pixel
  unconditionally each dispatch (split form `K + 1 + F×254` and direct form); the dispatch covers the
  whole out screen (`gl2d_switch.c:873`); fold-atlas targets are cleared per replay. And a raster
  compose can never leave stale kept dots behind: `dirty2d.c` gates every keep on `clean`, and
  `compose2d_deko3d.c`'s `clean` explicitly excludes `gl_done` engines ("not the raster path's").
- **(B) vertex geometry / fold algebra — DISPROVEN as an encoding bug.** The new host classes
  (non-square boxes and images, wide panel strips, tall labels, fractional and negative places)
  run the real stream (`render2d.c`) against the per-pixel reference fold **pixel-exact** — 225
  fuzzed frames + 4 scripted popup frames. A new corner checker validates every vertex's
  `POS_X/POS_Y/U/V` against the flat words' invariant (the surface the first fuzz could not see).
- **(C) drop rule — turn-dependence DISPROVEN.** `write_desc`'s shown rule
  (`khdays_quads2d_element_shown`, iw/ih zeroed via `khdays_hd_nx_holds`) depends only on the
  frame's records and the HD table — never on which compose takes the frame. An element drops or
  shows identically on both turns. Piece-level visibility (KES_HUD etc.) lives in the picture pass,
  which §2 #4/#5 still points at.
- Fold blends recomputed equal to the walk: `over_cover (InvDstAlpha, One)` topmost-first ==
  `r += through*a*C; through *= 1-a`; `replace` == the sprite fold's topmost wins. (The earlier
  over_premult inversion — the 18:43 white/black boxes — is already fixed and not recurring.)
- Replay draw state reviewed coherent: per-record viewport/scissor land in the right atlas block
  (atlas verified 8×H blocks), attrib offsets match the vertex words, index blocks 1:1 with vertex
  blocks, `sprites_at` reset per replay, buffer data copied (no aliasing), draws/binds caps not
  reached (≤7 draws + stack per replay vs MAX_DRAWS 12 / BINDS 16), no `skip_draw` fired in either
  log. One latent hazard fixed on this branch: the element block overwrote the shared
  `DkVtxBufferState.stride` without restoring the sprites' 60-byte stride (dormant only while
  elements draw last) — the sprite block now restores it every time.
- Desc word layout checked against the shaders' magic indices (KD_ELEMENTS 897 / KD_LEFT_OUT 898 /
  KHDAYS_DESC_WORDS 899): match.
- `GL2D_TEXT_PROBE`/`GL2D_HD_DIAG`/codegen guards in `gl2d_text.frag` are inert in field builds
  (`GL2D_NO_HD` renders HD-replaced tiles at DS quality by documented design).

## 4. Fix + proof (this branch)

1. **`gpu2d_pics` gate** (`quads2d_plan.h`'s `khdays_quads2d_pics`, settings `gpu2d_pics =
   off|on|ab`, default off): picture-bearing frames enter the raster path only when the flag lifts
   the quarantine — `on` always, `ab` in the quads path's own turn only (the Gate-5 A/B lever).
   `khdays_quads2d_can` now takes `picture` and `pics_ok` separately, so the verdict lives in one
   place (the plan) and is host-testable.
2. **The fuzz gap closed** (`tools/tests/quads2d_test.c`): the first fuzz only generated square
   boxes and square images and never read the corner words — the entire placement/shear surface was
   invisible to it, which is exactly why 224 host frames passed while hardware broke. Now: w/h and
   iw/ih independent, panel strips, tall labels, KES_FINE records, a per-corner invariant check,
   and a scripted popup/drop/update sequence (the stuck-popup class: any quad kept from the frame
   before is a count mismatch).
3. **Sabotage 5 and 6 added** (the gate's ab never keeping pictures out; the corners' x/y
   transposed — a bug class the folds cannot see).
4. **Instrumentation** behind `hd_2d_dump = on`: `gpu2d dump:` lines log the first 8 raster takes'
   element records (slot, place, size, image, iw/ih, shown/DROPPED) plus the gate's verdict — the
   next run's log ties each corrupted pixel class to its record's geometry.

### Host test + sabotage results

Build (host `cc`, no GPU, no game data):

```
cc -std=c11 -O2 -ffp-contract=off -I port -I port/host/switch -I port/host/switch/gl2d \
   -o /tmp/quads2d_test tools/tests/quads2d_test.c port/host/switch/gl2d/compose_host.c \
   port/host/switch/gl2d/gl2d_state.c port/host/switch/gl2d/render2d.c \
   port/host/switch/gl2d/eval_element.c && /tmp/quads2d_test
```

- clean build: **PASS**, exit 0 — `folds: 225 fuzzed frames exact`, `popup/drop: 4 scripted frames
  judged`, every corner word on the invariant.
- `-DQUADS2D_SABOTAGE`: **FAIL**, exit 1 — six bugs, each caught by its own part in one run:
  (1) ab lever → `khdays_quads2d_active(2, turn, 1) == turn`; (2) coverage → the picture/kind
  fixed cases and 4000 fuzzed descs; (3) fallback inverted → the shown-decision fuzz + quads
  counts; (4) IMAGE/IW swap → fold diffs (`frame 7 b0 (14,77,1,0): got 0000ffff want 80fafaf2`);
  (5) pics gate → `khdays_quads2d_pics(2, turn) == turn`; (6) corner transposition → `frame 2: 8
  corner words off the flat words' invariant` (the folds alone would never see this).

## 5. Why the first fuzz passed 224 frames while hardware broke

The old part-4 model read only the flat words (SLOT/X/Y/W/H/IMAGE/IW/IH) and generated only square
boxes (`KE_W == KE_H`) with square 8×8 images — no `KES_FINE`, no w/h or iw/ih transposition
sensitivity, no corner words. It proved the *fold algebra* for the shapes it generated; placement,
shear and squeeze classes were outside its universe. The hardware defects live in classes it never
emitted (fractional/non-square label and panel geometry, piece placement). The new fuzz generates
those classes and additionally verifies the corner words — they pass on the host too, which is what
narrows the fault to GPU realization (§2).

## 6. Why the raster halves measured slower (22:45 windows)

Window pairs (`gpu2d off` 8.70/12.63/13.51 ms vs `on` 18.55/18.10 ms, fewer composes timed per 300:
197/259 vs ~300):

1. **Raster turns are always whole composes.** `clean` excludes `gl_done` engines, so
   `hd_2d_reuse`/`hd_2d_dirty` kept-dot reuse only ever serves compute turns; every raster frame
   recomposes every dot of both engines.
2. **Per-record draw overhead.** Each element record is one `DrawIndexed` with full state binds
   (blend, viewport, scissor) around it — up to 128 draws per engine on Tegra, where small draws
   are bind-bound.
3. **Fold atlas cost.** Eight screen-sized blocks cleared, rendered and read back by the stack at
   N× every raster frame.
4. The quads/text passes and the picture pass still run over raster outs (unchanged work).

## 7. Expected A/B log lines (Gate 5)

With `gpu2d_quads = ab`, `gpu2d_pics = ab`, `hd_2d_dump = on`:

```
settings: ... gpu2d_quads=ab gpu2d_pics=ab ... hd_2d_dump=on ...
gpu2d: an engine composed by the raster path -- quads instead of the per-pixel walk (said once)
gpu2d dump: take 1 engine 0 scale 4 picture 1 pics_ok 1 elements 33
gpu2d dump:   rec 0 slot 040 at 12.0,8.0 96.0x8.0 image 12 96x8 shown
gpu2d dump:   rec 1 slot 001 at -232.0,96.0 256.0x104.0 image 7 256x104 shown
gpu2d dump:   rec 2 slot 041 at 48.0,44.0 160.0x88.0 image 0 0x0 DROPPED
gpu2d: ... gpu2d_quads ab turn ...   (the gpu2d: timing line's turn marks)
```

Reading: on the turn where `pics_ok` flips 0→1, picture frames appear in the dumps and the symptom
scenes change state; `DROPPED` lines name the popup/label records whose images the writer zeroed.
Corrupt pixels that appear while `picture 0 pics_ok 0` (no pictures involved) confirm the plain-
element class and quarantine insufficiency.

## 8. Gate-5 hardware proof plan

1. Build this branch (`scripts/build-switch.sh` under the build lock), SD settings:
   `gpu2d_quads = ab`, `gpu2d_pics = ab`, `hd_2d_dump = on`, everything else as the 22:45 run.
2. Reproduce per scene ≥ 2 full 300-frame turns: pause menu open/close, tutorial popup open/close
   through the menu and during play, a label-heavy HUD moment, one sprite-heavy gameplay stretch.
3. Pull `logs/sd-*.log` + the dump BMPs. Match each symptom class of §2 against the `gpu2d dump:`
   records (the gray bar's row range vs a rec's y/h; the displaced glyph vs its rec's fractional
   place; dropped popups vs `DROPPED`).
4. Bisect the realization with the replay's own ladder: `hd_2d_gl = 5` (layers only), `6` (sprites),
   `7` (elements), `3` (draws alone), `4` (stack alone), `9` (clears), `8` (the self-cycling
   ladder) — one scene each. The mode whose picture still corrupts names the stage.
5. Decision rule:
   - elements-only corrupt with host-exact streams → GPU realization of `gl2d_elements`
     (rasterization/interpolation or driver state) → **shader/driver territory: STOP, flag
     prominently, no shader edits** (the rule for proven shaders and `.dksh`).
   - layers-only corrupt → same for `gl2d_text`/`gl2d_affine` (note `GL2D_NO_HD`'s documented
     DS-quality fallback for HD tiles when judging sharpness vs corruption).
   - clean in every isolated mode, corrupt combined → the interplay over raster outs (quads/text/
     picture passes reading the raster's split form) → continue C-side.
6. Only after a fix passes the same scenes in `ab` may `gpu2d_pics` default change; the picture
   quarantine lifts per the flag, never implicitly.

## 9. Recommendation

- **Playability: `gpu2d_quads = off`.** The compute compose is complete and correct; the raster
  path's faults are not class-excludable with current evidence.
- **No narrower safe scope.** Excluding pictures (already done) is insufficient; excluding all
  elements/labels/panels would remove the path's purpose, and the host proofs show the *classes*
  are not the fault — the realization is.
- **Measurement: `ab` (+ `gpu2d_pics = ab`, `hd_2d_dump = on`)** for Gate 5 only.
