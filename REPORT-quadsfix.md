# REPORT: pic_quads drew nothing on hardware — root cause, fix, new check

Branch `piecefix`, 15 Dec 2026. Logs examined: `sd-1215-run68-piece-blank.log`,
`sd-1215-run70-quads-blank.log`.

## Symptom

In its `on` windows `pic_quads` blanked the picture (and the screen flickered every 300
frames, the ab flip). The lever's own line admits the draw did nothing:

```
sd-1215-run68-piece-blank.log:214   hd: pic_quads' shaders (picquads.vert 1792, picquads.frag 157184, picquads_bright.comp 1792 bytes) ready
sd-1215-run68-piece-blank.log:4662  pic_quads on window, frames by quads 496 of 517, fallbacks by reason pieces 20, native fade 1, picture GPU ms mean 0.04 (on) vs 13.64 (off)
```

0.04 ms of GPU work per "by quads" frame = the draw runs its vertex stage and rasterises
**zero fragments**. The 20 "pieces" + 1 "native fade" fallbacks drew correctly (they are
the whole compute walk), which is exactly the 300-frame flicker.

## Root cause — the default-cull trap (cited)

`port/host/switch/onescreen_deko3d.c:1994-1995` (pre-fix numbering; the `if (quads_frame)`
draw block): the block bound the **default** rasterizer state —

```c
dkRasterizerStateDefaults(&raster);
dkCmdBufBindRasterizerState(nx.cmdbuf, &raster);
```

— but deko3d.h's `dkRasterizerStateDefaults` sets `cullMode = DkFace_Back`,
`frontFace = DkFrontFace_CCW`, and picquads.vert.glsl:79-82's quads (corners `0 1 2 2 1 3`
into clip space with y flipped) wind the other way. **Every triangle is back-facing and is
culled**: zero fragments, zero error, the picture slot keeps whatever it held (blank), and
the timestamps only see vertex work — 0.04 ms.

This is this tree's own documented trap:

- `port/host/switch/gl2d_switch.c:408-411`: *"the clear quad must land whatever way it
  wound -- the same default-cull trap as the draws below (2 Dec: the targets never cleared
  either)"* — the 2 Dec gl2d campaign died exactly like this: *"every gl2d draw produced no
  fragments, faultlessly"* (scripts/check-dksh.py's docstring).
- Every other quads draw in the tree turns culling off first:
  `compose2d_deko3d.c:3372-3373` and `4301-4302` (the band and quads2d draws),
  `onescreen_deko3d.c:1923-1924` (pic_raster's block — the direct sibling of the pic_quads
  block, same `picquad.vert` vertex pattern), `gl2d_switch.c:410`. The pic_quads block was
  the **only** quad draw without `raster.cullMode = DkFace_None;`.

Two co-defects sat in the same state block (same silent-drop class):

1. **Depth** (`onescreen_deko3d.c:1996`, pre-fix): `dkDepthStencilStateDefaults` enables a
   LESS depth test *with no depth target bound*. Every proven quads block zeroes the state
   instead — *"no depth target: every test off"* (`compose2d_deko3d.c:3375`,
   `onescreen_deko3d.c:1926`).
2. **Blend** (`onescreen_deko3d.c:1998-2002`, pre-fix): the block bound the over-blend
   factors (ONE, INV_SRC_ALPHA) but never *enabled* the blend. `dkColorStateDefaults` leaves
   `blendEnableMask = 0` and `dkBlendStateSetFactors` only stores factors (deko3d.h), so the
   factors were dead state: image records would replace instead of "over" — DESIGN.md 3's
   image stack. Not the blank cause, but provably not what the block's own comment says
   ("the blend is the over"). The missing call is visible in compose2d's working band draw:
   `dkColorStateSetBlendEnable(&color, 0, true)` (`compose2d_deko3d.c:3390`).

## Checklist items eliminated with evidence

- **picquads.vert is not a stub**: its compiled DKSH decodes as 1 vertex program, 9 GPRs,
  control 256 B + code 1536 B = 1792 B, `cb1_sz = 0` (no driver constbuf-1, so the 2 Dec
  cb1 class is not it), and `scripts/check-dksh.py` passes it. Small but real.
- **Render target**: the block binds `nx.picture[slot]` (same image `out->image` hands to
  present) exactly as pic_raster's working block does.
- **Viewport/scissor**: full `params->width × params->height`, not 0. **Draw count**:
  `6u * (quads_count + 1u)`, nonzero by construction (the ground record is always there).
