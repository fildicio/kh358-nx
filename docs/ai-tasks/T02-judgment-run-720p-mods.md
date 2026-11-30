# T02 — The judgment run: 720p, all six mods, real content, killer #2 soak

Size: one play session (~30–45 min). No code needed — uses the T01 NRO and the ini recipe in
`docs/ROADMAP-30FPS-720P.md` §2. This run is step 1 of T05, the baseline of T03, and the
battle/visual check the staged mods still owe.

## Setup

1. Ini per the roadmap §2 (delta: `hd_3d = on`, `hd_2d_dump = off`, `upscale = linear`;
   `session_log = on` stays for this run). `hd_2d_dump` OFF — canaries prove the pipe, this
   run judges the picture.
2. Mods on the card: `python3 scripts/stage-switch-mods.py --sd "/Volumes/SWITCH SD"` if any
   re-copy is needed.
3. Snapshot the crash reports (killer #2 watch):
       ls -t "/Volumes/SWITCH SD/atmosphere/crash_reports" | head -5

## Play

Title → menu wander several minutes (the historical deaths were ~1500 vblanks into menus) →
new game → the tutorial (the old missing panels!) → first field + a battle (portrait, HUD,
Walk, music, voices) → pause menu → one area change → back to the title.

## Verdicts to write into HANDOFF (with frame numbers / log lines, never impressions)

1. **B2 real content**: dialog face, tutorial panels, command menu drawn? (The canary is
   proven; this is the content judgement.)
2. **30 fps**: field's 300-frame lines at cadence; menus — name any compose/stall line over
   ~33 ms with its frame.
3. **Killer #2**: new crash report after the session? Yes → T05 path (b). No → not reproduced
   (one session is evidence, not proof — keep T05 open at lower priority).
4. **Hitches** (item 6): the area-change ms from the log; any 43–61 ms beat compose (item 12)?
   If they confirm as HD block regrow / texture fills, write the follow-up task then (spread
   the regrow over frames) — with the numbers.
5. **Mods**: Roxas Portrait follows HP / damage / dead clips; HUD sharp in menus (field stays
   DS-res until `hd_2d = all` or T03's verdict — expected, not a bug); Walk, music loop
   points, voices.
6. **`hd_3d_slim_ds` visual check** (item 5): any missing edge / hole / flicker → re-run that
   scene with it off to confirm, then leave off and note the scene.

## Acceptance

The six verdicts in HANDOFF; `session_log = off` in the ini once it passes.
