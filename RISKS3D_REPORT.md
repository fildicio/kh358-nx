# The 3D path's open risks: what is proven, what was fixed, what is left

Branch `wip-3d-risks`, on top of `test-tex` (`964f87f9`). Two tasks: prove the HD image copy path's
alignment (Task 1), and survey the full-GPU wait on the frames that upload images (Task 2). Everything
here is host-proven (`tools/tests/hd_copy_test.c`, plain `cc`, no game data, no GPU) except where a
paragraph says "not yet on hardware" — those need the card, and are listed at the end.

The copy path this closes the risks of: `hd_hw_tex`'s pictures. A picture's tightly packed mip bytes
live in the HD block (`port/host/switch/hd_deko3d.c`), and each frame's uploads copy each level into
its tiled image's mip (`khdays_hd_nx_images_record`), MAXWELL_DMA_COPY_A doing the copy
(`third-party/deko3d/source/maxwell/gpu_transfer.cpp` BlitCopyEngine). The copy math now lives in one
testable place, `port/host/switch/hd_copy_plan.h` (the same shape as `pic_fast.h`), and
`hd_deko3d.c` calls it — the formulas are byte-for-byte the old ones, so nothing changes at run time.

## Task 1 — the copies' alignment: proven, and one real finding fixed

`tools/tests/hd_copy_test.c` runs the real plan + copy math over 1188 cases (RGBA8, BC1 and BC3;
26 sizes from 1×1 to 2048×1024, odd sizes throughout; both `SMALLER` mip chains and single levels;
7 placement parities including odd `first` words) and checks every level's copy: **3796 copies**.

**PASS: 0 failures (1188 cases, 3796 copies), exit 0.**
**Sabotage (`-DHDCOPY_SABOTAGE`, one BC1 6×5 level-1 copy started +4 bytes): FAIL, 42 failures, exit 1.**

What each assertion proves:

