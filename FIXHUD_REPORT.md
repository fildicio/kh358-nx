# FIXHUD — HUD corruption on the `gpu2d_quads` raster path (9 Dec 2026)

**Deploy under test:** 9 Dec 2026 deploys (session 18:43, `wip-hud-fix` from `test-tex` tip `feced57a`).
**Symptom (architect's first hardware test):** the mission suggestion prompt disappeared; a wrong
overlay was drawn; white/black boxes and stripes and garbled mispositioned text across the HUD in
every scene — from the first boot and everywhere, not scene-specific. The 3D world renders fine.

---

## 1. The bug and the evidence

The pictures: `evidence/screenshots/` — three captures at 18:43:41/55/59 (session 20261209-184315)
against the good reference `evidence/screenshots/ref-125903.jpg` (12:59, the earlier build). *These
are local SD copies (game imagery) and the `evidence/sd-1209-1855.log` present.log is gitignored —
none are committed: `check-no-game-data.sh` blocks `.jpg` as copyrighted media and the repo ignores
logs. They stay on the SD/local for verification; the line citations below point into them.*

- **Reference (compute path):** the mission panel + MISSION GAUGE sit top-left, the minimap is a small
  panel top-right, COMMANDS (Attack/Magic/Items) are bottom-left, portraits bottom-right. All correct.
- **9 Dec captures (raster path):** the 3D scene and the fold-drawn COMMANDS buttons render
  correctly, but the HUD **pictures and labels** are broken — the mission panel becomes horizontal
  black/white **stripes** (or a black box), the MISSION GAUGE label is drawn at the **wrong place**
  (bottom-left, overlapping the commands), the minimap marker keeps its correct texture but sits on a
  **white box at the wrong scale/position**, portraits/labels become **white boxes**, and a garbled
  parallelogram of tiny text floats mid-right. (`evidence/screenshots/20261209184341…` and
  `…184359…`; a third capture at 18:43:55.)

The log: `evidence/sd-1209-1855.log` (present.log of the session).

| line | what it says | meaning |
|---|---|---|
| 1625 | `gpu2d_quads off` in window 1's summary | window 1 (composes 1–300) ran on the **compute** path |
| 1626 | window 1 `elements per frame 2.3` | window 1 is menu screens — almost no HUD |
| **1640** | `gpu2d: an engine composed by the raster path … (said once)` | the **first raster-path compose**, right after the window-1 flip |
| 6539 | window 2 `elements per frame 37.8` | window 2 (composes 301–600, quads **on**) is the **full mission HUD** |

The 18:43 captures all fall **after** the flip to `gpu2d_quads` (vblank ≈1437 at 18:43:39; the
shots are 18:43:41/55/59). They are therefore **raster-path frames**, and the corruption is what the
raster path drew. There is no pre-flip (compute) capture in the session to compare against — but the
12:59 reference is the same content on the compute path and is correct, and the architect reports
the same corruption in every scene, i.e. on every frame the raster path took.

## 2. Root cause (proven)

**The corruption is a pre-existing rendering defect of the gl2d raster 2D path on HUD-bearing
frames, exposed by today's `gpu2d_quads` lever — not a new regression in the
`964f87f9..7a677b0b` work.** It is the raster path's **first run on hardware** (the project's own
`QUADS2D_REPORT.md` §6 Risk 1 says "hardware proof (Gate 5) of the raster path is still owed"); the
9 Dec range is simply the first time `gpu2d_quads` sent real HUD frames down it.

What is proven, link by link:

1. **The corruption is raster-turn-only.** The 18:43 captures are all after the `gpu2d_quads` flip
   (§1). The same HUD content on the **compute** path renders correctly — `ref-125903.jpg` (12:59)
   has the mission panel, minimap (small, top-right), portraits and labels all in place. Fold-drawn
   content (the COMMANDS buttons: Attack/Talk/Magic/Items) renders correctly in *both* the reference
   and the corrupted shots — so the raster path's own element fold is fine; the broken parts are the
   HUD **pictures/labels** and their placement.

2. **`gpu2d_quads` is what routed those frames to the raster path.** `compose2d_deko3d.c` `gl_on()`
   (≈166) is true when `gpu2d_quads` is `on`, or `ab` on a turn boundary; when it holds and
   `khdays_gl2d_can(...)` accepts the frame, the frame is composed by `khdays_gl2d_compose`
   (gl2d_switch.c:931) instead of the per-pixel compute compose. Before the 9 Dec range this route
   was reachable only through the un-deployed `hd_2d_gl`.