- **Bindings**: vert Base=0 / Params=1, frag Params=0, frag SSBOs shapes=0 keys=1 hd=3
  match the host's bind calls; the Base word is written at AT_QUAD_BASE = `records_at`
  (`onescreen_deko3d.c:1758`), which on quads frames equals `quads_count * 20` (the bin and
  split lists are 0 there) — exactly the config word written at :1726-1727.
- **Barriers**: identical to pic_raster's proven block (Tiles barrier after unbinding the
  targets, Full before the timestamps).
- The passing CPU test was consistent with all this: `tools/tests/pic_quads_test.c` proves
  the *model* right; the bug was the GPU state bound around the draw, which no host test saw.

## Fix (cited)

`port/host/switch/onescreen_deko3d.c:1994-2006` (post-fix), the state sequence now identical
to pic_raster's block + compose2d's band draw:

- `:1995` `raster.cullMode = DkFace_None;` — **the root-cause fix**: cull nothing.
- `:2000` `memset(&depth, 0, sizeof(depth));` — no depth target: every test off.
- `:2004` `dkColorStateSetBlendEnable(&color, 0, true);` — the over-blend actually on.

Nothing else changed. `pic_quads` stays default **off** (profile_switch.c:500's settings.ini
template; the parser only maps an explicit `on`/`ab`).

## The new check that would have caught it

`scripts/check-quad-state.py` — parses `onescreen_deko3d.c`'s `if (quads_frame)` draw block
and asserts the quads draw state contract:

1. `raster.cullMode = DkFace_None;` between `dkRasterizerStateDefaults(&raster);` and
   `dkCmdBufBindRasterizerState` (the default-cull trap);
2. the depth state is `memset` to zero before it is bound, never `dkDepthStencilStateDefaults`;
3. `dkColorStateSetBlendEnable(&color, 0, true);` before the factors bind (factors alone are
   dead state);
4. `DkColorMask_RGBA` write mask before the write state binds.

It runs in the build (`scripts/build-switch.sh`, line after bindings-check:
`quad-state-check: PASS, ...`) and in `tools/tests/pic_quads_test.sh`, which additionally
builds a sabotaged copy every run (the cull override, the depth memset and the blend enable
deleted) and requires the check to FAIL on it.

A sabotage reintroducing the bug (deleting `raster.cullMode = DkFace_None;`) FAILs:

```
$ sed 's/raster\.cullMode = DkFace_None;//' port/host/switch/onescreen_deko3d.c > sab_quads.c
$ python3 scripts/check-quad-state.py sab_quads.c   # exit 1
quad-state-check: FAIL, sab_quads.c
  the quads draw must bind a cull-off rasterizer state (`dkRasterizerStateDefaults(&raster); raster.cullMode = DkFace_None; ... dkCmdBufBindRasterizerState`): the default culls back faces and these quads wind back -- every fragment dropped, silently
  every quads draw in the tree is the reference (compose2d_deko3d.c's bands, pic_raster's block, gl2d_switch.c's clear quad): cull off, depth zeroed, blend on when factors are bound, RGBA writes.
```

## Test output

```
$ sh tools/tests/pic_quads_test.sh
pic_quads_test: 3022848 texels compared, 249 rounded by the per-draw image blend, worst deviation 1 levels (1019904 with images, worst 1)
pic_quads_test: PASS
[... the -DPIC_QUADS_SABOTAGE build's expected FAILs ...]
pic_quads_test: FAIL (148185)
quad-state-check: PASS, pic_quads' draw block: cull off, no depth test, over-blend on, RGBA writes
pic_quads_test.sh: PASS (plain passes, sabotage caught, GPU draw state contract holds)
```

(plain build PASSes, the sabotage build is caught as designed, the state contract holds,
and the state-sabotage copy is caught — the script exits 0 only when all four hold.)

## Build output

```
$ bash scripts/build-switch.sh
...
tls-check: PASS, 305 thread-pointer call sites, the probe's pair present
dksh-check: PASS, 93 modules, all headers sane, no unproven driver constbufs (proven cb1 users: native3d.frag, ...)
bindings-check: PASS, 7 shader stages audited, every declared binding has its emitter call
quad-state-check: PASS, pic_quads' draw block: cull off, no depth test, over-blend on, RGBA writes
Built /Users/filippo/Desktop/khdays-port-piecefix/build-switch/khdays.nro
$ echo $?
0
```

(The first attempt died inside `compose2d_split_hoists_rows*.comp`'s uam compile with no
message — the documented out-of-memory death in `port/switch/CMakeLists.txt`, unrelated to
this change and gone once the Docker VM had memory free. The retry with `JOBS=2` is the run
above: exit 0, all four checks PASS.)
