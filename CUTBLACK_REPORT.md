# cutblack report (branch fix-cutscene-black)

Real-time 3D cutscenes drew characters and parts of the world solid black once the
"Battle Objects Menus HD" pack was installed. Root cause found, engine + exporter fixed,
host test added with a sabotage mode the test catches.

## Root cause + evidence

A draw's replacement is matched **by name**, resolved from VRAM, not by a content hash.
`textures.c` keys each lookup by `(TEXIMAGE_PARAM & 0x3ff0ffff, PLTT_BASE)` = the texture's
VRAM slot + palette slot (`mark`, `khdays_textures_shown`). `name_of()` turns that VRAM into
a game file+offset via `khdays_origin_of_bank` (origin.c), and `khdays_names_texture` builds
`"<file>[#<entry>]/tex/<texture>[@<palette>]"`; `replacement_for()` then looks for
`graphics/<that name>.png`, falling back to the name with `@<palette>` stripped.

Two independent defects turn that into black cutscenes:

1. **Stale attachment after a VRAM rewrite (engine — the main bug).** A `(slot,palette)` is
   looked up once and re-resolved only when its VRAM bank's origin changes (`stale()`, driven
   by `khdays_origin_bank_changes`). `khdays_textures_shown` re-resolves such a stale entry
   **in place** — it overwrites `s->replacement` without changing `nseen`. But `mark()`'s
   per-list answer memo was invalidated **only on `nseen` change** (`memo_seen != nseen`). So
   after the game overwrites a slot with new character/world texels, `mark()` kept serving the
   **old** replacement from its memo, forever. When a cutscene's fade/silhouette helper
   (`ev/tex_black`, `ev/tex_noise`, …) is the first thing through a slot, its replacement stays
   glued to that slot after the game reuses it for a character or world texture → solid-black
   silhouette/regions. This is the "stays attached (stale)" mechanism in the task.
   Evidence: `mark()`'s memo clear (only `nseen`) vs `shown()`'s in-place `s->replacement`
   write; the session logs show `ev/tex_noise.nsbtx` reloaded in every scene-load burst of the
   failing runs, and the screenshots show per-texture black (correct geometry/alpha, black
   texels) exactly as a wrong replacement stuck to a reused slot would give.

2. **Wrong-palette export matched across palettes (exporter — "collide by name").** For a
   multi-palette texture whose material↔palette pairing is unknown, `export_world_textures.py`
   decoded with `palettes[0]` (arbitrary) and wrote the PNG **without** the `@<palette>` suffix.
   `replacement_for`'s no-suffix fallback then matches that one PNG to **every** palette of the
   texture. Files affected in the shipped pack (12, all multi-palette fmt 4 eye/mouth cutscene
   textures in `mo/mo`, which both failing scenes load):
   `mo/mo#61/tex/{hay_eye01,hay_eye02,hay_mouth01,hay_mouth02}.png`,
   `mo/mo#83/tex/{ol_eye01,ol_eye02,ol_mouth01,ol_mouth02}.png`,
   `mo/mo#84/tex/{pen_eye01,pen_eye02,pen_mouth01,pen_mouth02}.png`.
   (The other 13 unsuffixed PNGs in the pack are format-7 textures with no palette at all —
   legitimate, not this bug.)

Ruled out: the black `kakashi07/08/09` and `smog_*` exports are **genuinely black in the DS**
(verified against the extracted ROM's real palette bytes), and the sampled `ze_w00i`/`kakashi00`
exports use the correct palette. So the black is not "everything exported wrong" — it is the
stale attachment (#1) plus the wrong-palette collision (#2).

## Fix

- **Engine, `port/runtime/mods/textures.c`** (pure correctness, no setting): a re-resolution now
  bumps a `seen_epoch`; `mark()` drops its memo answers when `seen_epoch` changes as well as when
  `nseen` changes. Identical results for correct matches (a stable `(slot,palette)` still hits the
  memo); a slot reused for new texels gets the fresh replacement on the next list.
- **Exporter, `tools/mods/export_world_textures.py`**: when the pairing is unknown, decode with
  **every** palette and emit each under its own `@<palette>` name (never a single `palettes[0]`
  image with the suffix dropped). No unsuffixed PNG is produced for a palettized texture any more,
  so the no-suffix fallback can never match one texture's export to another palette.

## Proof

- `tools/tests/textures_stale_test.sh` (new, style of `shown2d_test.sh`, drives the real
  `khdays_textures_shown`/`khdays_textures_mark` across a VRAM rewrite):
  - `textures_stale_test: PASS (the stale replacement is dropped after a VRAM rewrite)`
  - `textures_stale_test.sh: PASS (plain passes, the stale-memo sabotage caught)`
  - Sabotage (`-DTEXTURES_STALE_SABOTAGE`, memo kept across a re-resolution):
    `textures_stale_test: FAIL (2)`, exit 1 — the test catches it.
- `texture_banks_test: ok` (existing `port/tests/texture_banks_test.c`, unchanged path).
- Exporter re-run on `ba/ch/ze/w_.p2` + `mi/ob/44.z`: 226 textures, known-case names unchanged
  (`ze_w00i@ze_w00i_pl`, `kakashi07@kakashi07_pl`), **zero** unsuffixed palettized PNGs emitted.

## settings.ini
None — both fixes are pure correctness (behaviour unchanged for correct matches).

## Risks
- The engine fix relies on `stale()` firing, i.e. origin.c seeing the game's VRAM rewrites
  (`khdays_origin_copy`/`clear` from `sdk_mi.c`/`io_regs.c`). If some texture-upload path is not
  tracked, a slot could still keep an old name *upstream* of the memo. Verify on hardware with
  `KHDAYS_TRACE_TEXTURES=1`: the failing cutscenes should now log a fresh
  `textures: <name> (param …)` re-resolution per reused slot rather than reusing the first name.
- Re-export the pack with the fixed `export_world_textures.py` to replace the 12 wrong-palette
  `mo/mo` eye/mouth PNGs; the engine fix alone does not change those already-shipped files.
- Memo is dropped wholesale on a re-resolution frame (rare — scene loads), so a small, bounded
  cost in extra hash lookups then; no change to steady-state speed.

## Commits
- `0fc263fe` — engine stale-memo fix + exporter palette fix + `tools/tests/textures_stale_test`.
