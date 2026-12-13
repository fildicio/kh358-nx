# pic_slim_anim -- step 0: why the slim shader draws nothing in play, and what would make it safe

(read `evidence/PLAN.md`, `docs/ai-tasks/PLAN-gpu-passes.md` step 2, `docs/ai-tasks/picture-pass-profile.md`,
`PIC_REPORT.md`, `port/host/switch/pic_fast.h`, `port/host/switch/pic_buckets.h`,
`port/host/switch/onescreen_deko3d.c` (the CPU routing), `port/shaders/onescreen.hlsl`,
`port/switch/shaders/onescreen_rest.comp.glsl`, `port/gfx/onescreen.h`)

## 1. Which rule sends an animated picture's piece-free tiles to the generated shader

**pic_fast.h rule (2), the `animated` term of `khdays_pic_rest_full(placed, animated, flagged)` -- and it is a
per-PICTURE fact applied to every rest tile, not a per-tile test.**

- `split_tiles` (onescreen_deko3d.c) computes `animated = params->backdrop_w != 0u && params->animated != 0u`
  once per picture. Every tile that reaches the rest case (not lean, not walk) with `animated != 0` goes to
  the generated sub-bucket whatever its lists say ("rule (2): the picture animates -- every rest tile of it
  is the generated shader's"). `split_slim` therefore stays 0 on those pictures: the 13 Dec evidence's
  "rest 1022 tiles a picture (slim 0 of them), ... animated 1".
- **pic_fold does not send them anywhere**: it only decides whether an animated picture enters `split_tiles`
  at all. With pic_fold on the picture folds into the buckets (lean/walk/rest by class, with pic_buckets.h's
  `khdays_pic_placed` sending any tile a piece can reach to the rest bucket -- rule (1)); with pic_fold off
  the whole picture skips the split (`KHDAYS_PIC_WHY_ANIMATED`) and onescreen.comp draws it unsplit.
- The per-tile tests that DO exist are rules (1) and (3): `placed` (a piece reaches the tile) and `flagged`
  (a listed shape carries a flag bit outside `KHDAYS_PIC_SLIM_FLAGS`). The evidence's
  "blocked to the generated: lower 58.4 image 103.6" is rule (3)'s per-bit histogram; the ~860 remaining
  rest tiles are *inferred* piece-free -- nothing measures "pieces" today, which is what the new counter
  line below fixes.

## 2. The past bug classes (PIC_REPORT.md, git log of pic_fast / hd_pic_split)

| When | Symptom on hardware | Cause | Fix |
|---|---|---|---|
| 9 Dec | a tile drawn **without its pieces**: the atlas's stale region where the piece belongs | the slim has no piece walk (onescreen.comp's per-tile piece lists) | rule (1): a tile any piece can reach is never the slim's (`khdays_pic_placed`) |
| 10 Dec bisect 1 (e3e9febc/21dadb8c) | the tutorial panel **on the wrong screen**, its text overlapping, the mission details' contrast gone | the slim's `backdrop_at` samples the picture bitmap **clamped** (onescreen_rest.comp.glsl:320) while an animated picture's ground is the flat word + piece windows (onescreen.hlsl `animated_at`) -- the artwork smeared over the whole tile | rule (2): animated pictures off the slim (this is the rule pic_slim_anim would lift) |
| 10 Dec bisect 2 (fa47063c/f4e18e7f) | wrong-screen smear **survived** (1) and (2) | a flagged tile's draw diverges: `text_over`/`source_at` (KOF_LOWER's screen pick) and the 3D finish (`ko_x3d`/`ko_backdrop`, KOF_3D) are outside the fuzz's stubs | rule (3) then relaxed to the evidence-based allow-list (40e0b473/8bc4d14a) with the per-bit histogram |
| 11 Dec (3e3e4817) | the KH2 HP gauge's and portrait's images drawn **as nothing** | KOF_IMAGE's draw is not reproduced by the slim | KOF_IMAGE banned (outside `KHDAYS_PIC_SLIM_FLAGS`) |
| (9-10 Dec, other lever) | dark ghost boxes, dotted remnants where a text box vanished | a partial/kept-pixel path composing too small an area (gpu2d_bgpart) | not this pass's class -- but the ghost checklist applies to any new kept-pixel path |

