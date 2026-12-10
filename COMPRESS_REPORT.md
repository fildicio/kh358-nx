# COMPRESS_REPORT — the 2D compose's data and the Switch's native units (wip-compress)

**Question.** Can the 2D compose's ~22.1 ms GPU cost (log `sd-1210-1034.log`, Nx 2x) be cut by
compressing the data it walks, or by handing work to a Switch-native hardware unit instead of raw
per-pixel SSBO walks?

**Short answer.** The walked data is already compressed where the proven shaders allow it, and the
walk is not bandwidth-bound — it is a dependent-load/ALU cost, so shrinking the bytes it reads buys
~0 ms. The one lever that attacks the real cost is the one already built and **never measured**:
`hd_hw_tex2d`'s hardware texture sample. Its flagship A/B (`hd_hw_tex2d = ab`) **did not fire once in
`sd-1210-1034.log`** because of a one-line guard bug, and the card's `hd_rgb16 = on` would have
starved the variant of its pictures anyway. Both are fixed on this branch (flags, not shaders), so
the measurement can finally run. Everything else in the "compress the 2D" space is either already
done (`hd_rgb16`, `gpu2d_empty`, `hd_bc`), shader-illegal without a waiver (BC decode in
`compose2d`), or the wrong hardware unit for a palette/walk compose (blitter, ZBC, NVDEC).

The 22.1 ms in the motivating log is **pure walk** — every window reports "the variant took 0
composes" — and it is already on top of wip-perf's merged wins (`gpu2d_split = on`,
`gpu2d_empty = on` in that run's settings).

---

## 1. The headline finding: the A/B lever never turned

`hd_hw_tex2d = ab` is supposed to run `compose2d_split_empty_hw` in one 300-frame turn and
`compose2d_split_empty` in the next, each timed in the gpu2d line. The lever it reads is
`lever_turn` (its bit 3), advanced by the `++lever_turn` guard in `compose2d_deko3d.c`'s 300-compose
log block. That guard listed every ab lever's flag **except `hd_hw_tex2d`'s**. The documented
measurement pair — `gpu2d_split = on, gpu2d_empty = on, hd_hw_tex2d = ab` (exactly the card's
`sd-1210-1034.log` settings) — has no other flag at `ab`, so `lever_turn` never moved, bit 3 stayed
0, and the variant ran **0 composes in all 8 windows**:

```
gpu2d: ... the variant took 0 composes in this window; the lever off or ab's off turn all window
```

(with the lever stuck, every window is an "off" window — the line is the log telling us so.)

**Fixed here** (`port/host/switch/compose2d_deko3d.c`): the guard now also names
`hd_hw_tex2d == 2`. Note the cadence: bit 3 gives **8-turn (2400-compose) on/off blocks**, not the
"odd 300-frame turns" the flag's comment claims (bit N = 2^N-turn blocks by design).

**Test.** `tools/tests/compr_lever_test.c` (host, no GPU) models the guard + lever exactly, runs the
documented pair for 24 turns and checks the variant sees its 8 on and 16 off turns, that a pair with
no ab flag turns nothing, and (reading the real file from the repo root) that the guard before
`++lever_turn` names `hd_hw_tex2d`. Sabotage `-DCOMPR_LEVER_SABOTAGE` restores the old guard and
**must FAIL, exit 1** (it does).

## 2. The second blocker: `hd_rgb16 = on` starved the variant

