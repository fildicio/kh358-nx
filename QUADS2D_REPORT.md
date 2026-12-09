# QUADS2D — the 2D as textured quads (`gpu2d_quads`) — report

Worktree `khdays-port-quads`, branch `wip-quads2d` (from test-tex `964f87f9`). This axis replaces
the per-pixel compute walk of the DS 2D (`port/gfx/compose.h`'s `kd_pixel`, the `compose2d` shader)
with **textured quads through the GPU rasterizer** — one quad a BG layer, a sprite, an element —
behind a new settings.ini lever `gpu2d_quads = off|on|ab` (default **off**; the per-pixel path
stays the fallback and must give the same picture). It is the rasterization/quads axis only: the
texture-unit HD reads (`hd_hw_tex2d`, HWTEX2D_REPORT.md) are a concurrent agent's axis and are
neither done nor blocked here.

## 1. Measurement note — where the 2D's time goes

The plan's own probes already answered this (HANDOFF.md's tables, `hd_2d_probe` ab `6ff1123d` and
`hd_bench` `682fcaaf`, field, standing still):

| 2D compose piece | cost | source |
|---|---|---|
| 2D whole (per-pixel) | **17.4–21.4 ms** | probe + bench rows |
| without the elements' fold | **−6.8 to −10 ms** | `no elements` rows |
| without the sprite selection | −0.8 to −1.3 ms | `no sprites` rows |
| without HD tile reads | **0** | `no HD tiles` rows |

Conclusions that drove the design:

- **The per-pixel walk dominates, and the elements' fold is half of it.** Every output dot scans
  the elements (up to 128 records) and fetches its desc words again; the bench's biggest single
  2D saving is `no elements −7.06 ms`.
- **HD reads are not the cost** (`no HD tiles 0`) — so this axis needs no new sampling: the gl2d
  fragments read the HD buffer by raw fetches (bit-exact). Sampler-based HD reads are hwtex2d's
  axis and are not part of this one.
- The raster path attacks exactly the right term: quad coverage touches each element's pixels once
  and the rasterizer interpolates placement/uv for free; the fold moves from "every pixel × every
  element" to per-quad raster work plus one lean stack pass.

## 2. Design

