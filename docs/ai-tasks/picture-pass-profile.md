# Picture pass profile (step 0: measured before any cut)

Task: cut the PICTURE PASS (onescreen_switch.c / onescreen_deko3d.c) GPU time without changing
one output pixel, behind `pic_fast = off|on|ab`. This is the "before" record.

**Honesty about the evidence**: the raw logs the plan names (`logs/sd-1213-run*.log`) are NOT in
this worktree (no `logs/` directory exists here; only `evidence/mimo.log` and
`evidence/stall-confirm.md` reached it). The numbers below are the medians those logs produced,
recorded verbatim in `docs/ai-tasks/3d-profile.md` (source: `evidence/run-1211-baseline-460mhz.log`,
543 windows x 300 frames, stock 460 MHz, gpu2d_partial off, and `evidence/run-1213-partial-on.log`)
and in `PIC_REPORT.md`'s 10 Dec hardware bisect, plus the code's own structure. Where a number is
quoted rather than re-measured here it says "(recorded)".

## What the picture pass is

One compute pass that fills the one-screen picture the present shows: every output texel walks
its tile's shape list (port/gfx/onescreen.h's `ko_pixel` walk -- the same source the generated
`onescreen.comp` compiles), sampling the composed 2D screens, the 3D's finished image, the text
textures, the picture backdrop and the image slots, blending shapes over the ground. The window
thread (onescreen_switch.c `hd_frame`) prepares the lists, submits 2D + 3D + this pass, then
presents the picture scaled to the display.

## Where the time goes