`hd_hw_tex2d`'s variant samples `hd_hw_tex`'s images (bindless `textureLod`, proven patch
`hw_patch`). `hd_image_plan.h` refuses a packed RGB565 picture as an image ("DkImageFormat_RGB565_Unorm's
channel order not proven") — and on the card `hd_rgb16 = on` packs every opaque sheet to 565. So the
variant could only ever sample the *transparent* sheets; the opaque ones — the 2D's bread and
butter — kept the walk even when the variant ran.

**Fixed here** (new flag `hd_565_image`, default off): a packed picture gets an image too, via a CPU
staging stream that expands each 565 halfword to **the very RGBA8 word `nx_texel` decodes it to**
(`hd_565_expand`, a line-faithful twin of `gen-switch-compute.py`'s `nx_texel` body), one word a
texel, level by level. The copy engine reads the staging (whole words — `hd_copy_plan.h`'s rule,
which the packed halfwords' own level places do not meet), and the texture unit samples the image
with the identical content the walk would decode. No shader changed: the variant's miss/fallback and
its RGBA8 sampling path are both proven already.

Note what this is and is not: it is **coverage, not compression** — the staging is 4 B/texel. Its
value is that `hd_hw_tex2d = on` (or `ab`) can now actually kill the walk for packed sheets. With
`hd_565_image = ab` the coverage itself can be A/B'd (odd 300-frame turns, like `hd_bc_align`'s),
and the setting echoes in the log's settings line (`settings: hd_565_image=...`).

**Test.** `tools/tests/compr_565_test.c`: all 65536 halfwords expand exactly as `nx_texel` decodes
(checked against `v*8 + v/4` spelled in arithmetic, so a transcription slip shows); the plan's
levels/words/places match an independent model over 1×1…1024×1024 with and without `SMALLER`, and
bounds/format rejections fire; the fill loop's staging words equal the reference decode slot by
slot, odd first slots included. Sabotage `-DHD_IMAGE_PLAN_SABOTAGE` (no bit replication) **must
FAIL, exit 1** (it does).

**Regression.** `hd_copy_test`, `hd_hw_tex_test`, `hwtex2d_test` still PASS with the extended
`hd_image_plan.h`.

## 3. The bytes question: compressing the walked data

`tools/tests/compr_bytes_test.c` counts `KD_HD_TEXEL` reads through the real `kd_hd_colour`
(`port/gfx/compose.h`, instantiated as the CPU compose instantiates it). At art scale 4 an output
pixel reads 4 taps at 2x and 4 at 3x (the area path; magnified sheets read the 16 Catmull-Rom
taps). Walked bytes a compose, one `kd_hd_colour` call per output pixel per layer:

| format          | 2x (3.69M px) | 3x (8.29M px) |
|-----------------|--------------:|--------------:|
| RGBA8 4 B/texel | 56.2 MB       | 126.6 MB      |
| RGB565 2 B (hd_rgb16, today) | 28.1 MB | 63.3 MB |
| BC3 1 B (candidate) | 14.1 MB  | 31.6 MB       |
| BC1 0.5 B (candidate) | 7.0 MB | 15.8 MB       |

So even BC1's floor is ~21 MB/compose of *useful* bytes at 2x. The Switch's ~20 GB/s is shared, and
the walk's scattered 4-byte SSBO reads fetch a 32-byte sector each — but the measured evidence says
the walk is **not** bandwidth- or byte-bound:

* `hd_2d_fast` cuts the taps ~4× and the Switch ablation moved the clock ~0;
* `hd_2d_texcache` (cache-shaped variant) ~0;
* the 3D's BC path took the bytes 19 → 8 MB and changed nothing.

That is a latency/ALU signature: each tap is a dependent address (`first + (oy+ty)*width + ox+tx`
after a level walk) into scattered memory, and the Catmull-Rom/area weighting is per-pixel ALU.
Shrinking the bytes adds decode ALU on top and saves the fetch that was never the limit.

**And it is shader-illegal anyway**: `compose2d`'s `nx_texel` (`gen-switch-compute.py`'s `nx_patch`)
unpacks RGB565 but has **no BC decode** — `bc_decode.hlsli` is wired into the 3D shaders only.
Reading BC blocks in the 2D walk needs a shader edit (add the decode to `nx_texel`, or walk blocks
instead of texels). That is a waiver decision for the architect; per the branch rules the shaders
and `.dksh` stayed byte-identical. Recommendation: **reject** — expect ~0 ms even with the waiver.

## 4. Ranked table — every opportunity

| # | Opportunity | Bytes saved | ms expected (2D) | Risk | Shader-legal? | Verdict |
|---|-------------|------------|------------------|------|---------------|---------|
| 1 | **`hd_hw_tex2d` hardware sample** (exists; walk → one `textureLod` per tile) | the walk's ~28–56 MB/compose → ~0.5–2 MB fetched | **9–17 ms at 2x** if HWTEX2D's probe attribution holds; ~0 if QUADS2D's holds (see §6) | med (unmeasured on the Switch) | yes (proven `hw_patch`) | **measure now** — lever bug fixed (§1) |
| 2 | **`hd_565_image`** (this branch): packed 565 sheets get images so #1 covers them | 0 (staging is 4 B/texel) | enables #1's share over opaque sheets; alone ~0 | low (content = `nx_texel`'s word, host-proven) | yes (no shader change) | **done** — flag off by default |
| 3 | BC1/BC3 the walked 2D texels | −2…8× (56 → 7–14 MB) | **~0** (latency/ALU-bound; ablations above) | med-high (decode ALU, quality) | **no** — `nx_texel` has no `bc_decode`; shader edit | reject without waiver; reject even with it |
| 4 | RGB565 the walked texels | −2× (already done: `hd_rgb16`) | measured inside `hd_rgb16` | — | yes (`nx_texel` unpack) | **already shipped** |
| 5 | Skip clear tiles (unchanged/clear between frames) | skips the clear share | already shipped (`gpu2d_empty`, `hd_2d_dirty`) | — | — | **already shipped** |
| 6 | ZBC / `DkImageFlags_HwCompression` on the 2D's targets | framebuffer-side | ~0 for the compose (compute `imageStore` targets cannot be compressed kinds — correctness) | — | n/a | already used where legal (present target, depth/zcull); out_screen/color3d/attr3d/pre cannot |
| 7 | `dkCmdBufBlitImage` (hardware scaler + alpha blend) | 0 | ~0 (the compose is palette + walk + fold, not a blit; the final upscale is present's path) | — | n/a | no 2D use; not a walker |
| 8 | GPU copy engine for uploads | — | ~0 (uploads already `dkCmdBufCopyBufferToImage`; `hd_bc_align` keeps BC copies whole-block) | — | n/a | already shipped |
| 9 | NVJPEG / NVDEC | 0 | 0 (pictures are PNG/.kbc decoded at load, once; movies only — `hd_movie_hw` is plan B) | — | n/a | no |
| 10 | "274k/196k struct" compression | see §7 | ~0 | — | — | 196 KB is `layer3d_mem` (256×192×4); "274k" not found anywhere (§7) |

## 5. What is already compressed, and what walked bytes remain

* DS VRAM tiles: walked **indexed** (`KD_BG8` + `KD_PAL16`), never expanded to 32 bpp.
* Opaque HD sheets: packed **RGB565** (`hd_rgb16`, `hd_deko3d.c` `fmts[id] == 2`, 2 B/texel).
* Mod 3D textures: **BC1/BC3** (`hd_bc` / `hd_bc_more`, decoded in the 3D shaders only).
* Clear tiles: summarized and skipped (`gpu2d_empty`).
* What remains RGBA8 in the walk: **transparent** sheets (alpha needed) — the BC3 candidate of §3.

The 2D's compose reads per output pixel are small (4 taps at 2x/3x on the area path), so the walked
byte count is a *consequence* of pixel count, not of the data format. The fix is to stop walking.

## 6. The two attributions disagree — and the fixed A/B settles it

* `HWTEX2D_REPORT.md`: `kd_hd_colour`'s walk is the top cost (probe ablation −38 of 68.5 ms at 3x,
  "no HD tiles").
* `QUADS2D_REPORT.md`: "no HD tiles 0"; the elements' fold is half (−7 ms bench).

They probed different scenes/scales. Honest projection of the 2D at 2x (22.1 ms with the dots pass
~7 ms and the pixels pass the rest):

| if | walk share at 2x | 2D after `hd_hw_tex2d` |
|----|------------------|------------------------|
| HWTEX2D's attribution (scaled ∝ pixels from 3x) | ~15–17 ms | **~5–10 ms** |
| QUADS2D's attribution | ~0–5 ms | **~17–22 ms** (the fold is wip-perf's quads lane) |