**Reuse, not a second pipeline.** The tree already carries the SwitchGL migration's raster 2D
backend (`hd_2d_gl`): the shadow-state + emitter in `port/host/switch/gl2d/` (render2d.c's quad
streams per render2d.h's contracts, eval_*.c the offline models), driven by
`port/host/switch/gl2d_switch.c`, taken by `compose2d_deko3d.c`'s raster take when `gl_on()`.
`gpu2d_quads` is the **contract's own lever over that same take** — no parallel backend. The
decision logic is extracted into a pure header, `port/host/switch/quads2d_plan.h` (pic_fast.h's
pattern), which production and the host test share.

**The lever** (`quads2d_plan.h`, wired at `compose2d_deko3d.c`'s `gl_on()`):

- `off` (default): the per-pixel compute compose — the fallback, complete and untouched.
- `on`: the quads path every frame `khdays_quads2d_can`'s coverage allows.
- `ab`: the two in turn, each turn 300 composes (the shared `lever_turn` counter's own cadence),
  each timed in the 300-compose `gpu2d:` line. `hd_2d_gl` keeps precedence when set (it is the
  migration's own lever; `gpu2d_quads` decides when `hd_2d_gl = off`).

**Coverage** (`khdays_quads2d_can`, `gl2d_switch.c`'s `khdays_gl2d_can` now delegates to it): a
frame goes to the raster path iff every layer's kind is one the programs draw (NONE/TEXT, the
affine/bitmap kinds, 3D — the stack reads the 3D's own image), ≤ 128 elements (the stream's room),
scale ≤ 4 (the targets' memory). Anything else stays per-pixel — same picture, more work.

**Draw order = the DS's own composition.** Nothing is drawn "in stream order wins": the layers'
targets, the sprites' meta/colour targets (sprite-vs-sprite selection *is* the depth test —
`gl2d_sprite_depth(prio, oam)`, OAM-order ties to the first) and the elements' fold atlas are
assembled by the one stack pass in the DS's priority order (`kd_compose`'s algebra;
`gl2d_stack.hlsl` / `eval_stack.c`). Mapping of the plan's named cases, per render2d.h's
contracts:

- **Elements** (windows/panels/HUD): folded into their slot's colour (`GL2D_EV_*` stream,
  `eval_element.c`'s mirror of `kd_element_layer`'s through-weighted accumulation and
  `kd_element_sprites`' half-alpha/semi rules). The DS's "topmost of a slot first" order is the
  records' own order.
- **Mosaic**: `GL2D_TU_MOSAIC` (text/affine/bitmaps snap every dot; `KDL_MOSAIC`'s 5+5 bits) and
  `GL2D_AU_FLAGS`' own mosaic bits — the fragments snap as `kd_layer` does.
- **Affine/bitmap layers**: program 2 (`GL2D_AU_*`: reference point, matrix, wrap, the bitmap
  forms' offsets).
- **See-through (半透明) and blend**: the stack's own words (`u[GL2D_SU_BLEND_*]`, `KDF_WINDOW_*`)
  drive `kd_through`/`kd_mix*`; the fold's `through` weights come from the element alphas.
- **Windows**: the sprite window bit rides the meta target's A (the mode-2 window pass writes it
  alone); the stack answers `kd_mask` from it.

**The fallback (unheld images).** When an element's image is not in the HD buffer
(`khdays_hd_nx_holds` refuses it), `write_desc` zeroes its `KE_IW/KE_IH`; the per-pixel walk draws
it transparent — never another's texels (`kd_element_texel`'s `iw == 0` guard). The quads path now
keeps such elements out of the quad stream (`khdays_quads2d_element_shown`, called by
`render2d.c`) — semantics-identical (the fold `continue`s on a zero texel, and the proven
fragment still carries its own `iw == 0` discard). Unchanged shaders: no `.dksh` was regenerated
and none of the `.glsl` was edited.

## 3. What is done

| file | change |
|---|---|
| `port/host/switch/quads2d_plan.h` | **new** — the pure decisions: `khdays_quads2d_active` (off/on/ab + ready), `khdays_quads2d_next_turn` (300-frame turn boundary), `khdays_quads2d_can` (coverage), `khdays_quads2d_element_shown` (the fallback rule) + `QUADS2D_SABOTAGE` hooks |
| `port/host/switch/compose2d_deko3d.c` | `gl_on()` consults `gpu2d_quads` via the header when `hd_2d_gl` is off; `gpu2d_quads == 2` joins the ab-turn condition; the 300-compose `gpu2d:` line gains `gpu2d_quads %s`; the said-once line names the quads path |
| `port/host/switch/gl2d_switch.c` | `khdays_gl2d_can` delegates to `khdays_quads2d_can` (one rule, shared with the test) |
| `port/host/switch/gl2d/render2d.c` | the element stream uses `khdays_quads2d_element_shown` (unheld elements out of the stream); `QUADS2D_SABOTAGE`'s encoding bug |
| `port/host/switch/include/switch_sys.h` | `gpu2d_quads` field |
| `port/host/switch/profile_switch.c` | parse `off\|on\|ab` (default 0), the settings_default_file text, the settings log line's `gpu2d_quads=%s` |
| `tools/tests/quads2d_test.c` | **new** — the host test (below) |

No game data, no `.dksh`/`.glsl` shader changes, HANDOFF.md untouched.

## 4. Tests — `tools/tests/quads2d_test.c` (host, no GPU, no game data)

Build lines are in the file's header comment (compose_host.c + gl2d_state.c + render2d.c +
eval_element.c, `-ffp-contract=off`). Four parts; fuzz is a fixed-seed xorshift32.

| part | what | numbers | result |
|---|---|---|---|
| 1 lever | off/on/ab + never without ready; ab's turns over 1200 composes | 1200 frames, 4 flips, 600 on | PASS |
| 2 coverage | fixed edges (128/129, 4/5, KDK_3D vs above, flags≠kind) + fuzzed descs vs the rule written out in the test | 8 + 4000 | PASS |
| 3 fallback | the shown rule fixed cases + fuzzed (iw/ih/ew/eh) vs the rule written out in the test | 6 + 2000 | PASS |
| 4 folds | 240 fuzzed frames (elements over layer+sprite slots: graded-alpha direct accumulation, indexed opaque, ext-palette form, semi modes, `KES_PICTURE`×`KDF_SPLIT`, unheld among shown; x/y on the half-dot grid incl. negatives, 1x/2x/3x) through the real `gl2d_render2d_elements` stream and `eval_element`'s replay vs `khdays_gfx_compose_host_element_fold`/`_element_sprites_fold`, every (dot, fx, fy) of ~96 dots a frame | 224 frames with quads judged (16 had nothing shown), pixel-exact | PASS |

`quads2d_test: PASS` exit 0. **Sabotage** (`-DQUADS2D_SABOTAGE`, one build, four deliberate bugs,
each a part's own to catch) exits 1 with 312 mismatches: (1) ab stuck on the quads path → part 1;
(2) a layer kind the programs do not draw let through → part 2; (3) the fallback rule inverted →
part 3 and part 4's quads count (221 frames' `N quads, M shown per the rule`); (4) the element
stream's image/width words swapped — the plan's box-vs-image encoding bug class → part 4's
pixel-exact folds. Kept in-bounds deliberately: a corrupted image *index* would fault the offline
model outright instead of failing its diff.

## 5. Expected `gpu2d:` log lines (the on-console A/B)

With `gpu2d_quads = ab`, every 300 composes:

- `gpu2d: ... gpu2d_split %s, gpu2d_screen_rows %s, gpu2d_hoists %s, gpu2d_empty %s, gpu2d_quads on|off`
  — the flag's state for the turn just timed; **compare the ms numbers between the `on` and `off`
  turns** (the raster take vs the per-pixel walk on the same scenes).
- once per session: `gpu2d: an engine composed by the raster path -- quads instead of the per-pixel
  walk (hd_2d_gl or gpu2d_quads; said once)`.
- at boot: the `settings:` line's `gpu2d_quads=off|on|ab`.

## 6. Risks (stated honestly)

1. **The hardware proof (Gate 5) of the raster path is still owed.** Steps 0–4 are offline PASS
   (`docs/SWITCHGL_MIGRATION.md`'s gate log); hardware was partial: the 3 Dec field page faults
   (`Address: 0x0000000000, Read`) on element-bearing frames, mitigated 4 Dec (the VAO/buffer
   1-based-name off-by-one fix, never-bind-zero guards, the 128 cap), and the `hd_2d_gl = ab` A/B
   armed 3 Dec was **never read back**. `gpu2d_quads` drives that same code — its hardware risk is
   the same one. Mitigation: default off; `ab` is the first thing to run on hardware; `hd_2d_dump =
   on` names a draw if a fault appears (a residual fault is a NEW signature per the 4 Dec analysis).
2. **Float boundary rounding.** The host proofs are bit-exact (`-ffp-contract=off`, dumps via
   element_diff/sprite_diff, fuzz here); the GPU's own interpolation can round a texel boundary
   differently (the migration doc's documented delta territory). The A/B must compare pictures by
   eye, not just timing.
3. **Not covered here**: full-frame sprite selection through `eval_sprite` (Gate 2's own axis,
   `sprite_diff` on dumps), the split-screen/`KES_PICTURE` stack targets (the stack pass's domain,
   Gate 4), and the once-a-dot reuse path (its frames stay per-pixel by design).
4. **Coordination**: this worktree must not absorb `hd_hw_tex2d`'s texture-unit sampling; when that
   lands, the two compose orthogonally (quads' fragments can switch their HD fetch to samplers
   later without touching this lever).

## 7. Merge / deploy steps (for the architect)

1. Merge `wip-quads2d` (this branch's commits) into the integration branch; the flag defaults
   **off** — zero behavior change until it is set.
2. On hardware: `settings.ini` → `gpu2d_quads = ab`; play 10+ minutes through element-heavy
   scenes (field HUD, menus, missions). Read back the log's `gpu2d:` lines: compare the ms pairs
   between turns, confirm the said-once line, and watch for faults (`hd_2d_dump = on` if any).
3. Decision: picture matches + raster turns faster → `gpu2d_quads = on` in the perf build. Picture
   differs (eye the panels/HUD edges) or a fault → leave it off (the fallback is complete) and file
   the signature / the first differing frame (`hd_2d_dump = capture`).
4. Deploy as ever via `scripts/package-switch.sh` → SD (not done from here).
