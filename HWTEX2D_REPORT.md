# hd_hw_tex2d report (branch wip-hwtex2d, on test-tex edd20228)

## STEP 0: what the 2D's time is made of

The latest hardware log (sd-1209-1310.log, 614 MHz, busy Twilight Town, `hd_2d_scale 2`) and the older
ablations:

| Evidence | Number |
|---|---|
| `gpu2d: the GPU's own time ... at Nx` (the settings: `gpu2d_split=on gpu2d_empty=on`) | **10.4-17.1 ms** at 614 MHz; at the 460 MHz target **~14-23 ms** |
| of it the dots pass (`its dots pass`) | 5.7-7.2 ms; the pixels pass the rest (5-11 ms) |
| `gpu2d census` engine A's dots | once 90.8-100 %, at each place 0-9.4 % |
| `gpu2d census` engine B's dots | kept 0-68 %, once 30.9-100 % |
| the 1 Dec probe (`hd_2d_probe = ab`, the one big compose at 3x) | real 68.5; **no HD tiles 30.8 (−38)**; no elements 46.1 (−23); sprites ~0 |
| the `hd_2d_fast`/`hd_2d_texcache` ab (1 Dec 17:00) | fetch-path-only changes gained **~0** |

So: the dots pass walks every DS dot once through the full compose (the DS layer emulation + kd_hd's
own SSBO walk over the HD block), and the pixels pass recomposes the ~0-10 % of dots whose places
differ (each place re-paying the same kd_hd walk). The single biggest slice of both is **kd_hd_colour's
own walk over the HD pictures**: per call the level walk plus 4-16 dependent, scattered SSBO texel
reads (the offline profile of 1 Dec: "~4.3 scattered texel reads per call, the area path on the 4x mip
copy"). The `hd_2d_fast`/`hd_2d_texcache` ab proved the cost is the walk's structure (the dependent
loads + its ALU), not the raw fetch path -- which is exactly what a hardware sample removes. The
`*_tex` variants (compose2d_tex etc.) are `hd_2d_texcache`'s: the HD block read through an R32_Uint
buffer texture (the texture-cache path) -- measured no gain, off by default, NOT in the current
settings.

**STEP 1 was therefore: hardware texture sampling for the HD pictures** -- and the 3D agent's
`hd_hw_tex` (its own image set in hd_deko3d.c) had already landed on test-tex as my base moved to
edd20228, so the 2D reads THE SAME IMAGES rather than a parallel set of its own.

## What was built

`hd_hw_tex2d = off|on|ab` (settings.ini, default off; **off = byte-identical to today**): with
`gpu2d_split = on` and `gpu2d_empty = on` (the card's play settings already), the frame the empty
pick would compose runs **compose2d_split_empty_hw** instead -- `kd_hd_colour`'s whole SSBO walk
replaced by ONE bindless `textureLod` of the picture's deko3d image:

- **The images are hd_hw_tex's own** (hd_deko3d.c: tiled DkImage, RGBA8/BC1/BC3 + the block's own
  alpha-weighted mip chain, GPU-copied by `dkCmdBufCopyBufferToImage` straight out of the HD block).
  The 2D's new `compose2d_hwtex.c` asks for every table entry once per composed frame (so the handles'
  table is current for every picture the frame's HD maps or elements could name), then
  `khdays_hd_nx_images_record` into the compose's own command list -- the compose's seven descriptors
  copied into the images' set (its handles stay valid), the frame's copies recorded at the head of
  the list, this queue (the compose submits before the 3D in a wall-frame). The variant's sampler
  (linear, clamp-to-edge, no mip blend -- the level picked by the shader as the walk picks it) is
  bound from the compose's second sampler slot. The handles' table is the dispatch's ninth storage
  buffer. One set of images, one block of copies, both passes -- the 3D's report anticipated this.