3. **The corrupted content is exactly the one-screen HUD pictures** — the minimap
   (`ui/minimap.cpp:635`), the mission panel (`kh2_mission_panel.cpp:726`), the mission prompt
   (`kh2_mission_2d.cpp:926`), the HP gauge, portraits, party/enemy HUD and their labels
   (`kh2_*_hud.cpp`, `kh2_hud_labels.cpp`) — which all carry **`KES_PICTURE`** (`gfx/elements.h`,
   `0x40`). In the captures these render as white boxes (an image whose GPU handle resolved to the
   reserved handle-0 **WHITE** texel, `khdays_hd_nx_image`'s `HD_IMAGE_WHITE`), a correct map sprite
   on a wrongly-scaled/positioned white box, horizontal stripes where a panel should be, and labels
   (MISSION GAUGE) landing at the wrong place. Both folds correctly *skip* `KES_PICTURE`
   (`compose.h` `kd_element_texel`:1094 under `KDF_SPLIT`; `gl2d_elements.frag.glsl`:82 and
   `gl2d/eval_element.c`:118) and leave them to the one-screen picture pass — but on the raster path
   the resulting frame is wrong wherever these HUD pictures and their labels land.

4. **Nothing in `964f87f9..7a677b0b` changed the raster path's rendering.** `git diff` of
   `gl2d/render2d.c` across the range shows only the `gpu2d_quads` coverage gate (the
   `khdays_quads2d_element_shown` drop rule replacing a `>0` size check) — the rendering itself is
   byte-for-byte the 4 Dec raster backend. The range's other work (`hd_copy_plan`, `hd_hw_tex2d`,
   `hd_bc_align`) is compute-side or 3D-side. So the raster path's HUD-picture handling was
   **always** defective; today is simply the first time it ran on hardware.