| Item | Number | Source |
|---|---|---|
| picture pass GPU time | **10.80 ms/frame median, 23.35 max** (recorded) | `pic: the GPU's own time for the picture` (3d-profile.md) |
| same, in the 10 Dec bisect with every rest tile on the generated shader | 9-11 ms (recorded) | PIC_REPORT.md fix 3 |
| same, when the slim rest shader drew those tiles (buggy draw) | **4.8 ms** (recorded) | PIC_REPORT.md fix 3 |
| output size | columns*scale x 192*scale RGBA8; scale 3 (settings-1129-2040.ini `hd_scale = 3`), ~= 1278x576 ~= 0.74 M texels, 2.8 MB written | onescreen_deko3d.c `op.width/height`, `image_layout(RGBA8_Unorm, MAX_COLUMNS*largest, H*largest)` |
| tiles a picture | ~1032: lean 530 / walk 210 / rest 292 (recorded) | `pic:` windows, `buckets:` line |
| texels' logical overdraw | every texel walks its whole tile's shape list (piece lists), 1 texture sample + blend per shape hit, taps per shape with force/weight/mirror/repeat; the ground read per texel (flat backdrop word, or the 3D finish: color3d + attr3d) | gfx/onescreen.h `ko_pixel`, onescreen_deko3d.c dispatch |
| texture formats | picture RGBA8_Unorm; the 2D images the shapes sample (compose2d, at hd_2d_scale = 2); 3D colour + attr (`R32_Uint` class) at hd_3d scale; text textures 2 slots; backdrop RGBA8 | onescreen_deko3d.c `describe()`, compose2d/raster3d image layouts |
| blending | per shape, inside the walk (over/under/see-through ordering, `ko_mix`/`ko_weight`) -- no framebuffer overdraw: each texel is written once, by exactly one dispatch | gfx/onescreen.h |
| dispatch count | 1 (unsplit full-window fallback) or up to 4 (lean, walk, slim rest, generated rest); disjoint tiles, **no barrier between them**; each 8x8 group covers its tile exactly (no partial groups) | onescreen_deko3d.c `khdays_onescreen_nx_draw` |
| barriers / fences | 1 barrier after the dispatch (`DkBarrier_Full` + L2 invalidate, for the present to read the picture), 1 before it (`DkBarrier_None` or `DkBarrier_Full` when a backdrop upload precedes; always invalidates shader/descriptor/image/L2); GPU-side fence waits on the 2D's and 3D's fences before the dispatch, and on the slot's present-done before overwriting it | same |
| readback / copy | 32-byte timestamp readback per picture (2 counter reports, read after the fence wait); backdrop upload (copy buffer -> image) only when the backdrop changed; the picture's shape/key/piece lists + 3 param copies are CPU-side memcpys | same |
| display vs internal | the pass draws the **internal** size (columns*scale x 192*scale, scale 3 ~= 1278x576), NOT display size; the present scales it to 720p handheld / 1080p docked (fsr). The picture buffer is allocated at `hd_largest()` (docked's 5x) but the dispatch covers only columns*scale | onescreen_switch.c `hd_frame`, `khdays_present_one_gpu` |
| what already skips work | `frame_skip` drops ~32% of pictures (recorded); `gpu3d_trim` keeps the whole picture when every input is byte-identical to the kept frame's (onescreen_switch.c CUT3D block); 0-tile buckets are not dispatched | 3d-profile.md, code |

## Ranked causes (with the numbers that rank them)

1. **The generated walk shader (`onescreen.comp`) on the walk + rest tiles** (~500 of 1032 tiles,
   the expensive class): its per-group ~10 KB shared memory, barriers and spills hold down
   occupancy (pic_fast.h, PIC_REPORT.md). The 10 Dec bisect measures exactly this: the same
   picture 4.8 ms when the slim `onescreen_rest.comp` draws the piece-free rest tiles vs 9-11 ms
   when they are routed back to the generated shader (recorded) -- **~4-6 ms of the 10.8**. This
   is why `pic_fast` exists; its coverage is limited by *correctness*, not by code: KOF_LOWER /
   KOF_3D / unnamed-flag / KOF_IMAGE tiles, animated pictures' tiles and any tile a piece can
   reach stay on the generated shader (the 9-11 Dec hardware bug classes).
2. **Per-texel walk length** (list depth x taps x samples over ~0.74 M texels): even the slim
   does one sample + blend per shape hit plus the ground read. The lean bucket (530 tiles, one
   shape or none) is already on a cheap shader; the cost lives in tiles with stacked HUD shapes.
3. **The walk bucket** (210 tiles: shrunk/keyed/faded field-HUD shapes, `onescreen_walk.comp`):
   cheaper than the generated walk, still per-texel taps.
4. **Sync and copies**: one Full barrier + L2 invalidate + 32 B readback + occasional backdrop
   upload are small next to the dispatches; the fence waits run GPU-side (they do not sit in the
   `pic:` stamp window). Not where the 10 ms is.

## Which cuts need a SHADER edit and which are host-side

Host-side (no shader rebuild; implementable and testable in this worktree):
- **ab measurement plumbing**: `pic_fast = ab` must turn with the shared `lever_turn` gate in
  compose2d_deko3d.c and the `pic:` line must name the window that JUST ran (the AB LESSON).
  Without it a hardware ab run compares unlabelled or frozen windows. (This task's step 2.)
- **Keeping pixels / partial pictures (dirty tiles)**: ruled OUT by measurement -- every texel
  reads its ground (the 3D's finished texel / backdrop) before the walk, so whenever the 3D is
  redrawn every tile's input moved; the saving would land exactly where the cost is not (still
  frames), which `gpu3d_trim`'s whole-picture keep already covers. The GHOSTLESSON's kept-pixel
  price (a vanishing/moving box test per path) would buy nothing here.
- **Hidden-shape culling of the tile lists**: ruled OUT -- a shape's opacity is its *sampled
  texels'* alpha (the composed 2D screen lives on the GPU); the CPU cannot know what covers
  what, so any such cull can drop a visible shape (the ghost class again).

Needs hardware (declared, NOT implemented here):
- **Barrier/fence trims**: the post-dispatch `DkBarrier_Full` + L2 invalidate and the pre-dispatch
  L2 invalidate could be lighter (e.g. waiting fewer stages), but a wrong barrier reads stale
  pictures -- exactly the ghost class -- and this worktree cannot observe GPU pixels. Expected
  saving: small (the stamps exclude the fences). Marked **needs hardware**.
- **Slim rest coverage extensions** (animated tiles on the flat-ground params, KOF_LOWER tiles,
  KOF_IMAGE tiles): would save part of cause 1's remaining 4-6 ms, but each of these classes is a
  past hardware bug (wrong screen, smear, images drawn as nothing) and the fuzz does not prove
  them (source_at / ko_x3d / ko_backdrop stubbed). **Needs hardware** first (the `pic_flags:`
  line names the blockers per bit), then possibly a shader fix -- the architect rebuilds shaders
  only then.

Shader edit needed now: **none**. The remaining GPU-work cuts are the slim shader's *coverage*
(routing, host-side) around an already-built shader, and they need hardware evidence before the
routing moves. Everything implementable in this worktree is host-side.

## What step 2 implements (from this ranking)

1. `pic_fast = ab` on the `++lever_turn` gate + the just-ran label + a grep-check test
   (tools/tests/pic_ab_check.sh) -- the measurement every later cut is judged by.
2. Any further host-side cut the pass still offers that survives "byte-identical when off" and a
   host test (see the final PIC2_REPORT.md for what was taken and what was refused).
