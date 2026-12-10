# gpu2d_scroll — a scroll-only change shifted into place, its edge strips composed (lever-scroll, on fb195110)

## Design — and what "BG pages" means
`mem2d_version` bumps only when a BG VRAM page's bytes change: **"BG pages" = tile-map/char content changed**.
Scroll registers never live in pages — they go into the desc (`KDL_HOFS/VOFS`, affine `KDL_REFX/REFY`, `KD_HOFS3D`),
so a scroll-only frame appears as "desc head/layers" and forces a whole compose (hw2d.log: 136 of 300 in one window).
`gpu2d_scroll.h` (pure C, host-tested) adds the finer census — scroll-only / map/char / both / other — and the plan:
when only the scroll words differ and the shift rule fits (every visible TEXT layer's HOFS/VOFS delta congruent mod
its W/H to one (dx,dy) — parallax falls back; KDK_3D visible: `KD_HOFS3D` ≡ dx mod 512, dy 0, 3D unchanged;
OBJ/windows off, no mosaic/elements, no affine/bitmap kind), `new(x,y)=old(x+dx,y+dy)`: that engine's last composed
image (`nx.out[e]`, the pipelining-safe one) copies out→scratch→out at (dx,dy) and only the newly exposed edge
strips (1–2 rects, 8-dot groups) compose. Params reuse `AT_DIRTY`'s pages (dirty sits that frame out) + 2 free pages
(`AT_SCROLL_PIX`); one scratch image in `nx.images`; no shader touched. After a shift `pre_stale[e]` blocks
hd_2d_reuse's kept dots (pre's verdicts describe the moved image) until a whole dots pass rewrites them.
`gpu2d_scroll = off|on|ab`, default off = old behaviour exactly; ab turns on `lever_turn` bit 0.

## Risks
Shift source is `nx.out[e]` (that engine's own last compose) — wrong only if out holds something else (guarded:
quads, bands, text, dump, probe, whole_a, scale change all fall back). Strip rounding outward can over-compose
edges (safe, just extra dots). Shifted composes skip hd_2d_dirty's rect (they are mutually exclusive per frame).

## Tests + build
`tools/tests/gpu2d_scroll_test.c`: classify NONE/ONLY/MAPCHAR/BOTH/OTHER; shift rule (wrap 255→0 is +1, smallest
magnitude, multi-width agreement, parallax/sprites/windows/mosaic/elements/affine/3D-dy refusals); rects cover
copy-dst ∪ strips over every dot of every (dx,dy) in ±300×±220, 8-dot aligned, −1 past the screen; wants off/on/ab.
Plain build passes; `-DGPU2D_SCROLL_SABOTAGE` (4 arms: census, place-guard, rounding, turn) fails, exit 1.
Docker devkitpro/devkita64, KHDAYS_FRAME_GEN=ON; shader dry-run `ninja -n | grep -c 'dksh:'` = 0 (no proven shader
recompiled); tls-check: PASS, dksh-check: PASS (81 modules), bindings/diag checks PASS.

## Next hardware test (settings.ini)
    gpu2d_split = on
    gpu2d_empty = on
    gpu2d_scroll = ab          # the only ab
- Boot echoes `gpu2d_scroll=ab`; each 300-compose window logs per engine:
  `gpu2d_scroll ab: on|off, N partial of M composes (engine A; scroll-only X, map/char Y, both Z, other W)`
  and the `gpu2d: the GPU's own time ...` line for pairwise on/off comparison.
## Expected gain
Scroll scenes (camera pans, map sweeps) are the "desc head" whole composes: hw2d.log shows gpu2d med 18.99 ms,
p95 59.62 at Nx while a reuse-skipped compose costs 0.00. A shifted compose is 2 image copies + 1–2 strip
dispatches — expect on-turn windows to drop toward a few ms with `partial` ≈ the scroll-only count and a picture
identical to the off turns (screenshot-compare the pair).

DONE, commit e4a04786, build-switch/khdays.nro