## 3. What makes a tile of an animated picture provably safe for the slim shader

Three facts, two already proven, one is the whole change (a CPU params copy -- **no shader edit needed**):

1. **No piece can reach it** (rule (1), unchanged). The generated shader draws a piece only where the texel
   lies in the piece's rectangle (`animated_at`: `if (px < x0 || py < y0 || px >= x1 || py >= y1) continue;`),
   and the per-tile piece list the shader walks is the same bins slice `khdays_pic_placed` counts
   (pic_buckets.h: "the generated shader reads the same slices"). `placed == 0` means the piece loop cannot
   touch one texel of the tile; the CPU bins carry a 1/64-dot margin, so a list may hold more, never less.
2. **No KOF_LOWER / KOF_3D / KOF_IMAGE / unnamed-flag shape in its list** (rule (3), unchanged): those are
   exactly the draws the fuzz does not prove (`source_at`, `ko_x3d`/`ko_backdrop` stubbed) or hardware has
   already caught (image). Everything the slim MAY draw (mirror, repeat, force, round, weight, see-through,
   dim, native fade) is fuzz-proven against `port/gfx/onescreen.h`'s `ko_pixel`/`ko_pixel_fast`
   (tools/tests/pic_rest_test.cpp, 200 000 texels).
3. **Same ground params**: on a piece-free texel of an animated picture the generated shader's ground is
   `animated_at` = the flat `Params.backdrop` word (the piece loop is the only thing drawn over it, and it
   cannot reach here). The slim's `backdrop_at` returns exactly `Params.backdrop` when `backdrop_w == 0`
   (onescreen_rest.comp.glsl:322) -- the same equivalence pic_fold already uses and hardware already runs
   for the lean/walk tiles of an animated picture (onescreen_deko3d.c's `AT_PARAMS_FLAT`, "the animated
   ground is the flat Params.backdrop word their backdrop_at returns when backdrop_w is 0"; the 13 Dec
   evidence draws 7 lean tiles of the field's animated picture this way). So the slim dispatch of an
   animated picture binds the flat copy and the generated rest dispatch keeps the real params
   (`AT_PARAMS_SLIM`, which copies `to` unchanged apart from `split_full`). The bitmap-clamp smear of the
   10 Dec class cannot happen: the slim never samples the picture bitmap on these frames.

What is NOT covered and must stay on the generated shader: any tile a piece can reach (rule 1), any flagged
tile (rule 3), and any picture where `backdrop_w != 0 && animated` is false is not this lever's business.
The ghost lesson (gpu2d_bgpart) applies to the *compose* side, not this pass: the picture pass writes whole
tiles with either shader, and the routing change keeps every tile drawn exactly once.

## 4. The counter line (default ON, cheap: CPU counts, no stamps, no barriers)

`pic_block (tiles a picture): ...` in the 300-picture block of `khdays_onescreen_nx_idle`, counted per rest
tile in `split_tiles` over every split picture (pic_fast on or off -- the classification is the picture's):

- `animated` -- the picture animates (rule 2 blocks these today),
- `pieces` -- a piece reaches the tile (rule 1),
- `lower` -- a listed shape has KOF_LOWER (rule 3),
- `image` -- a listed shape has KOF_IMAGE (rule 3),
- `flag` -- a listed shape has any other banned bit (KOF_3D / unnamed; rule 3),
- `animated-only` -- blocked by the animated rule **and nothing else**: the tiles `pic_slim_anim = on`
  would hand the slim shader. One hardware run of this line names the real prize and the real blockers
  (the ~860 inference above becomes a measurement).

A tile counts under every reason that blocks it; `animated-only` is exclusive by definition.

## 5. The lever to come (step 2, not in this commit)

`pic_slim_anim = off|on|ab` (default off, byte-identical): on/ab lifts rule (2) for the tiles that pass
rules (1) and (3), and binds `AT_PARAMS_FLAT` to the slim dispatch of an animated picture. ab turns with
`++lever_turn`'s bit 0 (the `pic_slim_anim == 2` entry in compose2d_deko3d.c's gate, the ab lesson) and its
log line names the window that JUST ran. Host test: the routing's choice for scripted tile/list sets, plus
the shader equivalence (slim walk vs `ko_pixel` walk on the same tile, the fuzz's same machinery), with a
sabotage build each.
