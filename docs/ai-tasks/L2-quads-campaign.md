# L2 — quads, not interpretation: the campaign to 30 fps in the heavy field

Committed 2026-12-01 by the user, after the "what's left" audit: L2 is the only rung with
a measured number in the 30-fps band, and it depends on neither L1 nor the probe. This
file is the campaign; `fix-fps-and-lag.md` keeps the ladder and the history.

## The goal, in numbers

Heavy-field budget (fix-fps-and-lag.md): 2D <= 10, 3D <= 18, picture <= 6, overlap >= 4,
span ~30-33. L2's own slice: the field's 2D from the quads' measured 10.87 toward ~7 (the
layer-above share, below), and the menus from 18.8-21.9 toward ~8 — B2's original target,
the reason bands existed.

Measured today (27 Nov run, HANDOFF 1095): field 2D 17.4 -> 10.87 with fix 4 on; elements
6.4 ms/frame kept in the compose = quad-safe 1.7 + **blocked by a layer above 4.0** +
blocked by a sprite above 0.6. The 4.0 is stage 1's prize.

## What the code does today (anchors, verified 2026-12-01)

- The classifier `quad_kind` (compose2d_deko3d.c:93, the walk at ~:174-270): QUAD_SAFE /
  QUAD_INDEXED elements become quads; QUAD_SPRITE_SLOT, QUAD_LAYER_ABOVE,
  QUAD_SPRITE_ABOVE, QUAD_BLEND, QUAD_WINDOW, QUAD_BRIGHTNESS stay in the compose walk.
  A layer above only blocks when it is not a text layer whose cells under the element are
  all left out (`text_left_out`, :236-240). Blend (:257), window (:260), brightness
  (:263) refuse; those refusals are CORRECT and stay.
- Fix 4's draws (submit, compose2d_deko3d.c:1335-1400): quads2d_fix.comp turns the
  whole-zero "only the 3D" pixels into "the 3D whole"; then the colour draw (the split
  form's K, bits 0-23) and the cover draw (the alpha byte, 1 + F x 254, source factor
  1/255) both pass over the whole list, lowest first. The split image applies where the
  2D walk composed nothing OVER the elements — the bottom of the stack. That is why an
  element with a layer above cannot go there: its content must apply at its slot's
  position in the walk, under whatever sits above. That read IS the band mechanism (B2).