- **A picture with no image answers 0 in the table and the ORIGINAL walk runs** (never garbage): not
  on the card, packed RGB565, the image block full, or the module off. The exact reads
  (`kd_hd_index`, `kd_hd_bitmap`, the elements' fold) keep the SSBO path unconditionally -- the same
  words as today.
- **How a bindless call got into uam's GLSL** (dxc inlines everything, so a call would not survive):
  compose2d_split_empty_hw.hlsl carries a marker function `nx_hd_sample` whose six loads of the
  handles table name the parameters' SSA values (the +4u..+20u offsets keep ru/rv apart even when
  they share a value); after dxc + spirv-cross, `gen-switch-compute.py`'s new `hw_patch` decodes every
  cluster (LLVM's reassociated and folded forms included) and rewrites it into one
  `nx_hw_sample(id, u, v, ru, rv, tile)` call, inserting the sample's definition (with the exact
  `kd_udiv`/`kd_umod`: uam's integer division is a float estimate) after the buffers. **Every cluster
  must decode or the generation refuses** -- a wrong shader never ships. 30 clusters, all decoded.
- **compose.h** gained the `KD_HD_HW` guard (a picture's image first, the walk as the fallback):
  proven harmless by regeneration -- compose2d_split_empty's GLSL regenerates **byte-identical**
  through the edited compose.h (cmp).

## The shader binaries

- compose2d_split_empty_hw.comp.dksh: 1,555,712 bytes of code (the empty variant's own 1,488,640 +
  the sample path), **104 gprs = the empty variant's own 104** (the family runs 42-137), per-warp
  scratch 2048 (unchanged), **cb1 0/0 -- no driver constbuf** (the class that killed the gl2d
  campaign silently; check-dksh's whitelist rule).
- The old 80 .dksh are untouched (only the new one is added; see the build verdict below).

## hd_deko3d.c: three tiny, strictly-corrective edits (for the merge)

1. `khdays_hd_nx_image` now zeroes the handles' word on the no-image answers (plan NONE, the image
   block full): a READER of the table (this shader) would otherwise see a stale word naming a slot
   that hw_empty may since have reused. Their own 3D caller uses the return value, so the change is
   strictly more correct for them too.
2. Two exports for the 2D's log line (`khdays_hd_nx_images_used/_room`).

## Proof

`tools/tests/hwtex2d_test.c` (host, plain cc; the exact commands in its header):

```
cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Werror -I port -I port/host/switch \
    -I third-party/deko3d/include -o build/hwtex2d_test tools/tests/hwtex2d_test.c \
    port/gfx/mips.c port/host/switch/compose2d_hwtex.c && build/hwtex2d_test   # PASS
cc ... -DKHDAYS_HWTEX2D_SABOTAGE ... && build/hwtex2d_sabotage                 # FAIL, exit 1
```

What it proves: the sample's level pick equals kd_hd_colour's own walk for 600 (art scale, compose
scale, pixel size, mips) cases; the sample's bilinear tap falls inside the walk's own tap box at that
level (the same tile origin); the words the walk taps are the words hd_image_plan copies into the
image's mips, and every level the sample can reach is one of the plan's; a tile of one opaque colour
and a clear tile give the sample the same answer as the walk; the sampler's fields (linear, clamp,
the level by the shader). The sabotage (the level one too deep) fails with exit 1 (11 failures).
Their own `hd_hw_tex_test.c` (the plan/upload side) still passes as shipped.

## Build

PENDING (running).

## Look differences (on only; off is byte-identical)

- The box area average over the walk's taps becomes a bilinear tap at the same mip (the mips are the
  block's own alpha-weighted ones): ±1 channel at hard edges.
- At a tile's edge the hardware blends the sheet's NEXT tile for one texel (the walk clamped its taps
  to the tile); a faint 1-texel seam at tile boundaries when zoomed in.
- A texel's RGB under alpha 0 can bleed into the tap where the walk premultiplied every tap by its
  alpha (the alpha-weighted mips hide most of it; the exact reads never come here).
- BC1/BC3 colours by hardware interpolation (±1 level) -- the 3D agent's own difference; the 2D reads
  RGBA8 sheets in practice.

## settings.ini

```
gpu2d_split = on      # already the card's
gpu2d_empty = on      # already the card's
hd_hw_tex2d = ab      # the A/B: on and off in turn every 300 composes, each timed
```

For play after the measurement: `hd_hw_tex2d = on` if it wins. `hd_hw_tex = on` (the 3D's) is
optional but shares the same images and copies.

## What to read in present.log

- the boot `settings:` line echoes `hd_hw_tex2d=ab`;
- once: `gpu2d: hd_hw_tex2d: kd_hd_colour as one textureLod of hd_hw_tex's images loaded (N bytes)`;
- every 300 composes: `gpu2d: the GPU's own time ... gpu2d_split on, ..., gpu2d_empty on, hd_hw_tex2d
  on|off` -- pair the windows' `at Nx` and `dots pass` numbers (614.4 MHz ticks; at 460 MHz ×1.33);
- every 300 composes: `gpu2d: hd_hw_tex2d: the variant took N composes; its last ask had M of the
  card's pictures as images, X of Y MB image block` (their own `hd_hw_tex:` line shares the block);
- watch by eye: the HUD's HD text and the field's HD tiles for the seam/halo notes above; anything
  wrong -> `hd_hw_tex2d = off` (the walk, byte-identical).

## Risks

- Bindless texture handles are proven in uam's output only (the 3D's same caveat; their fallback is
  per-draw binds, ours is the lever off -- the walk).
- The marker decode is dxc-shape-sensitive by design: a different dxc output makes hw_patch REFUSE
  at generation ("not decoded") instead of shipping a wrong shader. The chain is reproducible (the
  committed GLSL is the artifact; the header regenerates byte-identically).
- The asks walk every table entry per composed frame (~1740 today, ~0.1 ms CPU) on the window thread;
  the census line will show if it ever matters.
- The 2D never touches native3d (the 3D agent's file edits are the three listed above only).