**(a) Every copy's source offset and size are whole 4-byte words — always.** The picture's `first` is a
word index and every level's words (`hd_image_plan.h`, `gfx/mips.c`) are whole words, so
`level_word[l] * 4` and the rect's bytes (`ceil(w/4)*ceil(h/4)*8` BC1, `*16` BC3, `w*h*4` RGBA8) are
multiples of 4 for every size. The size also equals `hd_image_level_words * 4` exactly — the copies
cover the very bytes the software walk (`native3d_hd.frag`) reads, gap-free and in order, and the last
copy ends at the picture's last byte. The sabotage (+4 bytes mid-stream) is caught three ways per case
(the gap check, the mid-block check, and the next level's start).

**(b) A BC copy never starts mid-block of the picture's stream — always.** Each level's first byte is a
whole number of blocks (8 bytes BC1, 16 BC3) from the picture's own first byte, and whole blocks long.
This is the property that would feed the block decompressor shifted texels if it broke; it cannot,
because a mip chain's level words are whole blocks by construction.

**The finding (the real one): whole-block from the *buffer's base* is NOT guaranteed.** The placer
(`place_wanted`) packs pictures at the next free **word**, and odd word counts are common: RGBA8 `w*h`
is odd for odd×odd, `hd_rgb16` is `(slots+1)/2`, the empty summaries are `1+2k`, and with
`empty_on()` the first free word is `1 + TABLE` = 32769 — odd. So a BC picture's `first` is often odd
and its blocks start 4 bytes past a whole block from the buffer base. This is exactly the risk
HWTEX_REPORT.md lists as open ("Copy-engine source alignment: BC1 levels start 4-byte aligned") and
HANDOFF's "not yet run on hardware" item.

The analysis says it should be harmless — the copy is a positional byte copy at byte-granular IOVA
(`source/maxwell/helpers.h`), nothing in the engine consumes "block alignment" of the source — but the
hardware rule is not provable from the sources in the repo. So the fix is in, cheap and default-off:

- **New flag `hd_bc_align = off|on|ab` (default off, settings.ini).** On, a BC picture's place is
  padded to whole blocks of its format (2 words BC1, 4 words BC3) in `place_wanted`, so every copy's
  source offset is a whole block from the buffer's base too. Off: the next free word, exactly as
  before. `ab`: odd 300-frame turns, like `hd_hw_tex`'s — that is the on-card A/B.
- The test's placer section shows both sides: with the flag off, mid-block placements are reachable
  (it counts them, and requires the count > 0 — the flag's reason); with it on, **0 mid-block
  placements** across the same mixed picture stream (odd RGBA8, rgb16, summaries, odd first word).
- Cost when on: at most 3 words of padding per BC picture. `hd_hw_tex` behaviour is unchanged when the
  flag is off.

**(c) The destination is aligned for every copy.** `dkImageInitialize` requires the image's offset to
be a multiple of `dkImageLayoutGetAlignment` (`DK_DEBUG_DATA_ALIGN`), which for RGBA8/BC1/BC3 2D
images is 512 (NvKind_Generic_16BX2; `third-party/deko3d/source/dk_image.cpp`), and every mip level's
offset inside the image is a whole 512-byte gob (`calcLevelOffset` sums `512 << shifts` tiles). The
test models `pickTileSize`/`adjustTileSize`/`calcLevelOffset` exactly (as `model_level_offsets`) and
checks: the placement rounds to the alignment (swept over **every** remainder of every alignment
deko3d can return — 4, 32, 512, 32K, 64K — `dkImageLayoutGetAlignment` is always a power of two here),
the image's base is gob-aligned, and every level's destination inside it is gob-aligned. All pass.

Shaders: untouched. `tools/tests/hd_hw_tex_test.c` still **PASS (0 failures)** and
`pic_fast_test` **PASS** — the `hd_image_plan.h` math is unchanged.

## Task 2 — the full-GPU wait on the frames that upload images: surveyed, not changed

Where the waits actually are (this took the survey; the answer is "the barrier is not a wait, and the
wait is the block's, not the copies'"):

1. **On the GPU, after the copies** (`khdays_hd_nx_images_record`, at the top of the 3D frame's
   command list, `raster3d_deko3d.c:1153`):
   `dkCmdBufBarrier(cmd, copying ? DkBarrier_Full : DkBarrier_None, Image|L2|Descriptors)` — and when
   nothing is copied it is `DkBarrier_None`: **frames without uploads already take no wait**. What
   `DkBarrier_Full` really emits (`third-party/deko3d/source/maxwell/gpu_base.cpp:49`): a
   `SetReference` + `NoOperation`, NoWfi cache invalidates (texture data, shader, header/sampler, L2
   flush + invalidate) and a gpfifo sign-off with the NoPrefetch bit — deko3d's own comment: it
   "will effectively ensure that *absolutely everything* will finish before those params get fetched".
   It is GPU-side ordering, not a CPU stall.
2. **On the CPU, before the block is touched** (fills, evictions, re-placements in
   `khdays_hd_nx_sync`): the header says it plainly — "the window thread only, with the GPU idle
   (onescreen_switch.c waits for both passes before the next frame)". `hd_settle` waits the 2D's and
   the 3D's fences; `khdays_onescreen_nx_idle` waits the whole present queue
   (`onescreen_switch.c:1729`, `:1778`, `:2017`). This is the real full-GPU wait on frames that
   upload images: the CPU writes into the one block every pass reads. The narrower machinery already
   exists beside it: `overlap_switch.c`'s guard waits only the last picture before a CPU fill.

**The `hd_copy_wait = full|narrow|ab` design (documented, deliberately not implemented).** Narrow
would swap `DkBarrier_Full` → `DkBarrier_Primitives` (3D `WaitForIdle` + the same invalidates) after
copies. The risks, in order of worry:

- `WaitForIdle` is an *engine3D* method. The copies run on a different engine
  (MAXWELL_DMA_COPY_A); a 3D-engine WFI may not order the copy engine's writes at all. The one
  mechanism that provably does order them is the Full barrier's NoPrefetch gpfifo sign-off — the
  exact thing narrow would drop. Wrong here is *intermittent texture corruption on upload frames*,
  the worst class of bug to chase.
- Dropping the drain also drops the copies' ordering against the queue's earlier work (the previous
  frame's draws still reading reused places).
- The expected win is small: no CPU stall sits on this path; the saving would be a GPU pipeline
  bubble on frames that copy.
- Only a card A/B can measure it — and `ab` alternation on 300-frame turns is the pattern for it
  (like `hd_serial`/`hd_hw_tex`).

For the CPU-side wait, the narrower design is per-place reader fences (extend the overlap guard's
picture-granular model to places, using `drawn[]`'s per-pass knowledge). Risk: the 2D, the 3D and the
picture passes all read the shared block, so a safe narrow wait still ends up waiting both fences for
most fills — likely little to gain, real complexity to lose. Also documented, not implemented.

## What remains (needs the card)

1. **`hd_bc_align` on hardware.** Run `hd_hw_tex = on` with `hd_bc_align = ab`; the `ab` halves A/B
   the placer on the card. If both halves look the same, the analysis (mid-block absolute is
   harmless) is confirmed and the flag can stay off forever; if odd turns show texture corruption,
   the flag is the fix and should default on.
2. **`hd_copy_wait`**, if copy frames ever show up in the GPU timeline as bubble worth removing:
   implement the flag above and A/B it; do not narrow the barrier without hardware.
3. The CPU-side narrow wait (per-place fences), only if the settle's wait on upload-heavy frames is
   measured to be the frame's problem.

## Files

- `port/host/switch/hd_copy_plan.h` (new): the copy math — per-level source/size/rect, the placement
  round-up, the BC place padding; `HDCOPY_SABOTAGE` for the test build.
- `tools/tests/hd_copy_test.c` (new): the grid above; build line in its header.
- `port/host/switch/hd_deko3d.c`: calls the header from `khdays_hd_nx_image`/`_images_record`;
  `place_wanted` honours `hd_bc_align`; no behaviour change with it off.
- `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c`: the `hd_bc_align`
  setting (default 0, ini line with its comment, parser with `ab`, settings log line).

Build: the Switch build (under the build lock, `/tmp/khdays-build.lock/build.lock`) is green —
`tls-check: PASS`, `dksh-check: PASS (81 modules)`, `Built .../khdays.nro`, no warnings on the touched
files. It also caught one bug the host test structurally cannot: the new header was first included
mid-file (next to `hd_image_plan.h`), after `place_wanted` already called it — an implicit-declaration
error on the target build. The include now sits in the top include block. Host tests: `hd_copy_test`
PASS/exit 0, its sabotage FAIL/exit 1, `hd_hw_tex_test` PASS, `pic_fast_test` PASS.
