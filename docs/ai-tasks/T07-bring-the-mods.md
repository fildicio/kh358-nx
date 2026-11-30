# T07 — Bring the mods (everything on the "still to bring" list)

The long pole; the order below is value per effort. Stage with
`python3 scripts/stage-switch-mods.py [--sd "/Volumes/SWITCH SD"]`; mods live under
`sdmc:/switch/khdays/mods/`. **One mod per run**, each with an entry test — HANDOFF's list
(## Mods to bring) is the detail; this file is the order and the gates.

## 1. KH2 Roxas models (testable NOW)

HD PACK: outfits/forms (`P_EX110` + `W_EX010` motions), his keyblades (`ro_w*`), treasure
boxes, prizes. Mod models already go through the port's g3d (`models.cpp` →
`khdays_g3d_clip_polygon`) and the **native 3D draws them on the GPU**. Entry: one model in
one scene — visual check + the 3D's GPU ms in present.log against the 33.4 budget (KH2 models
have far more polys; close-ups may need the `hd_3d_keep` latch or T08). Check upstream first:
`Yokimitsuro/khdays-port` `development` #60 has KH2 models for the rest of the
Organization/bosses/party.

## 2. Twilight Town (testable NOW, but after the 30 fps work)

404 MB: stage `files/` + `graphics/` only — `studio/` (202 MB) stays off the card. KH2 maps
(tt02–tt37) replacing 13 `tt` rooms, new collisions. Watch: RAM (200 MB of PNGs), load
hitches (T02's item-6 numbers first), and the 3D ms (KH2 maps have far more polygons).

## 3. HD PACK fonts → menu layouts (5 languages) → kh2-prizes (Phase 3 2D)

The way in is **upstream's faster compose shader (#46/#67** — once per DS dot, unchanged
screens kept; "port the new shader, not the old one") plus what exists here
(`docs/HD_FONTS.md`, `docs/KH2_PORTRAITS.md`, `tiles2d.c`). T03's verdict decides whether
item 17's caches are also needed. Entry test each: one menu screen HD end-to-end before
broadening to the five languages.

## 4. HD cutscenes + theater BGM (Phase 4 — its own project)

6 GB: 140 `.mp4` (131× 720p, 2× 1080p, 7× 912×512, avg 5.4 Mbps) + subtitles + 105 theater
`bgm_*.ogg`. Needs a movie player: plan **H.264 720p re-encoded ~2.5–3 Mbps (~3 GB)** with
the hardware decoder or FFmpeg (MPEG-1/pl_mpeg would need ~2× the bitrate). Start only when
1–3 play at 30. **Quick win first**: map the 105 theater `bgm_*.ogg` as extra HD music — the
`replace.c` audio path already works; one `stage-switch-mods.py` extension.

## Acceptance (per mod)

Staged + seen in game + the frame budget logged + the HANDOFF checkbox ticked with the run.
A bad mod file must fail safe (the game's own asset stays), as Roxas Portrait and HUD already
do.