Nothing on this branch changes the 2D's ms directly (that is wip-perf's lane); this branch makes
the measurement possible: run `gpu2d_split = on, gpu2d_empty = on, hd_hw_tex2d = ab, hd_565_image = on`
(or `ab`) on a post-merge build and read the gpu2d line's window tags.

## 7. The "274k / 196k struct sizes"

196 KB is accounted for: `layer3d_mem`, the 3D at 1x (256×192×4 = 196,608 B), in the compose's
upload list (HANDOFF.md's "c3 copy" note). "274k" appears in **no log, report or code** this branch
could find (searched `sd-1210-1034.log`, HANDOFF.md, the reports, the perf worktree) — noted
honestly rather than guessed. Neither is a compression target of consequence: the per-compose
description is `KHDAYS_DESC_WORDS` words (~3.6 KB, `frame.h`) and the buffer set is the HD block's
own MBs, uploaded per *picture*, not per compose.

## 8. Flags interactions the architect should know

* `hd_rgb16 = on` **conflicts** with `hd_hw_tex2d`'s coverage (§2). With `hd_565_image = on` the
  conflict is gone. Until the variant is measured, the card's pair (`hd_rgb16 = on hd_hw_tex2d = ab`)
  could not have measured the win even with the lever turning.
* `hd_hw_tex2d = ab` runs 8-turn blocks (bit 3), not 300-frame turns — its comment is wrong; with a
  24-window log that is 3 full on/off cycles.
* `hd_2d_bilinear` (16 → 4 taps) and `hd_2d_fast` remain the recommendation-only levers of
  wip-perf's lane: the byte/tap evidence above (tap count vs. clock ~0) is why this report does not
  push them.

## 9. Files and how to re-run

* Changes: `port/host/switch/compose2d_deko3d.c` (lever guard), `port/host/switch/hd_deko3d.c`
  (staging fill, staged plans/copies), `port/host/switch/hd_image_plan.h` (`hd_565_expand`,
  `hd_image_plan_packed`), `port/host/switch/include/switch_sys.h` + `port/host/switch/profile_switch.c`
  (the `hd_565_image` flag, default **off**, `ab` supported, echoed in the settings line).
* Tests (host, `cc`, no game data): `tools/tests/compr_lever_test.c`, `tools/tests/compr_565_test.c`,
  `tools/tests/compr_bytes_test.c` — each with a build/run comment in its header and a sabotage
  define that must FAIL (verified: PASS/0, PASS/0, PASS/0 and sabotage 1/1/1).
* Proven shaders and `.dksh` are byte-identical on this branch.
* The Switch build passes (`tls-check: PASS`, `dksh-check: PASS`, `Built khdays.nro`; no warnings in
  the changed files). Not deployed — on-card A/B is the architect's run.