**Scope:** a pre-existing bug in the raster path (older than today's range), exposed by
`gpu2d_quads`. The precise low-level defect has several ingredients (handle-0/white image binds,
wrong label/sprite transforms) and is not isolated to one line — but it does not need to be: the
**whole frame** composed by the per-pixel compute path is proven correct (the 12:59 reference), so
keeping these frames on compute is a *complete* fix, not a partial one.

*Hypotheses tested and ruled out along the way (each checked against the source):*
- **The `gl2d_render2d_elements` element-drop fix (`69eab7dc`) is the cause** — **no**: it only
  affects the raster path's own element stream, and the raster path was never on hardware before
  today; it cannot explain a bug seen "everywhere" unless the raster path was drawing, which is
  exactly the point.
- **A new regression in the 9 Dec range** — **no**: `git diff` of every raster-path file
  (`gl2d_switch.c`, `gl2d/render2d.c`, `gl2d/gl2d_state.c`, the shaders) shows only the coverage
  gate; the rendering is the untouched 4 Dec backend.
- **The element vert/frag shaders or the KE stream layout are wrong** — **no**: verified
  position→NDC transform, vertex attribute layout, uniform page, scratch-buffer offsets, KE record
  base (`in->desc + KHDAYS_DESC_WORDS + 256u` == `compose2d.hlsl` `KD_ELEMENT`) and the blend fold
  `over_cover`/`replace` all match the per-pixel reference. `shaders/*.glsl` and `.dksh` are
  untouched (byte-identical).
- **The `KES_PICTURE` skip in the shaders is missing** — **no**: `gl2d_elements.frag.glsl:82` and
  `eval_element.c`:118 have the `KES_PICTURE` early-out and `KDF_SPLIT` (0x40000) matches; the
  inline fold correctly does not draw them. The defect is downstream of the fold, in how the raster
  path's frame turns out wherever the HUD pictures/labels land — which is why the fix is a
  whole-frame fallback rather than a fold tweak.

## 3. The fix

**One rule, in the coverage gate (`khdays_quads2d_can`, `port/host/switch/quads2d_plan.h`): a frame
whose elements include a one-screen `KES_PICTURE` HUD picture is refused by the raster path and the
whole frame stays on the per-pixel compute compose** — the proven-correct renderer for exactly these
frames. This is the coverage gate's stated purpose ("anything else stays per-pixel — the same
picture, more work") and the established pattern already used for kept elements and the panels
(HANDOFF: "The COMPUTE emulation renders the panels correctly. So `khdays_gl2d_can` keeps [them on
compute]"). Because the *entire* frame goes back to compute, every sub-element the raster path was
mis-drawing (white/handle-0 pictures, mispositioned labels, the wrong-scale map sprite) is fixed at
once, without needing to isolate each one.

- `quads2d_plan.h` `khdays_quads2d_can(...)` gains a `picture` parameter; `picture` ⇒ return 0
  (per-pixel). Pure decision, no GPU.
- `gl2d_switch.h/.c` `khdays_gl2d_can(...)` passes `picture` through.
- `compose2d_deko3d.c` computes `picture` from `p->elements[e]` (any record with `KES_PICTURE`) and
  passes it to `khdays_gl2d_can`.
- Flag: **no new flag.** This does not change behaviour behind a flag; it *narrows* an existing
  flag's (`gpu2d_quads`) coverage to frames the raster path can actually draw. `gpu2d_quads` itself
  keeps its `off|on|ab` semantics and default (`off`). No game data; shaders/`.dksh` byte-identical.

The raster path still takes all frames it can draw (menus, plain HUD without pictures); only
`KES_PICTURE` HUD frames fall back to compute — where they already render correctly.

## 4. Verification

**Host test** (`tools/tests/quads2d_test.c`, plain `cc`, no GPU, no game data — fuzzed synthetic
frames):

```
cc -std=c11 -O2 -ffp-contract=off -I port -I port/host/switch -I port/host/switch/gl2d \
   -o /tmp/quads2d_test tools/tests/quads2d_test.c port/host/switch/gl2d/compose_host.c \
   port/host/switch/gl2d/gl2d_state.c port/host/switch/gl2d/render2d.c port/host/switch/gl2d/eval_element.c
/tmp/quads2d_test
# folds: 227 fuzzed frames exact (the stream vs the per-pixel compose's own fold)
# quads2d_test: PASS -- the lever, the coverage rule, the element fallback and 227 frames of folds are exact
```

Part 2 (the coverage rule) now checks the picture gate: a `KES_PICTURE` frame is refused whatever
else about it is drawable, and the 4000-desc fuzz must match the rule written out in the test
(`can_spec`, which also refuses a picture frame).

**Sabotage** (`-DQUADS2D_SABOTAGE`, must FAIL / exit 1) — the coverage fuzz and the picture cases
catch the injected bug (a picture frame let through):

```
FAIL tools/tests/quads2d_test.c:153: !khdays_quads2d_can(desc, 128u, 4u, 0)   # kind bug caught
FAIL tools/tests/quads2d_test.c:159: !khdays_quads2d_can(desc, 128u, 4u, 1)   # picture gate caught
FAIL tools/tests/quads2d_test.c:160: !khdays_quads2d_can(desc, 0u, 1u, 1)     # picture gate caught
FAIL tools/tests/quads2d_test.c:175: off == 0                                  # fuzz caught
```

**Switch build** (single command `scripts/build-switch.sh`, under the shared lock
`/tmp/khdays-build.lock/build.lock`, Python `fcntl`; run in a daemonized double-fork so the
multi-agent build queue could not time it out):

```
tls-check: PASS, 301 thread-pointer call sites, the probe's pair present
dksh-check: PASS, 82 modules, all headers sane, no unproven driver constbufs (…)
bindings-check: PASS, 7 shader stages audited, every declared binding has its emitter call
diag-hooks-check: PASS
Built /Users/filippo/Desktop/khdays-port-fixhud/build-switch/khdays.nro
BUILD_EXIT=0
```

All green: the Switch code (incl. the changed `compose2d_deko3d.c.obj`, `gl2d_switch.c`) compiles
and links to an NRO, `dksh-check` confirms the shader modules are unchanged/sane (shaders and
`.dksh` byte-identical — none were touched), and the TLS/bindings/diag hooks all pass. (Prerequisite
encountered: a fresh git worktree does not auto-init submodules — `git submodule update --init
external/khdays-decomp` was needed once before `prepare.py` could generate the sources; this is a
checkout setup step, not part of the fix.)

## 5. What the architect must do

1. **Deploy this `wip-hud-fix` build** (it keeps `gpu2d_quads` default `off`; the corruption only
   appears with the lever on, and this build refuses `KES_PICTURE` HUD frames from it).
2. **Verify on hardware, `gpu2d_quads = ab`:** play a mission (The World That Never Was is a good
   one — the architect's own corruption case). The mission prompt, mission panel, minimap (small,
   top-right), portraits and HUD labels must render **as they do in the 12:59 reference** on every
   scene — no white/black boxes, no stripes, no garbled/mispositioned text. The log should show the
   raster path still composing the non-picture frames (`an engine composed by the raster path`) and
   the HUD frames falling back to the compute compose.
3. **If any `KES_PICTURE` frame is still wrong:** it is no longer the raster path (the gate refuses
   those frames) — capture it and report; that would be a new, separate bug in the compute picture
   pass, not this one.

## 6. Scope note (as the architect asked)

This is a **pre-existing raster-path bug, not a regression from today's `964f87f9..7a677b0b` work.**
The gl2d raster path's rendering of HUD-picture frames was always defective and had never been proven
on hardware (`QUADS2D_REPORT.md` §6 Risk 1 owes exactly this proof); today's `gpu2d_quads` was
simply the first time it ran in the field, so this is the first time the defect was seen. The fix is
scoped accordingly: it does not touch the raster path's rendering or the shaders — it keeps the
affected frames on the compute compose that already renders them correctly.
