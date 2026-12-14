# cutblack2 report (branch fix-cutscene-black2)

Status: the mechanism is NOT proven (no hardware access here). Two engine guards that close the plausible
fade/black paths, tests with sabotage, and diagnostics that will name the cause next session. No hardware claims.

## What the evidence rules out (run48 / run49 logs)
- Capacity: run49 (black scene at its end) had 120 MB of 256 MB replacement graphics, hd_hw_tex 224 images / 31.7 of 256 MB,
  0 restarts, no "are full", no "drawn untextured", "cache full 0", "too big 0", "hw refused 0". run48 grew the store once
  (256 -> 511 MB, refilled whole) and showed no failure counters. forget_all / hw_empty / RECOPY are not in play.
- Pack files: the 2931-texture world pack and the 4797-file battle pack are structurally sound (every .kbc header/size
  matches its PNG, all multiples of 4, only 3 world PNGs black: shadow/in00, as the game's own).
- The GPU does draw the polygons (1564 polys, 4718 native in 153 draws, HD 4601 in the last frames): the world is drawn
  black, not skipped. The 838 "software shader" polys are constant in good and bad frames.

## Mechanism candidate (fits the user's observation: black after the fade-to-black cut, Roxas and 2D fine)
A cutscene cut fades by writing darkened PALETTE VRAM by CPU and writing it back; origin.c names bytes only for
DMA/MI copies of file data, so while dark and after the CPU restore nothing names the palette. textures.c re-resolved
the slot (bank changed) to a name WITHOUT "@<palette>", found no replacement, and kept that -1; the restore (untracked CPU
writes) never made it stale again. The slot then draws the DS texture through the HD path's decoded-texel cache / palette,
i.e. whatever the world drew last. Pack-only because only the packs make this Seen/replacement layer and the HD DS-decode
cache matter. Also covered: a black or clear replacement attached to a lit slot by any wrong name.
Not provable on the host: which of the two (name stuck at -1 vs HD image) the hardware shows; the new log lines decide it.

## Why the first fix (0fc263fe) did not help
It only dropped mark()'s memo after an in-place re-resolution. Here the slot is never re-resolved after the restore
(no origin event), so there was nothing to drop.

## Fix (port/runtime/mods/textures.c, replacement_vet.h)
1. Palette-aware resolution: each Seen keeps a hash of its palette bytes (format 1,2,3,4,6; max 512 B); a changed hash
   re-resolves the slot (as a bank change does). If a replacement was found with its name once, and the texture's own bank is
   unchanged, the very same palette bytes coming back restore that replacement. While dark/different: the game's own texture
   (fades as the DS does). Cost: 16-512 byte hash per distinct (tex, pltt) per list. Risk: a palette-animated texture
   re-resolves each frame (name_of + a name lookup; counted in the log).
2. Blank guard (replacement_vet.h): at resolution an on-demand replacement whose solid texels are < 2% lit (all black) or
   < 2% solid (all clear) while the game's decoded texture is >= 25% solid and >= 25% lit of those is refused -> -1, the DS
   texture. Good, recoloured or dark-but-not-black replacements, and genuinely black ones over black DS textures, unchanged.

## Diagnostics (always on, every 300 lists / frames; in the SD log)
- `textures: in 300 lists: N slots re-resolved (M by a palette's bytes changing, a fade), R got their replacement back ...,
  C replacements checked, refused B black + K clear` and `textures: refused <name> ...` (first 24, name/size/format).
  Look at the black scene: M and R > 0 around the cut = the fade path; "refused" lines naming world textures = bad files
  (then pull those from the pack).
- `hd_hw_tex: pictures a frame asked for and not given an image ... no plan / white / software / no room` per 300 frames.
  If the black frames show M = 0, R = 0, refused 0, all zero here, the cause is in the GPU path (DS decode cache serial /
  fade state), then send the log for `hd_3d_ds_decode` and the fade registers.

## Files to pull from the pack
None identified. If "refused" lines appear, remove the named textures.

## Tests (host)
```
cutblack2_test: PASS (fade then restore gets the replacement back; a black replacement over a lit texture is refused)
cutblack2_test.sh: PASS (plain passes, the no-restore/no-guard sabotage caught)
textures_stale_test: PASS (the stale replacement is dropped after a VRAM rewrite)
textures_stale_test.sh: PASS (plain passes, the stale-memo sabotage caught)
```
port/tests/texture_banks_test does not link standalone here (not run). hd_deko3d.c edits (counters only) not compiled here
(no deko3d headers): the reviewer's build checks them.

## Risks
Palette-hash re-resolution cost on palette-animated textures; the guard assumes the DS decode of the slot is what the polygon
shows (a slot decoded mid-fade as black is simply not compared). Commit: see git log.

## Update after run51 (hardware, build 77823e1b: still black)
Log facts: the cut shows `22 slots re-resolved (22 by a palette's bytes changing), 0 got their replacement back`; later
windows 0-7 re-resolved. hd_hw_tex: 408-600 polys per frame on the software shader (4 changing pictures: mod model
textures, constant), no plan/white/no room all 0; images 130-198, 30 of 256 MB. hd_3d_slim: HD 4460, DS 80-149 polygons
after the cut, and `hd_3d_ds_decode` re-decodes ~0 textures in the windows after the fade (464 texels during it, 147,
16, 0 after).
Reading: the hash-equality restore of 77823e1b never fires (the restored bytes are not the earlier bytes, or the palette
is never put back as it was), so the 22 slots stay replacement -1 and are drawn from the DS texture by the 3D's kept
decoded-texel table (hd_3d_ds_cache), which stops re-decoding after the fade: the DS polys (80-149, the characters and
sky, not the HD world) read black texels. That is consistent with the Phil/Jasmine shots (world HD intact, NPCs and sky
black) and with Roxas (mod model) fine; not proven on the host.
Changes (commit after 77823e1b):
1. Rule: a slot that earned a replacement by name KEEPS it across a palette-only change: while its texture's own name is
   unchanged (origin still maps the texels to the same file offset) and the palette is merely unnamed (no "@<palette>"
   in the new name). The HD art keeps its own colours (the fade is not applied to it). A palette with a name of another
   origin, or a rewritten texture, takes whatever its new name finds. (No hash equality needed any more.)
2. Safety net for the slots that stay on the DS texture: every palette-bytes change bumps khdays_textures_palette_epoch();
   native3d_deko3d.c flushes its kept decoded textures (ds_flush) when it moves, so a black decode kept from the fade is
   decoded again from the VRAM as it is.
3. Log: `textures: slot re-resolved: '<name before>' -> '<name after>', replacement a -> b (palette bytes changed|same)`
   for the first 8 per 300 lists, plus the existing 300-lists counters.
Tests: cutblack2_test now checks: HD replacement through fade frames and after the restore with bytes that never equal
the earlier ones; texture rewritten -> none; palette with another named origin -> none; blank guard. Sabotage (no keep,
no guard) caught.
What to look for next: `slot re-resolved` lines at the cut (names before/after; replacement a -> b should now stay >= 0),
`hd_3d_ds_decode` showing textures decoded again after the fade. If the DS polygons are still black, the culprit is the
decode itself (palette bytes in VRAM black after the fade): then log the texpal bytes of a DS slot after the fade.
