# Status, night of 13 Dec (read this first tomorrow)

## On the card now (build 76b4c985 = khdays-3dtrim-counts-1213.nro)
- khdays.nro = lever-arm7 HEAD: Pete fix, theater music, gpu2d_partial (+ mission-panel fix), file_cache, cpu_trim, gpu3d_trim (+ HUD-freeze fix), counters now print whenever the skip is on.
- settings.ini: gpu2d_partial = ab, cpu_trim = ab, file_cache = on, gpu3d_trim = ab (was on; set to ab so ONE log shows both windows), fast_clocks = off (460 MHz). Backups on card: khdays.nro.3dtrim-on-1213, settings.ini.before-3dtrim-ab, khdays.nro.partialfix-1213.
- Mods: new `0 HD CAMP & SAVE` (sorts first, wins); Menu Overhaul's layouts/campsave renamed `campsave.off` (only takes effect after a FULL game restart: mods are indexed at boot).

## Open bugs (need your test)
1. Pause menu in a cutscene (Continue/Skip): the 3D behind is torn (black triangles, tan wedge). Unknown cause: gpu3d_trim vs gpu_skinning vs older. Test: pause a cutscene in the ab run; the log's `gpu3d_trim: on|off` lines name the windows; if it only tears in "on" windows it is the skip. If you are unsure, set gpu3d_trim = off and repeat.
2. Save/load: new mod's list flashes then the Overhaul camp "save page" replaces it. After the restart with campsave.off, check. Agent `save` (branch lever-save, hd_save_list = off|on|ab) is making the setting decide it in code.

## Results so far
- 2D partial works: median 9.0 vs 19.6 ms (9 on/9 off windows); mission panel fix OK per user.
- 3D skip: no visible gain in medians (3D 9.9 -> 10.4, picture 11.4 -> 11.5, real frames 147 -> 153 per 300 vblanks: noise). Kept-frame counts were not logged (only printed in ab): now they are. Decide tomorrow from "3D kept X of Y" lines: under ~10% = not worth the risk.
- cpu_trim: negligible. file_cache: loads 695 ms -> 1.2 ms; stalls >=100 ms 81 -> ~6-13.
- Melon Mix: its Drive pack has NO Days textures (only Re:coded textures; Days has audio/cutscenes/subtitles). Nothing downloaded; cleaned.

## Agents running (all MiMo, own worktrees, never merged without review)
- khdays-port-ui (lever-ui-fixes, ui_fixes = off|on|ab): text hitch fix (font state kept), heart counter (step 3 committed); then tests + UIFIXES_REPORT.md. Still to do later: ally portrait B&W (Day 72 flashback) and missing combo-finisher "Y" prompt.
- khdays-port-save (lever-save): hd_save_list setting, Switch-safe HD save/load list. Report SAVELIST_REPORT.md.
- khdays-port-pic (lever-pic2, pic_fast = off|on|ab): picture pass (~10.8 ms) profile + safe cuts. Report PIC2_REPORT.md. Shader edits only if declared.
- Not merged: lever-2d-still (gpu2d_still; finished, needs review).

## Next steps (my order)
1. Read the new log: kept-frame %, pause glitch window, save screen after restart.
2. Review + merge ui, save, pic one at a time (dry run 0 shader lines, build, pre-flight, deploy, tell user).
3. Review gpu2d_still. 4. Cleanup (tell user first): symlink khdays-port-hwtex2, merged worktrees; keep khdays-port-up194.