- B2's machinery is all still in the tree, off: `hd_2d_bands` (tree default ON at
  profile_switch.c:118; the CARD runs `off`, the escape hatch taken 30 Nov), the band head
  at BAND_AT 32768 (the four BG slots' blocks as nibbles + each slot's rect), the band
  records in the same QUAD_AT list past the over-picture quads, the band draws = the same
  quads2d.vert/frag reading each slot's range via the vert's `Base` uniform, the
  rect-union clear (quads2d_band_clear.comp), and the compose's band read
  (compose2d.hlsl:167-173, `part` bit 28; compose.h:1139 `kd_element_layer`'s band form).
  The PC never sets bit 28 (binds a dummy 7th image) — the band read has never been
  validated anywhere but the Switch, where it drew nothing.

## Why B2 closed (the failures; HANDOFF 518-555) — L2's entry criteria

1. **Banded content invisible** (the day card's name, popups, portrait; BOTH B2 builds).
   The in-tree bisector (quads2d.frag.glsl:63-73, kind bit 0x80) concluded: no canary
   anywhere the banded content should be -> **the fault is before the fragment stage: the
   draw never ran, or the `Base` load never handed it this record**. The in-tree note
   names "uam's suspected codegen bug" for the vert's std140 `Base` load. The "fixed"
   build (Base uniforms instead of firstVertex semantics, Fragments barrier added) was
   still invisible. NEVER root-caused.
   *(2026-12-01 correction: the bisector's "no canary" observation cannot discriminate
   draw-fault from read-fault — a broken compose band read hides a perfect atlas just as
   well; and the 29 Nov canary evidence is VOID, see the 0b verdict below. The one hard
   fact that stands: the fixed build's screen, the day card's name.)*
2. **The clear still spikes**: worst 804.7 ms at the day card; the rect-only clear is as
   big as the whole-atlas clear when rects are near-full-block. The cost is the rect's
   area in ATLAS texels (bn^2, bn = largest = 5; the 8-block atlas is 1280x7680, ~37 MB,
   allocated at boot regardless of the lever).
3. **A crash at scene 5's first frames** — later CLEARED as not-B2 (HANDOFF 559+). Not an
   entry criterion.

L2 re-opens the band read **only after** 1 and 2 are fixed offline — the user's L2
commitment (2026-12-01) supersedes the old "do not re-propose" note; the closure's
failures are the entry criteria, not something to re-run unchanged.

## Stage -1 (repo prerequisite, no code)

Settle the Dec-1 commit split; land the tree state perf3 represents (span raster3d
reverted — convicted of the green box by the perf3 validation, 2026-12-01). L1 stays
behind `hd_2d_pre3d` (default off on the card) until its bugs are fixed offline (the
`spr` uninit when with_2d==0, the kept-image invalidation thrash, the dots-pass proof
cost). L2 stage-1 work branches from that state. No deploy from this campaign before
then.

## Stage 0 (offline, gates everything; no deploy)

- **0a — DONE offline (2026-12-01; verdict section below)**: the harness is
  `tools/tests/band_exactness.c` (host cc, no game data, no GPU; the build line is in its
  header). It compiles the `KD_ELEMENT_BAND` band form beside `kd_element_layer_walk` on
  synthetic descs — opaque over opaque, 0<a<1 over an opaque index over the layer's own
  colour, see-through when the layer shows nothing, a four-deep stack with an opaque index
  part way down, elements overlapping across slots, the extended palette's slot,
  fractional edges against the rasterizer, the frag's fw-rounded u at the boundaries —
  fed by a CPU emulation of the band draws (the same nine-word QUAD_AT list and head/rect
  words write_desc builds, quads2d.frag's texel and palette algebra, the submit's blend
  state with the rgba8 target's per-draw rounding). The diff separates the algebra from
  the store: a parallel unquantized atlas says whether a deviation is semantic or the
  target's own 8-bit step. `kd_element_band_at`'s PASS_DOTS whole-block "same" test — the
  branch no platform has ever executed — is checked against the walk's own place-to-place
  variation as ground truth.
- **0b — DONE offline (2026-12-01; verdict section below)**: uam's vert codegen is
  ACQUITTED — the `Base` std140 load survives the frontend (TGSI: `UADD TEMP[1],
  CONST[1][0]`), the raw Maxwell bytecode materially differs from a literal-zero fold
  (386 bytes), and the over-picture draws exercise the identical load mechanism
  end-to-end on hardware and render. The "bake per-slot vertex buffers" fallback is
  retired unless the mechanism itself is newly convicted. The offline audit found every
  layer clean (records, upload, submit, compose read algebra); what is missing is a
  measurement the tree already has and that was never recorded on the fixed build:
  band_echo's corner + the corrected-region atlas dump — the first bands-on session's
  protocol, below.
- **0c — the clear change made NO measurable difference (2026-12-01, measured)**: the per-texel
  compute clear was replaced by the hardware's scissored `dkCmdBufClearColorFloat`
  (compose2d_deko3d.c, the band-clear block in `khdays_compose2d_nx_submit`; the ClearBuffers
  method honours the scissor, same pattern as switchgles's `dk_clear.c`; the `nx.band_clear`
  compute shader still loaded, unused). Build clean, NRO md5 a786b4b6a184b03ce2032d54e52bec7c,
  deployed and measured on hardware. **Verdict: the bands-on compose is still ~770-790 ms a frame
  ("7 frames composed, 779.4 ms each"), identical to before the change.** The "a N ms compose"
  number is a GPU-timestamp bracket around the WHOLE submission (band draws + barriers + compose),
  not the clear alone — so the clear was never the bottleneck. **The real cost is the band DRAWS
  (full-block raster passes at bn^2 = 4x with src-over blending, ~5 elements/frame into band
  images) and the full/tiles barriers syncing them to the compute compose.** 0c's premise (the
  clear dominates) was wrong; the change is kept dormant (correct, just not the cost). The
  remaining 0c ideas (atlas at the compose's own N, atlas conditional on the lever) are memory
  opts, not the measured cost either. **The open question is now whether bands are viable at all
  at bn=4 in the heavy field — a structural question, to be answered AFTER the past-the-read
  correctness bug is fixed, not before.**
- **0d — read the pending clean `hd_2d_probe=ab` log first**: the ablation turns rank the
  remaining PRE_EACH costs (elements vs HD tiles vs sprites) and may reorder the L1 rungs
  (2b/2c/2d) against stage 1 — the log is the arbiter, not this file.

## The 0b verdict (2026-12-01, offline): uam acquitted, the evidence base rebuilt

What was done, all offline against the current tree (`build/b2-probe/`):

1. **uam's vert codegen is innocent.** The tree `quads2d.vert.dksh` (md5 `c83dd950`) is
   byte-identical to a fresh container compile of the tree GLSL. The TGSI shows the
   frontend registers the std140 block properly (`DCL CONST[1][0]`, the deko3d slot-0
   -> CB1 mapping) and keeps the read (`UADD TEMP[1].x, CONST[1][0].xxxx`). A variant
   with `base._rec` folded to a literal 0 compiles to 386 differing bytes — the load is
   really emitted. The known uam idiv bug (`scripts/spirv-exact-idiv.py`) does not
   apply: `v / 6u` / `v % 6u` are divisions by a constant, which uam lowers exactly
   (multiply-high). And the decisive asymmetry argument: the over-picture draws run the
   SAME vert shader, the SAME slot-0 vertex UBO bind (extents at `AT_BAND_BASE(8)`), the
   SAME list — and render correctly on hardware. A misloading `Base` breaks them too.
   Fallback (baked vertex buffers) retired.
2. **The 29 Nov canary run's evidence is VOID — that build's queue faulted.** The
   `[b197:8e2] = 0x07ab098c` CB method error is a band-UBO address in the OLD
   non-0x100-aligned layout (the "29-Nov-night fix" realigned every band uniform onto
   its own 0x100 page — that is what `AT_BAND`/`AT_BAND_BASE` now encode). The 20:04
   band dumps on disk are all-black with zero canary (measured) — but they were taken by
   the OLD dump path from the wrong region ("rows the content never touched... empty by
   construction", the in-tree comment's own admission), from a channel that died mid-
   frame. band_echo's "read the cleared emptiness" = black with a valid head — which in
   a faulted frame means the CLEAR ran and the draws/compose never got to: exactly what
   a dead queue produces. Note the clear writes `vec4(0.0)` — "cleared emptiness" is
   black; the "atlas full of canary" was the dump staging's `ff00ff` left in rows the
   wrong-region copy never touched.
3. **The fixed build (468d, 30 Nov 17:10/17:24) has exactly one valid observation**:
   the day card's name invisible on screen. band_echo's corner squares were NEVER
   recorded for it, no valid atlas dump exists (the corrected dump region postdates
   those sessions), and both sessions predate the deko3d leak fix (Nov 30 21:15) — the
   scene-5 crash in that session was later cleared as not-B2.
4. **The static audit of the current tree is clean at every layer**: the record build
   (write_desc :744-800 — `at` runs past the over-picture quads, per-slot ranges, lowest
   first), the fixed-buffer upload (:1010-1016 covers `quads_made + bands_made`;
   :1134-1138 the rect/base words on their 0x100 pages), the band-draw submit
   (:1213-1268 — atlas view, block viewport/scissor matching the rect words' folded
   block offset, state bound once, Base bound per draw), and the compose band read
   (`kd_element_band_at`: `px = (x + sub_x) * n`, `py = block*192*n + (row + sub_y)*n`
   — the same algebra the draws' viewport and the head's rect words encode; rect guard,
   premultiplied-over interpretation, and the PASS_DOTS block read all consistent).

**Consequence**: offline root-cause is exhausted without new hardware data, and the
discriminating measurement already exists in the tree — `band_echo` (part bit 29,
`hd_2d_dump`) reads the atlas at each banded slot's rect centre and prints its verdict
as four corner squares; the dump path now copies the true drawn rectangle.

**First bands-on session protocol (fold into the next hardware session, ~5 minutes):**
- `hd_2d_bands=on` + `hd_2d_dump=on`, load the day-10 save, look at the out's
  bottom-right corner FIRST and record the four squares' colours:
  grey = bit 28 clear; red = head N zero; blue = the slot's nibble 0xf (no band);
  cyan = a named block with an empty rect; **black = the compose read works and the
  atlas at the rect centre is cleared emptiness -> the draws did not land**;
  **magenta = the raster-to-compute handoff works -> the fault is past the read**
  (kd_element_band_at's interpretation — 0a's harness then convicts it offline);
  anything else = the atlas itself (the draws' content).
- then the band dumps (now the correct region) — content inside the rect = the draws
  work and only the compose read is suspect; black inside the rect = the draws are
  dead in a clean, non-faulted build (only then reconsider the draw mechanism).

Re-ranked suspects (0a's verdict folded in): (1) the never-recorded corner/dump on the
fixed build (a measurement, not a bug) — `kd_element_band_at`'s core read semantics are
ACQUITTED offline (0a: exact wherever it executes), so a magenta corner now points past
the read to the per-dot branch's known seam or the interpretation of what the compose does
with the read; (2) the draw landing — only if a clean session's corner reads black.

## The 0a verdict (2026-12-01, offline): the band read exact where it runs; the dots branch's guard convicted

All against the current tree, host-compiled, no hardware (`tools/tests/band_exactness.c`):

1. **The core algebra is ACQUITTED.** 115,376 places across the prescribed cases, zero
   semantic faults: with the rgba8 target's per-draw rounding removed, the band form
   reproduces `kd_element_layer_walk` exactly — the record build (nine words, lowest
   first), the head's rect words (the +1 slack reads the clear's zero, which is the walk's
   own `nothing shows`; the guard never excludes a covered texel), the frag's fw-rounded
   u/v (equal to the walk's at every tested boundary, iw/ew included), the extended
   palette route, and the read's place-to-texel algebra: at the composed N equal to the
   atlas' the place asked for is exactly the texel whose centre it is. The two encodings
   (`KD_OPAQUE|BGR555` vs `KD_HD|RGB888` for the through>=1 indexed answer) agree as
   colours.
2. **The rgba8 store's own deviation, measured and bounded.** 3,428 places differ only by
   the target's 8-bit step (worst 3/255 a channel: each partial draw's ±½ quantization,
   unpremultiplied by covers as low as 64/255 when the layer shows nothing — 255/2a a
   channel; stacks compound). At text-like alphas (a >= 128) it is <= 1 and invisible.
   Documented fidelity limit of B2's premultiplied atlas, not a fault.
3. **CONVICTED — the PASS_DOTS branch's guard order.** `kd_element_band_at` returns the
   layer's colour at its rect guard BEFORE the whole-block same-test: the dot whose
   first texel lies outside the rect while its later ones are inside — a rect edge at a
   fractional texel, the common case for fractional element coordinates — never runs the
   test, is left PRE_SAME, and composes once with no element. A <= 1-DS-pixel seam at
   every fractional element's left/top rect edge, the dots pass only, the band form only
   (the walk's own KD_PLACE_USED catches these dots today). 97 such dots in the harness's
   two dots cases. NOT the day-card invisibility (a seam at edges, not whole missing
   content), but a real wrong-pixel bug in the branch no platform has ever executed. Fix
   with stage 1's regen: move the block-overlap test ahead of the place guard in
   compose2d.hlsl (or PRE_EACH any dot whose block intersects the rect while its first
   texel is outside), then re-run the harness to a 0 dots-edge count.
   *(Fixed 2026-12-01 — the same-test before the guard, emptiness the outside reference;
   harness 0 dots-edge. See Stage 1.)*
4. **Latent, measured:** a composition at N=2 against the atlas' N=4 reads a different
   texel at 96/768 places (the place grid 1/scale against the read grid 1/bn). Both
   screens compose at one N today (`khdays_compose2d_nx_largest` makes largest == scale),
   so it sleeps; a future per-screen N must set the read's n to the composed scale or
   keep per-N atlases.

## Stage 1 (the first L2 deploy): band-lite for the four BG slots

The classifier stops refusing QUAD_LAYER_ABOVE only; every other guard unchanged
(sprite-slot, picture records, sprite-above, blend, window, brightness all stay walked —
rare or semantically hard, and the field's 4.0 ms is the prize). Ini lever: `hd_2d_bands`
re-used, default OFF on the card until the validation session passes, ON in the test
build. The full regen chain after any compose.h/compose2d.hlsl edit (the L1 lesson:
build_shaders.py compose2d -> gen-switch-compute.py -> build-switch.sh; the boot log's
`compose2d.comp, N bytes` is the discriminator — old 537088 / L1 730368 / stage 1 = new).

**Offline code done (2026-12-01, pre-hardware; one build):**
- `kd_element_band_at` (compose2d.hlsl): the PASS_DOTS whole-block same-test now runs BEFORE
  the rect guard, the dot's one value loaded as emptiness when its first texel lies outside the
  rect (no stale atlas read; the places outside compose the layer's own colour). The harness's C
  port mirrors it (HLSL 202-271) and `band_exactness` re-runs: **0 dots-edge** (was 97),
  0 faults, 108,956 exact + 3,428 storage exactly as 0a measured — the acceptance's harness item
  is met offline, and a nonzero dots-edge count is the seam's regression signal.
- write_desc (compose2d_deko3d.c): band-lite. The band route takes the layer-above refusals and
  the kind-clean records the kept elements above block; sprite-above, blend, window and
  brightness stay walked, and any slot holding one is barred from banding (the compose's band
  read replaces the whole slot's walk, compose.h kd_element_layer — a walked record in a banded
  slot would be lost). quad_kind runs once a record now (the scan's verdict kept for the routing
  and the quad_sum counters).
- Regen chain run (the dxc 1.9.2609.5 unchanged): compose2d_cs.h and compose2d.comp.glsl
  regenerated, the Switch build clean (tls-check PASS). **Discriminator: compose2d.comp =
  730624 bytes** (old 537088 / L1 730368). khdays.nro 23,082,175 bytes, md5
  d7ee35f2d2b3e6b97a7d08a02c7fd14c — **DEPLOYED to the card 2026-12-01, cmp-identical**
  (the card's previous build kept as `khdays.nro.bak-pre-stage1`, the settings as
  `settings.ini.bak-before-stage1`, the log rotated to `present.log.prev30`).
  `hd_2d_bands=on` + `hd_2d_dump=on` ARMED for the session — the first valid measurement
  of the fixed band pipeline is the 0b protocol below; both off again after it.

Acceptance (a log-reading session, then revert probe/diag flags):
- first, the 0b protocol: band_echo's four corner squares recorded (colour per square)
  + one corrected-region band dump — the verdict writes the next step before any
  further chasing;
- ~~the PASS_DOTS edge-dot seam fixed~~ (DONE offline above: 0 dots-edge) — on hardware only
  confirm `quads_broken` stays 0 and the day card's edges show no seam;
- the day card's name, the popups, the portrait pixel-right (B2's visible failures);
- the field's kept elements 6.4 -> ~2.4 a frame (layer-above ~0) and the heavy-field gpu2d
  under the 2D budget with the L1 rungs' wins stacked;
- the menus' 2D span toward ~8 (B2's original target);
- worst first-banded-frame clear < ~20 ms; no `quads_broken`;
- a 20+ min session with no degradation — which now cannot be blamed on deko3d (the leak
  fix is live in every build since Nov 30 21:15; see T06's status).

## The stage-1 hardware session verdict (2026-12-01, the first valid measurement)

The deployed build (compose2d.comp 730624, md5 d7ee35f2) booted correctly — the log's
`compose2d.comp, 730624 bytes` confirms it. `hd_2d_bands=on` + `hd_2d_dump=on`, the day-10
save. Dumps in the card's `logs/` (the Dec-1 02:24 batch, dump023-028; lower-numbered files
there are stale Nov-29). Both levers reverted to off after.

**The 0b protocol's decisive answer: the corner probe reads MAGENTA on the banded slot.**
Measured from the out.bmp pixels (not a glance): dump026-e1's four corner squares are
slot 0/1/2 = blue (0,0,255 = nibble 0xf, correctly no band) and **slot 3 = magenta
(255,64,255)** — `band_echo` reading real atlas content at the rect centre. Per the protocol,
magenta = the raster-to-compute handoff works, **the fault is past the read**.

What the artifacts prove, layer by layer:
1. **The band DRAWS land.** dump024-e1-s3-band.bmp: the atlas block is full of content (a tall
   panel + a horizontal bar), and where the head names a sub-rect the content fills exactly that
   rect (dump024-e1 head slot 3 = block 7, local-y[188..768); the BMP is 1024x580 and the magenta
   fills it). uam, the Base std140 load, the submit — all acquitted, now by measurement.
2. **The head the compose reads is correct.** dump026-e1-desc: n=4, slot 3 = block 7, a valid
   non-empty rect. The dumped desc is read from the SAME `fixed` GPU buffer the compose reads
   (dump_frame reads `cpu + AT_DESC`), so there is no head race — the head is right.
3. **The compose's own band read returns content** (the magenta corner = `bands.Load` at the
   rect centre returning the atlas' real texel).
4. **And yet the composed screen is entirely black** — dump026-e1-out.bmp has 0 non-black pixels
   outside the corner probe. desc: display=1 (layers), bg_on=15 (all four on), engine_b, KDF_SPLIT
   + KDF_FINE set, **KD_ELEMENTS=10** (so the `kd_element_layer` block is NOT skipped), and
   **bg0_is_3d = false** — so `nothing_shown()` returns false and the dots are NOT marked
   PRE_NOTHING through that path.

**Conclusion:** the draws, the head, and the band read are all correct, and the screen is still
black. The fault is in the compose's verdict/dispatch path AFTER the read — the dots-pass verdict
or the `pre` buffer's cached colour (a dot composed once PRE_SAME with a colour cached while the
band was empty, then not invalidated; or the two_d_same / bit-2 keep path holding a stale black).
0a's harness proved the band read's ALGEBRA exact, so the remaining suspect is the verdict/caching
logic around it, not the read. This is a NEW, narrower suspect than any the campaign had ranked.

**The perf regression is the known, unfixed 0c band-clear cost, now measured on the fixed build:**
the log shows steady composes of ~370 ms and window lines of "7 frames composed, 811.9 ms each
(worst 1020.1)". This fires the moment bands engage (near-full-block rects at bn^2 atlas texels).
It is NOT a new bug from the seam fix or the classifier change — it is 0c's exact target, and it
is why the Switch felt unresponsive. 0c is now a hard prerequisite for any bands-on session.

**Next step:** the past-the-read CORRECTNESS bug is now the priority — the 0c perf premise was
wrong (the clear was never the cost; the band draws + barriers are, and that's a structural
question to revisit only once the content composes correctly). Instrument the dots-pass verdict
for a banded dot — dump the `pre` buffer (or add a one-off log of verdict + cached c6 for the
banded slots' dots) to find where a dot with band content ends up black/a flat box. The `pre`
invalidation on a band content change is the prime suspect: `engine_same`/`two_d_same` may keep a
dot's cached colour across a frame where the band went from empty to full. Both card levers are
off for play; the 0c session's dumps are in the card's logs/ (Dec-1 02:47 batch, dump029-040).

## Stage 2 (conditional: only if the budget still misses <= 10)

Read the quad_sum refuse counters in present.log for the heavy field FIRST — they say
whether anything is left worth converting. Candidates: the sprite-above/sprite-slot
elements (the sprites' from-half-alpha rule the draws do not model, gfx/elements.h
KES_SEMI_SHIFT), and only if a measured need appears, the blend/window/brightness guard
semantics (the hard 20% — default: they stay walked).

## Not promised

60 fps in the heavy field (a 16.6 ms span; post-L2, docked-first, separate campaign).
Bands as a fix for the text layers themselves — the text composes over the band read by
its own priority; the layers' own cost is L1's business.

## CLOSED (2026-12-01, night): the band mechanism is dead; the raster path takes over

The `pre.bin` diagnostic this campaign's verdict called for WAS run (the card's
`logs/dump000-055`); the settings.ini's own words are the closing verdict: "bands-on is
~230-460 ms composes and a black/wrong screen — the mechanism is not viable as-is. off for
good for play." The per-slot band atlas, its per-frame clears and its barriers are
structurally too slow on this GPU, quite apart from the past-the-read correctness bug —
so stage 2 and the blend/window/brightness candidates are not worth their gates.
The field's layer-above elements (the 4.0 ms prize) move to the SwitchGL raster path
instead: the elements' fold accumulated by the raster's own blend into one atlas image
(uam's 8 image units budget it exactly), the stack reading each slot's block — see
docs/ai-tasks/SWITCHGL-progress.md, "1 Dec (night 4)".
