# Handoff — Switch port (next agent, start here)

Read this first, then `PORTING_PLAN.md` (phases, targets, conventions).

## 10 Dec MIDDAY: the morning log read + four branches merged (tests/lever/perf/compress) -- deploy pending, wip-lower still out

**The morning play log (`logs/sd-1210-1034.log`) verdicts:** CPU step FIXED 32.6 -> ~7 ms
(skin 14.4->0.5, capture 14.4->3.9); `pic_fold = on` wins (3.7 vs 5.2 ms); **`hd_hw_tex2d = ab`
NEVER FIRED** (all 6 windows `off` -- the `++lever_turn` gate omitted it, so the A/B was wasted);
2D 22.1 ms + picture 3.7-8.9 + 3D 13.0 = GPU span 33.2 ms, short 5-8 ms in busy moments. The
pause gray bar + broken tutorials survived with `gpu2d_quads = off` -> pre-existing port bugs,
NOT the raster path (the user's lower-screen theory is wip-lower's lead).

**Merged to test-tex (`a496972a`), every test re-run personally by the architect:**
- `wip-tests` -- the acceptance yardstick: accept_pause/accept_tutorial FAIL on today's code
  (the screenshot defects as invariants; a fix is only "fixed" when they go green) +
  accept_lever_test.py (L1 gate coverage / L2 flip / L3 log-vs-behavior).
- `wip-lever` -- the root cause fixed: 11-flag literal gate (yardstick-enforced), hd_hw_tex2d
  moved bit 3 -> bit 0 (300-frame flip), gl_on/raster_on de-conflated, per-window L3 log truths.
- `wip-perf` -- gpu2d_pick.h: the variant pick as host-tested C; the gpu2d: lines say what RAN
  + "asked but dropped". Verdicts: `gpu2d_screen_rows`/`gpu2d_hoists` are net LOSSES as on-states
  (they drop empty-recovery and hw variants -- do not enable); 2D reaches ~10 ms only through
  `hd_hw_tex2d = on`.
- `wip-compress` -- `hd_565_image` (default off, ab): packed RGB565 sheets staged expanded so the
  hardware sampler can cover them (coverage, not compression). Compression verdict: the walk is
  latency/ALU-bound, BC-in-2D is shader-illegal -- bytes can't be squeezed further.
- Semantic union the architect made: lever's gate + log-truth win; both tallies kept (took/main_pick);
  khdays_gpu2d_turn_triggers gained gpu2d_pics (was a 10-term mirror of an 11-term gate -- the
  model-would-lie class).

**Pending:** wip-lower (the user's 2 bugs) still investigating; the integration build runs
(log /tmp/khdays-merge-build.log); deploy after tls-check + dksh-check + Built; then the card
re-measures `hd_hw_tex2d = ab` FOR REAL (16 windows: `gpu2d_split=on gpu2d_empty=on hd_hw_tex2d=ab`,
plus `hd_565_image=on` per COMPRESS_REPORT). Never both 2D ab flags at once (gpu2d_quads stays off).

## 10 Dec MORNING SUMMARY: five branches merged, QA-blessed, built and ON THE CARD -- what to test (read first)

**The card (test-tex tip, tls-check + dksh-check 82 modules PASS, NRO cmp-verified, staged):**
flags `gpu2d_quads = off` (LOCKED -- raster unproven), `hd_hw_tex2d = ab` (the 2D measurement),
`gpu_skin_sample = on`, `gpu_skin_fast = ab`, `capture_fast = ab`, `pic_fold = ab`, `wake_first = ab`,
`pic_buckets = on`, `pic_fast = on`, `hd_bc_align = off`, `gpu2d_pics = off`, `gpu_skinning = on`.

**The play session (one run judges everything):**
1. Regression by eye: HUD, tutorials (popups show AND close), pause menu, quit dialog -- must be
   PERFECT (they are on the compute path; anything wrong = tell the architect immediately).
2. `hd_hw_tex2d = ab` halves: look at hard edges / faint tile seams on the on halves (its known
   look deltas: +/-1 channel); clean = it becomes `on` and the 2D's SSBO walk dies.
3. Just play busy Twilight Town + a mission -- `step:`, `gaps:`, `phases:`, `pic:`, `hitch:` lines
   measure everything else. Then bring the card back for the log read.

**What landed overnight (all reviewed personally: tests + sabotages re-run on the architect
machine; QA_REPORT additionally gives 5/5 checklist and 9/9 suites on the merged tree):**
- **raster-pics (PICS_REPORT):** the raster 2D fault is in GPU realization below every host-provable
  surface (225 fuzzed frames + corner invariant pixel-exact; both composes share input bytes).
  `gpu2d_quads` STAYS OFF; `gpu2d_pics` is the Gate-5 A/B lever; the hardware bisect ladder
  (`hd_2d_gl = 3..9`) with its STOP rule is the only route back. Also: vertex-stride restore fix,
  `hd_2d_dump` element-record instrumentation.
- **step-skin (SKIN_REPORT):** `gpu_skinning` works (23,457 draws offloaded, CPU saved 11.35 ms);
  the 14.37 residual = `sk partial` crossing-triangle clip (~50%) + bookkeeping (~33%) + a
  diagnostic spike. `gpu_skin_sample = on` kills the spike (worst step 44 -> ~34 ms);
  `gpu_skin_fast` bit-identical (-0.3-0.8). Next levers named in the report.
- **step-capture (CAPTURE_REPORT):** `capture_fast` replaces ~50 full 21k-poly list walks with one
  sequence-token set (c3 marks 4.7 -> ~0.5-0.8) + dead-scan skips; staleness proven; expect
  `step:` 32.56 -> ~28. Quote-include lesson in the report (host `-I` masks wrong relative paths).
- **qa (QA_REPORT):** merges proven exact unions, 133/133 positional-init fields match, all 8 log
  formats verified, no correctness bug; findings F1-F4 documented (F2: `gpu_skinning` has no
  `settings:` echo -- verify from runtime lines).

**After the log read:** if `hd_hw_tex2d` wins -> `on`; if `capture_fast`/`gpu_skin_fast`/`pic_fold`
turns win -> `on`; then the frame math decides whether 30 FPS holds or the Gate-5 quads bisect
becomes mandatory (the 2D's 19.4 ms is the last big cost on the compute path).

## 9 Dec (night, the push): four agents in parallel toward the morning; acceptance criteria inside (read first)

**The night objectives (user's order: everything ready and functional by morning, no bugs):**
1. **raster-pics** (khdays-port-picfix, wip-raster-pics): prove and fix the raster 2D path's every
   defect class (labels, panel strips, popups/drops, stale-frame question) or prove the approach
   dead. `gpu2d_quads = off` on the card UNTIL it is fully proven -- two hardware tests failed.
2. **step-skin** (khdays-port-stskin, wip-step-skin): the step's skin 14.37 ms + pose + cloth.
   Puzzle: gpu_skinning = on was set yet skin still costs 14.37 -- resolve the contradiction.
3. **step-capture** (khdays-port-capture, wip-step-capture): the step's capture 14.42 ms. Picture
   shown must stay pixel-identical (staleness safety is paramount -- stuck-overlay history).
4. **qa** (khdays-port-qa, wip-qa): the second pair of eyes -- merge integrations, settings parser,
   always-on drift, log formats, all host tests + sabotages on the merged tree. Ruthless.

**Morning acceptance criteria:** the tree builds (tls-check, dksh-check, Built); qa's verdict says
safe; the SD carries the newest build with SAFE flags (gpu2d_quads = off, hd_bc_align = off,
hd_hw_tex2d = off, pic_fast = on, pic_buckets = on, wake_first = ab, gpu_skinning = on); HANDOFF
carries the morning summary; each landed flag has its A/B instructions. The user then plays once:
HUD/tutorials/pause must be perfect (regression), and the step:/gaps:/hitch:/pic: lines measure
everything else automatically.

**File ownership (merge order hint: qa last):** raster-pics owns gl2d/* + quads2d_plan.h +
compose2d_deko3d.c; step-skin owns skinning/animation; step-capture owns the capture path
(onescreen_switch.c/window_switch.c/onescreen_deko3d.c); qa adds only tools/tests additions and
flagged minimal fixes.

## 9 Dec (night): QUADS FAILED ITS SECOND HARDWARE TEST -- raster path broadly unproven; all four agent branches merged (read first)

**Second hardware test (22:30-22:47, sd-1209-2245.log) broke the quarantine theory.** FIXHUD's
KES_PICTURE gate fixed the first class, but the raster path ALSO mis-renders non-picture content:
labels at wrong places (overlapping text in the tutorial menu), gray/white/black panel bars (pause
menu), tutorial popups missing during play and stuck once opened, a stray line in the world.
Screenshots: SD Album 2026/12/09/202612092244-46*. `gpu2d_quads = OFF` on the SD (22:50) -- the
whole raster path is unproven until wip-raster-pics proves and fixes every class. NOTE the log's
speed: raster halves SLOWER than compute in UI-mix frames (33.4 el -> 18.55 ms on vs 50.7 el ->
13.51 ms off) -- the quads strategy may only win on simple frames; PICS_REPORT must answer this.

**Merged tonight (all reviewed personally -- tests and sabotages re-run on the architect machine):**
- wip-hud-fix (4cc5da68, FIXHUD_REPORT.md): the KES_PICTURE quarantine in khdays_quads2d_can.
  Root cause proven: the raster path's first hardware run ever (QUADS2D_REPORT Risk 1's owed proof).
  KEEP, but it is necessary-not-sufficient (see above).
- wip-pic-lw (PICLW_REPORT.md): the picture's 4.63 ms is within ~5% of the content floor -- STOP
  chasing it without new shaders. pic_fold (walked tiles join the slim rest dispatch) and
  pic_buckets (the split's fate counted; `animated` pictures unsplit cost ~14.6 ms on the first
  window -- the one picture lever left, needs a new shader). Both default off.
- wip-hitch (HITCH_REPORT.md): hitch_probe (stall split GPU/GAP/MIXED) + applet-focus context.
  19 runs, one hit each, always the run's last 10-35 lines -- the focus line answers cause vs effect.
- wip-idle-gaps (IDLE_REPORT.md): the `step:`/`gaps:`/`overlap split:` ledgers. HEADLINE: the busy
  game step is 32.56 ms of OUR work -- skin 14.37 + capture 14.42 + pose 3.31 + cloth 0.46 -- and
  slips to the 3-vblank cadence (the 20 FPS pacing hole). Next targets: skin and capture. Gap 2
  (4.1 ms "overlap") is a one-GPC accounting artifact. wake_first (default off) is the one lever.

**The morning state:** final merged build on the SD with `gpu2d_quads = off` (safe, proven path),
diagnostics ON (`pic_buckets = on`, `wake_first = ab`), `hd_bc_align = off`, `hd_hw_tex2d = off`,
`gpu_skinning = on` (already was). Play generates `step:`/`gaps:`/`hitch:` data even on the safe
path. The 30 FPS plan now: (1) wip-raster-pics must re-prove or kill the quads path, (2) skin ->
gpu_skinning verdict + capture slimming are the CPU-side pacing fix (the step must fit 33.3 ms).

## 9 Dec (17:2x): all three branches merged and deployed; quads' ab is the headline test (read first)

**3D risks closed** (wip-3d-risks, RISKS3D_REPORT.md, merged 7a677b0b): hd_copy_plan.h + hd_copy_test
(1188 cases / 3796 copies PASS; sabotage 42 checks FAIL) prove every copy's word alignment and
block-gap-freeness. REAL FINDING fixed behind `hd_bc_align` (default off): the placer could put a BC
picture's data at a mid-block base (odd word counts are routine); on pads to whole blocks. The SD has
`hd_bc_align = ab`. The narrower GPU wait was deliberately NOT coded: WFI is a 3D-engine method and may
not order the copy engine -- its design is in the report for a card A/B later.
**Also:** the pre-push hook blocked MiMo's 55 MB compose2d_split_empty_hw_cs.h (generated SPIR-V);
untracked + gitignored (compose2d_noel_cs.h's treatment; the committed .comp.glsl is the build artifact).
Never bypass the hook.

**The SD now (test-tex 7a677b0b, built and compared):** `gpu2d_quads = ab`, `hd_bc_align = ab`,
`hd_hw_tex2d = off`, `pic_fast = on`, `pic_probe = off`, `hd_hw_tex = on`. Next play session reads:
the `gpu2d: ... gpu2d_quads on|off` pairs (the make-or-break), `hd_bc_align`'s turns, and the eye check
of the 2D on the quads halves (Gate-5 owed). After the quads verdict: `hd_hw_tex2d = ab` (settings.ini
only) -- never both 2D ab flags at once (same 300-compose turn boundary).

## 9 Dec (16:3x): gpu2d_quads deployed at ab (the make-or-break); hd_hw_tex2d merged, off

**Merged and deployed** (test-tex d13688b7 on 4f1e205b, on the SD, pushed): `gpu2d_quads` (wip-quads2d,
QUADS2D_REPORT.md) and `hd_hw_tex2d` (wip-hwtex2d, HWTEX2D_REPORT.md). Build PASS (tls-check, dksh-check
82 modules). The SD has `gpu2d_quads = ab`, `hd_hw_tex2d = off`.
**Never run both 2D ab flags at once:** they turn on the same 300-compose boundary (compose2d_deko3d.c's
lever_turn), so together they only measure {on,on} vs {off,off}. Sequence: quads' ab first, then set
`hd_hw_tex2d = ab` in settings.ini alone (no redeploy).

**gpu2d_quads** (the 2D's make-or-break): elements and BGs as textured quads through the dormant gl2d
raster path (quads2d_plan.h; host test: 224 fuzzed frames pixel-exact at 1x/2x/3x vs the per-pixel fold;
sabotage 312 mismatches). Measurement: elements 7-10 ms of the 2D's 17-21. **Gate-5 hardware proof owed**
(3 Dec fault history; that A/B was never read back): watch the quads halves by eye -- a wrong-looking 2D
on those halves only = the raster path, and `gpu2d_quads = off` is the answer. Read the `gpu2d: ... 
gpu2d_quads on|off` pairs every 300 composes in present.log.

**hd_hw_tex2d** (merged, off): kd_hd_colour's SSBO walk as one bindless textureLod of hd_hw_tex's images
(host test PASS, sabotage 11 failures; compose.h regeneration byte-identical). NOTE the two agents'
measurements disagree -- quads2d_report: "HD reads free"; HWTEX2D_REPORT STEP 0: the HD walk is the
biggest slice (probe ablation -38 ms of 68.5 at 3x). The quads ab verdict first, then `hd_hw_tex2d = ab`
settles it. Look differences when on: ±1 channel at hard edges, faint 1-texel tile seams zoomed in.

**Still in flight:** wip-3d-risks (BC1 copy alignment proof + optional narrower GPU wait; its build
rebuilt after an include-order fix) -- merge when its report and build land.

## 9 Dec (14:15): pic_fast deployed at ab; the re-copy fix proven; the 2D resumed

**Proven on hardware** (logs/sd-1209-1359.log, 460 MHz): the re-copy fix (e3244cab). `copies` per 300 frames
138 -> 44 -> 0 -> 2 with "2 changing pictures left to the software shader". Whole-frame samples 14.9-29.8 ms
(median 17.5) vs ~48-50 that morning. The costs now: 2D 8.9-21.2 ms (top), picture 10.96 ms, native 3D 19.2
(drops 16). One "the picture took over 100 ms (the GPU slow, not hung)" hitch seen once: watch the next log for
a pattern before chasing it.

**Merged and deployed** (test-tex 18782144, on the SD, pushed): `pic_fast`/`pic_probe` from wip-pic
(PIC_REPORT.md, merged clean apart from union-kept settings/CMake entries). The picture's full tiles are drawn
by the slim onescreen_rest.comp instead of the generated onescreen.comp; the shader is proved texel-for-texel
against gfx/onescreen.h over 200 000 fuzzed texels (pic_rest_test.cpp; its sabotage: 121+78 texels differ).
Host tests PASS, sabotages fail as they must; build PASS (tls-check, dksh-check 81 modules). If the rest shader
would not load, the generated one draws the full tiles and the pic: line says so.
**Verdict (14:5x play session, logs/sd-1209-*.log): pic_fast WON.** Rest dispatch 3.4-7.6 -> 1.0-1.5 ms;
picture 11 -> 5 ms at the same workload (the pairs were 10.96 off vs 4.82 on at ~19-20% rest tiles). Picture
looked right by eye. The SD now has `pic_fast = on`, `pic_probe = off`. Leftover: lean+walk still ~2.5-3 ms
(hd_pic_split/hd_pic_walk's own cost).

**The 2D (MiMo, ~/Desktop/khdays-port-hwtex):** its runner died with the previous session at 13:49
("interrupted"); the same session (ses_da4f5263effeqT2TroimVyQD86) was resumed detached (nohup, log
files/hwtex2d-mimo.log). It committed the hardware-sampling work plus tools/tests/hwtex2d_test.c and is
measuring first (hd_2d_probe) to decide quads vs sampling. Expect HWTEX2D_REPORT.md.

## 9 Dec (13:25): status, the 30 FPS plan, running agents

**Deployed** (test-tex f82576db, on the SD and pushed): lock-on fix (raster3d_work.h, confirmed on hardware), clock log
(`clocks: now cpu X gpu Y memory Z MHz`), `hd_bc_more = on`, `load_boost = on` (FastLoad CPU boost only during loads;
first run: 3 `game_stall` boosts of 53-605 ms, gain not judged yet).

**Clocks:** the user's horizon-oc profile sets the GPU; the earlier fast runs were at ~614 MHz. The user allows at most
**460 MHz** from now on. At 460 in busy Twilight Town (logs/sd-1209-1311): GPU 2D 24-25 ms, 3D 27-29, picture 11,
overlap 14-15, frame ~48-50 ms (~20 FPS). Target 33.3 ms.

**Why:** the 3D decodes every HD texel in software from an SSBO (flat-white probe: models' time halved; BC bytes
19 -> 8 MB changed nothing, so it's the fetch chain, not bandwidth). The 2D emulates the DS 2D engine per screen pixel
(24 ms where a normal HUD costs 1-3). The picture pass costs ~11 ms where ~1-3 is normal. frame_gen is off.

**Plan (estimate at 460):** 3D hardware sampling 28 -> ~17, 2D 24 -> ~4, picture 11 -> ~2-3: ~23-25 ms a frame.

**Agents running** (each behind a default-off flag with `ab` A/B mode; merge into test-tex, build, deploy in `ab`):
| Part | Worktree / branch | Flag | State |
|---|---|---|---|
| 3D hardware sampling (Copilot hwtex2) | ~/Desktop/khdays-port-hwtex2, wip-hwtex2 | `hd_hw_tex` | 3 commits (images, bindless shaders, flag); finishing |
| 2D (GLM 5.3, opencode, log files/hwtex2d-glm53.log) | ~/Desktop/khdays-port-hwtex, wip-hwtex2d | `hd_hw_tex2d` | measuring first; if the per-pixel emulation dominates, replace it with quads + hardware sampling (`gpu2d_quads`) |
| Picture pass (Copilot picpass) | ~/Desktop/khdays-port-pic, wip-pic | `pic_fast` | measuring |
Reports land as HWTEX_REPORT.md / HWTEX2D_REPORT.md / PIC_REPORT.md in each worktree. If GLM runs out of credit,
finish the 2D by hand. uam: bindless works (`GL_ARB_bindless_texture`, `sampler2D(uvec2(dkMakeTextureHandle(img, smp), 0))`).

**Next:** merge each part when its report and tests pass; deploy with the flag at `ab`; read the A/B lines at 460 MHz;
then switch the winners to `on`. Copying build-switch/ or gen-nx to a new worktree needs its absolute paths rewritten,
or every shader rebuilds (and uam output changes).

## Loop

1. Build: `scripts/build-switch.sh` (Docker `devkitpro/devkita64`, Release `-O3`).
   It must print `tls-check: PASS`; a FAIL means the composer will crash at boot.
2. Deploy (SD mounted at `/Volumes/SWITCH SD`):
   ```sh
   cd "/Volumes/SWITCH SD/switch/khdays/"
   mv present.log present.log.prevN   # next free N is **50** (49 = the 3 Dec DS-fallback run;
   # one reuse mistake overwrote an old log -- verdicts survive in this file)
   cp <repo>/build-switch/khdays.nro . && cmp khdays.nro <repo>/build-switch/khdays.nro && sync
   ```
   The staged mods go with it: `python3 scripts/stage-switch-mods.py --sd "/Volumes/SWITCH SD"` re-copies
   `build-switch/package/sdmc/switch/khdays/mods/*` (HD Music, HD Voices, HD Soundpack V1, Walk, and the
   new **Roxas Portrait** + **HUD** graphics mods).
3. The user plays on hardware and brings the SD back. Evidence to read:
   - `sdmc:/switch/khdays/present.log` (frame times every 300 frames, thread pins/priorities, sound "dropped")
   - crash reports: `/Volumes/SWITCH SD/atmosphere/crash_reports/`
   - screenshots: `/Volumes/SWITCH SD/emuMMC/RAW1/Nintendo/Album/<yyyy>/<mm>/<dd>/`
4. Find the root cause from the evidence, fix it, and repeat.

## Rules learned the hard way

- **LP64:** the game's generated C assumed a 32-bit `long`. `scripts/normalize-gen-gcc.py`
  (`normalize_long`) rewrites `long` to `int` in the generated sources. Translator-level fixes go
  there; you can re-run it in place on `build/port/gen-nx/rewritten`. Sources are regenerated only
  if `build/port/gen-nx/sources.cmake` is missing.
- **3D registers:** `port/gpu/gpu3d.c` reads I/O as offsets from 0x04000000. A package's `io3d`
  starts at 0x04000300, so `onescreen_switch.c` builds a 0x400-byte register image (`raster_3d`).
- **Wide screen:** game 3D vertices are shifted by `(columns-256)/2`, and full-screen overlays are
  stretched (`placed_list` in `onescreen_switch.c`, ported from `port/host/render/gpu_raster3d.c`).
  `place_hud`/`place_all` (game-over and menu 3D shapes) are **not ported yet**.
- **Threads:** game on core 0, window on core 1, sound and the compose helper on core 2
  (`khdays_switch_sys_pin`). The sound thread is raised 2 priority steps
  (`khdays_switch_sys_raise`; lower number = higher priority on Horizon) so it isn't starved.
- **gpu3d state is `_Thread_local`:** the game thread (captures in `display.c`) and the window
  thread both rasterize.
- Controls (`window_switch.c` `pad_state`): the PC's KH2 preset by position (A attack/confirm, B jump, as KH 1.5 on Switch;
  R lock-on, ZR/ZL target, right-stick click = DS R, D-pad = command menu, right stick = camera);
  the DS layout, the two-screen present, diagnostics and the camera (rate, inversions, dead zone)
  come from `sdmc:/switch/khdays/settings.ini` (`profile_switch.c`, written with defaults when
  missing; the old flag files `dslayout`/`twoscreens`/`diagnostics` still work and win). No
  settings menu on the Switch beyond that file.
- Never commit game assets or the cover icon (`port/switch/resources/` stays local).
- The user's HD PACK (HD menus/HUD, KH2 models, fonts; built by the installer from their 1.5+2.5 and
  2.8) is in `data/mods/HD PACK` (gitignored). On the card it goes to `sdmc:/switch/khdays/mods/HD PACK`,
  but its pictures and models are only drawn once the Switch has HD 2D / GPU drawing (Phase 3).
- Commit trailer: `Co-authored-by: Copilot <223556219+Copilot@users.noreply.github.com>`

## State at handoff (2026-11-27)

Runs on hardware with HD (`hd_picture`, `hd_3d`, `hd_2d`), about 30 fps docked at best. Repo is the private
`fildicio/kh358-nx`; `main` is local and ahead, push only when the user asks.

Frame cost in the field (`present.log`; the last run starts at the last `settings: sdmc` line):
- 2D (`compose2d`, GPU pixels pass): **21–39 ms**, the biggest cost now
- 3D native draws: about 20–25 ms (the compute rest 4–5 ms)
- picture pass: about 8.5 ms; window thread "sequences" 12–20 ms

3D experiments, all behind `settings.ini` switches (`ab` = on/off every 300 frames, each timed in the log):
- `hd_3d_once`, `hd_zcull`, `hd_3d_cache`, `hd_3d_early`, `hd_3d_slim`: on; each gained at most 0.5 ms
- `hd_3d_probe` = ab splits the 3D cost: real 25, DS textures 23, no textures 14, plain colour 4 ms
- `hd_3d_cutout` (cut-out HD textures drawn once): **no gain**, off. The second pass is already cheap.
- Conclusion (corrected by `hd_3d_texprobe`, see the test log): the HD texel reads are NOT the cost.

**Superseded in part — where things stand on 29 Nov, 18:50** (details in the last dated section, just before
the test log):
- The field is ~30 fps at best at 384 MHz (the compose ~11 ms, the 3D ~12–14 + 4–5 compute, the picture ~8–12);
  **the stutter while moving (50–60 ms frames) is the complaint.** Dialog/clip scenes hold ~30 fps through
  `hd_3d_keep = off` (the 1x latch).
- **The game dies in scene 5 and in the menu on every build tried** — run 2 cleared the HD-3D stack; the common
  path is the 2D compose/content side. A dump run is on the card, not played yet.
- **A, B1 and B2 are closed by the user ("none of them did anything"); do not re-propose.**
- **23 source files and this file are uncommitted** (the 29 Nov work; HEAD is `1aa94431`). Do not reset or stash them.
- What to do next: items 15–19 of "To do, in order".

## 2026-11-27 late: the four performance fixes (read first)

User asked for: 1 lean DS shader, 2 decode only changed DS textures, 3 HD polygons drawn once, 4 2D as GPU quads.
**1–3 done** (`75cfe28e`). **4 measured, kept on** (`hd_2d_quads`, `b44f446b`; 28 Nov 0:08 run): the field's 2D
17.4–18.1 → 10.87 ms, its frames at the 33.8 cadence, no errors; the text-layer scenes (menus) keep their per-pixel
cost — the quads take only elements under nothing, never the layers (the test log's row).

- **Card now (27 Nov 19:35)**: build with fix 4 (`hd_2d_quads`: the elements as the GPU's quads over the composed
  picture, `compose2d_deko3d.c` + `quads2d.vert/frag` + `quads2d_fix.comp`), md5 `4e41082a19ccca7ea23d6c6b9db39b8b`.
  `settings.ini`: `hd_3d_ds_decode/lean/cache = on`, **`hd_2d_quads = on`**, `hd_bench = off`, `hd_3d_cutout = off`,
  `upscale = linear`.
- **The 16:5x run is read** (standing still in a field, 5.6 min: 2 bench cycles + most of a third): the test log's
  `hd_bench` scene-robust row and "The ~34 ms frame" below. Its log: `build-switch/present-2026-11-27-bench-run.log`.
- **Next for the user**: quads measured good in the field (2D 10.87, frames at the cadence) and stay on. Look at a
  dialog by eye (the log cannot see rendering): the worst menus still 2D 18.8–21.9 — text layers are a per-pixel
  cost the quads cannot take. If a dialog or the HUD looks wrong, `hd_2d_quads = off`. The next lever is the DS slim
  ALU (−5.4, the 3D): say "plan next" for it.
- **What a bench run's lines mean**: every test now runs as 6 pairs of 30-frame slices, its own setting beside
  its base's (old, or
  lean+cache+cutout for the 3D-part and 2D tests), 5 untimed frames at each switch; each line has the test's frame/GPU
  times, its scene (polys, native, rest, tile entries, sequences, 2D elements, sprites), its savings vs **its own**
  base slices, and how many pairs were kept + which scene count dropped the rest (>10 % apart = another scene).
  Trust a number only with most pairs kept and a field-like scene; the `cycle N done` table averages all cycles.
  Since the split each step is three lines: its times, then `vs <base>: base frame .. 3D .., saves frame .. 2D ..
  3D .. draws ..` (positive = the test the faster), then its scene and `kept/dropped` pairs (the dropped ones'
  markers named).
- **1 `hd_3d_ds_lean`**: `native3d_ds_lean.hlsl` (+ `_early`) = `native3d_hd.hlsl` with `NATIVE3D_DS_LEAN`: reads
  the decoded texels as RGBA8 through descriptor `DS_RGBA 11` (raster3d `DESCRIPTORS 12`), float maths, no decode
  of its own. 3.3 KB dksh vs slim DS 9.7 KB, 21 regs, no spill. Used per picture only when every DS polygon got a
  slot (`ds_misses == 0`) and no `ds_probe`. The decode now writes `r|g<<8|b<<16|a5<<24` (RGB already expanded by
  `fine`, header word 2); the slim DS shader unpacks the same.
- **2 `hd_3d_ds_cache`**: native3d keeps a hash of decoded textures (`DsTexture`: tex, pltt, first, pages, at).
  raster3d gives per-16 KB-page change serials (`frame.vram_serial`, 32 tex + 6 palette pages) bumped before
  prepare; an entry is re-decoded in place when one of its pages changed after `at`. Only new/stale textures are
  jobs; 0 jobs = no dispatch (slot 5 still bound). Flush when full, `fine` changes, or a prepared picture was not
  recorded (`ds_unrecorded`). Job word 3 = first thread << 4 | log2 width; word 2 = where in the block.
- **3 cutout**: no new code, `hd_3d_cutout` re-tested by the bench. **Bug fixed with the scene-robust bench**:
  `native3d_deko3d.c` noted a texture as a cut-out (`opaque_known = 3`) only if `hd_3d_cutout` was *already* on, so
  switching it on (settings or bench) had nothing marked cut-out to gain from; now noted always, used only when on.
- **Bench design** (`bench_switch.c`): each test = 6 pairs of 30-frame slices (control = its base's setting, then
  the test), first 5 frames of a slice untimed; scene markers per frame (`khdays_bench_scene`: polys, native, rest,
  tile entries, sequences from raster3d's in-flight frame; 2D elements + sprites shown from compose2d); a pair with
  any marker >10 % (+2) apart is dropped and named in the line. Rows: 1 lean / 2 cache / 3 cutout / 4
  lean+cache+cutout vs old; 5–10 (decode off, DS slim plain, no second draws, 3D all plain, 2D no elements, 2D no
  sprites) vs lean+cache+cutout. Checked off-device with a host harness (sequencing, drops, log format).
- **4 2D as GPU quads — design notes**: elements (`gfx/elements.h`) are NOT overlays; `compose.h`
  `kd_element_layer`/`kd_element_sprites` put them in a DS layer or sprite slot, so priority, windows, BLDCNT,
  master brightness and the split alpha (`kd_split`: K + F·3D, alpha 0 = not shown, else 1 + F·254) all apply.
  Their ~7 ms is `KD_PLACE_USED` forcing `PRE_EACH`: the whole stack composed N² times per DS dot under them.
  Exact plan (option A): CPU marks an element quad-safe (`quad_kind()` in `compose2d_deko3d.c`: BG slot, direct
  colour, its layer topmost, no overlapping sprite at ≤ its priority, no blend on it, no window, no brightness);
  compose skips those (a slot bit), then a quad pass draws them over `out_screen`: rgb = a·E + (1−a)·K,
  alpha A' = (1−a)·A + a/255 (needs dual-source blend or a compute pass reading the target), and compose must
  write 255 instead of 0 for "not shown" dots under a quad (0 breaks the formula). Decide A vs approximate (B:
  all on top) once the `gpu2d: quads:` line shows how many elements are safe.

## 2026-11-27 findings (read first)

- `hd_2d_probe = ab` (commit `6ff1123d`, parts left out on the CPU; the first shader-side probe
  `23136cc9` made compose2d 277 KB and faulted the GPU at the title: keep test code out of shaders):
  2D real 21.4 ms, **no elements 11 ms**, no HD tiles 21 ms, no sprites 21 ms. The 22 HD elements were
  half the 2D: each pixel looped over all of them 5 times.
- Fix `559344a0`: per-row element bitmasks (`KD_ELEMENT_ROW`, after the sprite rows, under `hd_2d_rows`).
  Measured: ~7 ms off the 2D (see To do 1).
- **Big catch:** the whole frame did NOT get faster when the 2D lost 10 ms (45.5 ms vs 42.8 ms real).
  Frame ≈ "settle wait" 33 ms + window thread 12 ms (picture 12.2 ms on the window thread, GPU picture
  8.5 ms). The 3D GPU (`gpu3d: native 25.2`, draws 23.8 ms) is the critical path, the 2D runs alongside.
  So 2D work alone won't raise fps; the 3D draws and the settle → picture chain are what to attack.

## 2026-11-27 hd_serial = ab result (standing still, 12:27 run)

3D after 2D vs 3D beside 2D: identical, whole frame 44.0-45.3 ms both, 2D/3D overlap 0.3 ms. The Switch
GPU time-slices the two queues, it does not run them together: **overlap is not a lever**. SD back to
`hd_serial = on` (honest timings). GPU per frame, serial: 2D ~17.5 + 3D ~25 + picture 8.4 = ~51 ms.
Only "make the GPU do less" is left: the 3D draws (23.8 ms) first, then the 2D (17.5), then the picture.

## 2026-11-27: the ~34 ms frame (task C), from the 16:5x run

- **The floor is the game's own cadence.** A package is made only when the game draws a new frame (`display.c`
  `khdays_display_vblank`: "the same frame again: nothing to draw"), and the field draws one every 2nd VBlank:
  2 × 560190 / 33513982 s = **33.43 ms = 29.92 fps** (`rate 1.0000`: DS time = real time; 300 VBlanks per `game:`
  line, `merged` 1 %). The cheapest row sits exactly there (`DS slim plain` 33.44). 60 fps cannot happen by design;
  "steady 30 fps" means holding 33.43 in every scene.
- **0.3–1.0 ms over it in the loaded rows because the GPU is full.** Per frame the three passes' spans (GPU stamps,
  2D → 3D → picture with `hd_serial = on`) sum to 2D 17.4–18.1 + 3D 10.9 + picture 8.4 = **36.7–37.4 ms against the
  33.4 ms period**, yet the period holds: ~3–4 ms of a frame's GPU time overlaps the next frame's (the timeline
  measures 2D∥3D and picture∥3D, both 0.0; picture(N−1)∥2D(N) is not measured). GPU work ≈ 33 of the 33.4 ms: at the
  limit, so a heavier scene drops frames (the 45 ms frames of the 3D = 25 ms runs).
- **The window thread is not the limiter**: 147–149 frames per 5 s beat, 6–13 ms of CPU each (`hd: … on the window
  thread` 5.7–7.8 ms; settle wait 3.0 = 2D 1.0 + 3D 2.0; GPU idle wait 2.8), the rest of each period in the
  `frame_ready` wait (5 waits a frame: four 5 ms time-outs of `session_log`, then the package's wake). One hitch a
  beat: the worst compose 43–61 ms (not found: a load, the beat's log work, or the SD commit).
- **So the lever is GPU work**, and the order is: 2D elements (6.8: fix 4), DS slim ALU (5.4), second draws (1.7),
  sprites (1.3); the picture pass (8.4) is a fixed cost.
- Measurement caveats: (1) `hd: the GPU's own timeline` samples 61–73 of 300 frames, never consecutive ones: its
  "GPU idle before the 2D" (97–128 ms) and "the picture and the 3D after it" mean nothing; the per-pass means and the
  span are fine (the bench's GPU numbers are the same samples). (2) The 2D's measured time moves against the 3D's
  (15.98 with `decode off`, 19.1–19.6 with the 3D plain): the DS VRAM the 3D reads seems to leave the 2D's texels
  warm in the L2, so the 2D alone may be ~16 ms. (3) `cache` without `lean` (row 2): frame 35.1–37.8 with the
  *shortest* span (35.7–35.9), a stall outside the GPU in that combination only (lean+cache+cutout is 33.9–34.1).

## 28 Nov: the DS folds; the clock lever built, then refused

The lean/slim shaders' DS modulate folded exactly -- (t+1)(v+1)−1 as tv+t+v, (ea+1)(av6+1)−1 as
ea·av6p+(av6p−1) (native3d_hd.hlsl; all small whole numbers, so equal) -- a couple of instructions a
DS pixel, the first slice of the 5.4 (item 13 has the next). The `gpu_mhz` settings.ini lever was
also built in this session -- and taken back out at the user's word: **no clock raising**. The GPU
keeps the console's own clocks, as it always had (handheld 384, docked a game's 768; the `switch_sys.c`
comment says "never raised past it" and stays true). Every GPU cut must come from the shaders and the
geometry now, and they are worth the full amount at 384. The shader chain is restored either way:
DXC (the Linux build through Docker, the same 1.9.2609.5 as the committed headers) in `~/tools/dxc`,
`PATH=~/tools/dxc/shim python3.15 port/tools/build_shaders.py <names>`, then
`scripts/gen-switch-compute.py <name.frag ...>` (the stock python3 is 3.9; `write_text(newline=)` is 3.13+).

## 28 Nov (later): the dialog stall is the GPU's, and `hd_3d_keep` had the frame-rate-first switch off

The four CPU cuts of 27-28 Nov landed and were measured against the same dialog scene (pre-fix
`present.log.prev15` vs the 28 Nov run, per frame at 5-6 fps): HUD collect 27-38 ms a block ->
0.7-3.1 (the UI probe replay), elements 3.2 -> 2.4, skin 3.3 -> 3.4 (no change: the talking
characters pose every frame, so the replay rightly does not skip), text collect unchanged
(dialog text types letter by letter; the glyphs really change every frame). The frame stayed
176 ms (263 pre-fix): **the stall was never CPU.** The phases sum to ~19 ms and the window thread
waits 68 % of the second; before the stall the GPU ran 2D 16.6 + 3D 17.1 + picture 8.0 serial
(`hd_serial = on`; overlap is not a lever, the 12:27 run), and no gpu3d/gpu2d/hd line prints inside
the stall because those trigger every 300 calls, which is 51 s at 6 fps. The prime suspect is the
3D at 3x with three close-up HD models; second the dialogue 2D under `hd_2d = all` (the text layers
keep the per-pixel pass, fix 4 takes only elements under nothing).

The user asked for a 30 fps lock: nothing to lock -- the game's own cadence is every 2nd VBlank
(33.43 ms, "the ~34 ms frame" below); what is felt is slots slipped over budget, and in dialogs the
GPU explosion above.

**SD settings.ini now `hd_3d_keep = off`** (value only, no build; read once at the game's start, so
a relaunch is needed). With `off`, `raster3d_deko3d.c` drops the 3D to 1x when one frame's GPU 3D
goes over 100 ms or three running over 60, and logs `gpu3d: the 3D at 3x took .. ms ..: the 3D at
1x from now on` -- the dialog's true 3D cost, the number no run has yet printed. Session latch
(safe: the field's ~11 ms never trips it, so the field keeps its sharp 3D). Next run, read the
dialog's `window: .. ms each`: if it holds ~33.4, done; if ~40, A/B `hd_2d = on` (menus only, the
dialogue 2D falls to the DS's size); if the stall survives both, add a time-triggered print to the
gpu3d/gpu2d/hd lines and rebuild.

## 28 Nov (night): task A — the clip volumes drawn natively (the dialogs' 3D at 3x)

**Removed 29 Nov — none of this stands** (the section below): three builds never got the coat and
Roxas's face right on hardware, and the code is back at HEAD. Kept here as the record of the attempt.

The latch had measured the dialog's 3D at 3x: 206.4 ms, native 1.8 + compute 204.4 — the whole
list went to raster3d.comp because one clip volume opened it (`khdays_native3d_nx_count` split
at the first `KHDAYS_G3D_CLIP` polygon, and the volumes are sent first). `native3d_deko3d.c`
now draws them itself, with the depth and stencil the compute path keeps per pixel
(raster3d.hlsl `cs_main`), no new shaders:

- **the count** (`COUNT`): the volume's triangles into the stencil, INCR per cover — a pixel two
  cover is inside the volume, as the compute's two grown ones (the GPU's fill rule leaves no
  pixel of a shared edge to neither, so no growth is needed; the one triangle's sliver along
  the silhouette does not reach two, which kills the rim of wrongly occluded room the first
  build had at the coat's edge).
- **the inside** (`INSIDE`, a negative key like the rear plane's): the volume's triangles,
  colour black alone, no depth write — the coat's inside, under everything drawn after
  (`lay_clip_inside`), gated on the count (stencil GREATER_OR_EQUAL the clear id + 2).
- **the wall** (`WALL`): the volume's triangles again, depth-only (LESS keeps the nearest), the
  same count gate. From there every other polygon's own depth test leaves the room out inside
  and behind the volume ("left out behind that depth"); a wall in front of the coat still
  covers it. **The count taken back off** (`UNCOUNT`, DECR) after it, the stencil where the
  rear plane's clear put it, for the ids the walk writes.
- **the owner hoisted**: the coat's opaque polygons (`KHDAYS_G3D_CLIP_OWNER`, not translucent)
  drawn after the wall, depth ALWAYS + write (`KEY_CLIP_A`): over the wall or the rear plane,
  the same result — the compute's "the coat drawn on the rear plane, inside its volume". Their
  second (translucent) draws stay at their place in the list, and never fail the wall: the
  compute never leaves an owner out (`G3D_UNCLIPPED` takes owners), so they draw with the
  depth test taken as it is (`KEY_CLIP_T`, bit 20) — the first build gated them behind the
  wall's near depth and the coat's and Roxas's face's shaded (translucent) passes vanished
  into the black inside.
- **the fix** (`FIX`): the volume's triangles a last time, depth EQUAL — where the wall still
  stands at the end (no polygon wrote over it), the inside's depth output becomes the volume's
  near one (raster3d.hlsl's last step).

`count()` no longer holds clip volumes back; a native sequence or a shadow receiver still does,
and a list that mixes them with volumes goes to the compute whole (the resumed compute never
sees the volumes past the split). Each stopper is named once in present.log now:
`native3d: the 3D list left to the compute from its polygon .. of ..: a native sequence / a
shadow receiver`, and the mixed case `its clip volumes go with it: the whole list`.

Known deviations from the compute path (to check by eye): where the wall stands at the end the
inside keeps the rear plane's polygon ID where raster3d.hlsl writes the last owner's (a dot or
effect keyed to the coat's ID over its inside); and the volume mesh's T-junctions, if its strips
and caps share no vertex, can leave a pixel to neither side. The first build's three deviations
are gone with the count gate and `KEY_CLIP_T`: the 1-px rim of wrongly occluded room along the
coat's silhouette, the translucent owner passes (Roxas's face) eaten by the wall, and the
owner-hoist/clear-id stencil ordering. `KEY_CLIP_A` took key bit 19 and `KEY_CLIP_T` 20 — the
wrap variants (item 13) must take 21-22.

Deployed: NRO md5 `cf3f9e6e` (22,418,623 bytes, 22:25), card copy byte-identical,
`present.log` rotated to `prev16`. **SD `hd_3d_keep` back to `on`** — with it off the 1x latch
would mask this work; it is read once at the game's start, so a relaunch is needed.

Redeployed with the model fix (23:58): NRO md5 `5dd1e7f9bc5eb238cf8a7186aa9d02da`
(22,418,623 bytes), card copy byte-identical, `present.log` rotated to `prev17`. The three
count passes add ~2 draws a frame (the volume's triangles are the coat's size on screen); the
measured 14.4 ms native 3D and 4.64 ms compute share should not move. Check by eye: the coat's
edge against the room and Roxas's face in a hooded cutscene — the rim and the eaten translucent
passes were the two symptoms the first build showed.

Next run, read: the dialog's `window: .. ms each` — with the 3D native it should hold ~33.4 at
full 3x sharpness, and the latch line `the 3D at 3x took ..` should not print in those scenes
any more; the new stopper lines name anything still held back; and check the coat by eye (the
deviations above are the suspects if its edge or inside looks wrong). If a dialog still prints
the latch, read its `native .., compute ..` — the compute share is what still falls back.

## 29 Nov (later): the native clip handling removed — the coat and Roxas's face never came out right

The user played the 01:05 build and the coat and Roxas's face were still wrong — three attempts (the first stencil passes, the model fix, the owner hoist before the wall) never got them right, and the dialogs' gain was not worth another round. **The whole task is removed**: `native3d_deko3d.c` reverted to HEAD (`1aa94431`) — the stencil passes, both owner hoists, the `KEY_CLIP_*` keys, the stopper logging, all of it. A clip volume again splits `khdays_native3d_nx_count` and sends the whole list to the compute; the dialogs' 3D prints the 1x-fallback latch again, exactly as before 28 Nov. Item 14 is closed as tried-and-removed; do not retry without a new idea.

What stands from the same session:

- the cutscene early-out (`raster3d.hlsl`): the `tile/first/last` loads hoisted above the `resumed()` reads, `if (resume != 0u && first == last) return;` before them — the resumed compute (every dialog again now) no longer walks the upscaled tiles that hold no polygon. Both artifacts regenerated (`raster3d_cs.h` by `build_shaders.py`, `raster3d.comp.glsl` by `gen-switch-compute.py`); the other `*_cs.h` the same run re-emitted with this machine's dxc were reverted (their HLSL unchanged, their `.glsl` twins match those bytes).
- the mods on the card: `stage-switch-mods.py --sd` copied all six (HD Music, Voices, Soundpack, Walk, **Roxas Portrait**, **HUD**) — card copies done, the battle/visual checks remain.

Deployed after the revert (29 Nov): NRO md5 `9e724769d283e205383fda90b07d705f` (22,414,527 bytes, 7 KB smaller than the 01:05 build), card copy md5-identical. The failed-test `present.log` is preserved as `present.log.prev19`; the mods on the card were left untouched. Check by eye: only the mods — the coat, the face and the dialogs are the compute's again, exactly as before 28 Nov.

## 29 Nov (night): task C (lean picture pass) + B1 (the compose's "only the 3D moved" skip) + native 720p/1080p

The reverted build verified, so the working tree kept its six mods and gained three changes. All three
artifacts regenerated through the chain: `PATH="$HOME/tools/dxc/shim:$PATH" python3.15
port/tools/build_shaders.py onescreen compose2d`, then `python3.15 scripts/gen-switch-compute.py onescreen
compose2d`, then `scripts/build-switch.sh` (tls-check PASS). **Note the PATH: the shim must be PREPENDED —
`PATH=~/tools/dxc/shim python3.15 …` (as written further up in this file) *replaces* the PATH and
build_shaders.py then dies on `spirv-cross not found`, leaving the committed `*_cs.h` stale while the gen
script happily re-emits the old GLSL from them.**

- **Task C — the lean picture pass** (`port/gfx/onescreen.h`, `onescreen.hlsl`): a tile whose CPU lists
  hold no shape at all, or exactly one of the plain class (no flag but `KOF_LOWER`, no keys, sx and sy
  ≥ 1 — the big screen rectangles everywhere), now runs `ko_pixel_lean`/`ko_ground` instead of
  `ko_pixel`: the source's one texel, and the 3D (`x3d_at`) and the backdrop (`backdrop_at`) read
  only where they can show — the 3D only when the shape's screen is the 3D's and its split alpha is
  above 1 (`ko_over3d` is `K + F·X`; alpha 1 means F 0 means K alone), the backdrop only when the 3D
  does not show. `ko_pixel`'s tail became `ko_rule`, shared, so the lean path is its walk verbatim. The
  classification is per tile in `cs_main` (cull 2 only, `hd_cull` default), so no CPU change; a frame
  whose 3D list has an over-2D polygon (`KHDAYS_G3D_OVER_2D`, scanned into the new `over2d` param —
  the cbuffer's old `unused6`) keeps the full walk, which blends such a 3D over a shown shape.
  `gen-switch-compute.py`'s `scale2d` now patches **every** inlined `source_at` read (the lean pass
  added a second; the old "found once" check would have failed). Expected: the field's picture pass
  8.4 → ~2.5, every scene.
- **B1 — "only the 3D varies"** (`compose2d.hlsl`, `compose2d_deko3d.c`): engine A is recomposed every
  frame only because `layer3d` moved — but in split form the compose's whole 3D dependence is each
  dot's alpha+moved bits (`kd_split` composes with `fine3d` 0; the picture pass adds the 3D's own
  colour at its finer scale). When the engine's 2D inputs are all as they were (`engine_same` with
  layer3d left out, the new `two_d_same`), the dots' pass runs with `part` bit 27 and skips every dot
  whose stored bits (in `pre`'s verdict word, bits 8–13) still match — bit 2 set in the verdict tells
  the read pass its pixels are composed already. Dots under a quad never skip (`hud_width` carries the
  quads' count — dead as the HUD's own on the Switch — and each record's rectangle is read): their
  pixels are the composed base under the element's draw, which must be given fresh again. Engine B
  needs none of this: with its 2D unchanged `engine_same` already reuses its image whole. Expected:
  the field's 2D 10.87 (dots 4.70) → ~6–7.
- **Native 720p/1080p — the "everything looks bad" was the card's own settings**: `hd_scale = 3` grew
  576 lines to 720/1080 and `hd_scale_docked = 4` grew 768 to 1080, linearly. The card now has
  `hd_scale = 0`, `hd_scale_docked = 0` — the ini's own "the display's": handheld 4x **supersampled**
  (768 shrunk to 720, crisper than a native 3.75) and docked 5x (960 grown ×1.125 to 1080), upscale
  `linear` kept. Cost: the picture pass ×16/9 handheld, ×25/16 docked; C pays for it, the 3D does not
  — the field's `hd_3d` frame rate will drop (`hd_3d_keep` holds N; `hd_3d = off`, or `hd_scale` back
  to 3, are the rollbacks, ini-only, no rebuild). **FSR checked**: `present_easu.frag.glsl` is a
  faithful FSR1-EASU port, but EASU is edge-adaptive for 3D content — on DS pixel art it rings, and
  with the picture at the display's own resolution there is almost nothing left to grow (docked
  960→1080 ×1.125 is fine linear). Keep `upscale = linear`.

Deployed 29 Nov ~01:20: NRO 22,414,527 bytes, card copy `cmp`-identical, mods re-staged,
`present.log` rotated to `prev20`. Check on hardware: the field standing still — 2D ~6–7 ms (was
10.87, dots were 4.70 of it), picture ~2.5 (was 8.4); then the HUD text on both screens for the
skip's correctness (engine A's 3D-edge dots recompose, everything else keeps — any smearing or stuck
dot is a bug in the bits/quad guard, both in `compose2d.hlsl`'s PASS_DOTS block); and the resolution —
handheld should look markedly sharper (supersampled), docked sharper but watch the field's frame
rate. If the picture looks wrong anywhere, `hd_cull = 0` (ini) turns the lean pass off without a
rebuild.

**Next in the plan, not in this build — the menus' elements under text (menus 2D 22 → ~8, "Large"):**
the quads take only elements under nothing; the menus' are under the text layers, so they stay in the
compose and every dot with one is PRE_EACH (the 18.8–21.9 ms). The design: give the priority bands
their own targets — the quads render each band's elements into a 2x RGBA image of the band (the draw
order within it as `kd_element_layer` stacks them), the compose reads the band image as the layer's
colour (`kd_element_layer` becomes one texel load, not a per-pixel element walk), and the text
composes over it naturally by its own priority. No `KD_PLACE_USED`, so every dot goes back to
PRE_SAME and the once pass does the whole screen. Open questions: the band count (the slots'
priorities vs the four BG bands + OBJ), the blend of a pre-rendered band against the DS layer's own
colour (src-over of the accumulated band ≈ `kd_element_layer`'s "first opaque wins"; translucents
differ), and the targets' memory (five 2x RGBA images). The `KD_QUAD_AT` record layout
(compose2d_deko3d.c) is the input list, as in the skip pass above.
**29 Nov (night) — the results, from `present.log` (01:57 run, 4x handheld, hd_scale=0): the batch
took, the menus are fixed, the field got WORSE, and the expectations above were wrong.**

- The ini and build took: `hd_scale=0/0` echoed, 4x (1368x768, 342 columns x 192) supersampled to 720,
  lean tiles listed by the CPU (`hd_cull=cpu` is the cull-2 path the lean pass needs — correct),
  `hd_2d_quads` on. Menus/title: composes 1.2-1.7 ms each — B1 + lean + quads all healthy there.
- **The lean pass saved nothing in the field.** The picture pass measured 13.7-14.6 ms (old 8.2 at 3x
  = pure x1.78 pixel scaling, zero savings). Its cost is the Nx compose floor itself (a 0-shape title
  picture costs 11.56 ms at 4x), not the 3D read the lean tiles skip; and in the field the 3D covers
  nearly every tile anyway. B1 never applies in the field by design (the HUD recomposes every frame).
- **The field is GPU-oversubscribed and the present collapses.** `hd: the GPU's own timeline` in the
  field: 2D 24.7 + 3D 9.4 + picture 13.7 = **48.2 ms per package vs the 33 ms/30fps budget**. The
  queue backs up, the window thread's composes stretch (69 -> 79 -> 294 -> 300 ms, the settle wait
  inside `khdays_onescreen_switch_frame` draining the backlog), and the display shows **3-13 fps in
  the field** ("really stiff"). This was NOT caused by the batch alone: prev19 (old build, 3x) already
  composed at 46-55 ms, prev20 (new build, 3x) at 42-82 ms GPU spans with the 3D spiking to 55.6 ms in
  heavy scenes (2570 polys) — `hd_2d = all` makes the FIELD's compose run at 2x (18-26 ms) and
  `hd_3d_keep = on` disables the raster3d's own fall-back-to-1x safety. The 4x res (x1.78 on picture
  + 3D) pushed it over the cliff.
- **Not a 30 Hz mode.** The display is 60 Hz (no 30 Hz exists on Switch); the game's own logic paces
  at 30 fps by design (every-other-vblank, `wait:` lines ~30 iterations/s). The stiffness is the
  field's present rate (3-13 fps), not the refresh rate.
- **Roxas Portrait: staged, loaded, used — and soft by draw path, not staging.** All 5 files cmp-identical
  on the card; the session log has `kh2 portraits: loaded .../portraits.json` and `kh2:portrait:Roxas:player
  from roxas.bar`. The portrait is a sequence image rendered at `hd_2d_scale=2` ("the size compose2d
  reads them") and compose-kept ("layer above", under the HP text), so its HD source (2112x840 sheet)
  is squeezed into a 2x image and linearly blown up x2 to the 4x picture. At 3x the gap was 1.5x, at
  4x it is 2x — more visible now. **Design note for the bands task below: the band targets must be
  at the picture's N (4x/5x), not 2x, or the portrait/HUD stay soft even after the fix.**
- **Levers, ini-only, in order:** 1) `hd_2d = on` — the field's compose falls back to 1x (the `npolys
  <= 64` guard keeps the menus at 2x), the biggest measured item; the field's HUD visuals barely
  change (the HUD mod is quads/sequence images) but the portrait may soften one notch more. 2) If
  heavy scenes still choke (the 3D's 55 ms spikes): `hd_3d = off` (models at 1x, DS-soft) or
  `hd_scale = 3` (the picture back to 1026x576, keeping the menus' wins). Expect the field's total to
  land under ~33 ms only after at least one of these. 3) The picture pass's ~11.5 ms 4x floor and the
  3D's scene spikes are the real code targets (after the menus' bands task).

## 30 Nov (early): the hd_2d=on test's verdict, the ini restored, and task B2 built

**The 02:09 boot (present.log, `session-20261129-020936`) ran the lever-1 test properly —
`hd_2d=on` echoed — and both of lever-1's claims above were wrong:**

- The field's 2D span did fall as predicted — 24.7 -> **7.1-8.4 ms** — but the frame stayed over
  budget: `2D 8.4 + 3D 12.0 + picture 14.3 = 35.0 ms`, and the heavy beats `2D 7.1 + 3D 34.3 +
  picture 15.0 = 56.8 ms`. **The field is now the 3D's and the picture pass's** (the 3D spikes to
  34.3 ms at 4x in 2111-poly scenes); composes 32-146 ms (worst 388), so it still feels the same.
- **The field's HUD text is compose-drawn, so at 1x it is unreadable** — the picture pass blows the
  1x compose x4 and the HP numbers/mission text collapse. "The HUD visuals barely change" was wrong.
  `hd_2d = all` restored on the card (the text must stay HD; the field's 2D cost goes away in code
  instead — see B2 below). Lever-1 is dead; lever-2 (`hd_3d=off` / `hd_scale=3`) is the only ini
  lever left for the field.

<!-- B2SECTION -->

**Task B2 built (the menus' elements under text as per-slot band images; `Menus 2D 22 -> ~8`).**
The elements that a text layer can show over (the "layer above" ones) leave the compose's per-dot
walk and are drawn by the GPU's quads into per-slot band images, which the compose reads as the
layer's colour:

- **The atlas**: one RGBA8 image, 8 blocks of 256x192 at `nx.largest` (an engine's four BG slots'
  own; ~25 MB at 4x, ~39 MB docked), made in `open_nx` beside the screens (descriptor 5, `u6`).
- **The draw**: the SAME `quads2d.vert/frag` shaders, the SAME record list at `QUAD_AT` (the band
  records appended after the over-picture quads', each slot's own lowest first), drawn per slot via
  `dkCmdBufDraw`'s `firstVertex` range into its block (`viewport.y = block * 192 * N`). The
  fragment's DS place now comes from an interpolated `vec2 ds` the vertex emits, so a band draw
  needs no N of the draw's own — the atlas' N is its own, whatever `scale2d` is. Src-over whole
  RGBA; the deko3d 0.5.0 alpha-dst bug is harmless here (the alpha's destination wants the same
  `InvSrcAlpha`).
- **The clear**: `quads2d_band_clear.comp.glsl` (new, built like `quads2d_fix`), before the draws,
  clearing each used block's rectangle = this frame's drawn extent **unioned with the last composed
  frame's** (kept per engine/slot, updated only on a real dispatch — the frames between reuse the
  image without drawing). Everything past the rectangle is never read.
- **The compose read** (`compose2d.hlsl`, guarded by `part` bit 28 — the PC never sets it, binds a
  dummy at `u6`): `compose.h`'s `kd_element_layer` takes a band form — the slot's atlas texel at
  the pixel's place, premultiplied colour + cover in alpha, the walk's exact algebra (opaque = the
  walk's first opaque texel; 0<a<1 over the layer's own colour, or see-through when the layer shows
  nothing). The head at `BAND_AT 32768` (the atlas' N, the slot->block nibbles, each slot's
  rectangle in atlas texels) is inside the desc binding's existing extent.
- **The verdict**: the dots pass reads the dot's whole NxN block of each banded slot: one texel all
  over it -> the dot is composed once (PRE_SAME, replicated — the panels' solid interiors are
  cheap), anything varying -> `KD_PLACE_USED` -> PRE_EACH, its pixels recomposed each at its own
  place with ONE band load instead of the walk. **That is where 22 -> ~8 comes from**: not fewer
  composed pixels — the walk (both passes' dominant cost) is gone, and the solid interiors
  replicate.
- **Scope**: bands engage when `hd_2d_quads` is on and the compose's N > 1 (any scale — the load's
  texel rule `floor((x + sub) * atlas_N)` handles the ratio; at the current settings both the menus
  and the field compose at 2x, so both get the cost cut). A slot keeps the walk for ALL its records
  when any of them is a one-screen picture record (its place can be past the split's 256 columns)
  or past the room; the sprite-slot and picture records always stay walked (the sprites' half-alpha
  rule the draws do not model — a followup if the game ever needs it). The CPU fallback and the PC
  are untouched: both compose from the package's own description, all records walked as before.
- **The B1-skip and the reuse are sound with bands**: the lists and head are derived from the
  records (same desc bytes -> same bands), the skip's `quad_here` still tests only the over-picture
  quads (`hud_width` = their count alone), and a reused engine's stale blocks are only read again
  after a clear that covers them. `engine_same`'s memcmp needed no change.
- Files: `compose2d_deko3d.c` (the atlas, the lists/head, the clear + band draws in submit),
  `compose2d.hlsl` + `compose.h` (the band form), `quads2d.vert/frag.glsl` (the `ds` varying),
  the new `quads2d_band_clear.comp.glsl` + `port/switch/CMakeLists.txt`, `gfx_render.c` (the PC
  binds a 7th dummy image; its pipeline count 6 -> 7). Artifacts regenerated: `compose2d_cs.h`
  (dxc), `compose2d.comp.glsl` (gen-switch-compute), the dksh by the Docker build.
- **What to look for on the hardware**: the `gpu2d: bands: N elements a frame...` log line; the
  menus' 2D span in `hd: the GPU's own timeline` falling (the 22-class cost toward ~8); the menu
  text/panels pixel-identical to before. A wrong stack order or a stale band shows as a panel edge
  or a ghost — the first suspects: the `firstVertex` semantics and the rect-union clear. The
  field's present rate will NOT change much (its 3D + picture dominate); that remains lever-2 or
  the picture-pass/3D code work.
- **The uniform layout is one 0x100-aligned page per band uniform (the 29-Nov-night fix —
  never pack them back)**: `dkCmdBufBindUniformBuffers` rounds every bound size up to 0x100,
  and a debug build's `checkBuffers` (`cmd_bind_common.cpp:169`) requires the address
  0x100-aligned (`DK_UNIFORM_BUF_ALIGNMENT`) — a Release build skips the check and the GPU
  raises the method error instead (`[b197:8e2]`, the graphics/vertex constbuf bind, at scene
  5's first banded frame). The first layout had the rect words at `AT_BAND + e*0x40 + s*0x10`
  and the nine `Base` words at `AT_BAND + 0x80 + i*4`: no base aligned, and the e=2 rect row
  (0x980–0x9bf) wrote over the base words (0x980–0x9a0). Now `AT_BAND_RECT(e,s) =
  AT_BAND + (e*4+s)*0x100` (16 pages, 8 used, 0x900–0x1900), `AT_BAND_BASE(i) =
  AT_BAND + 0x1000 + i*0x100` (9 aligned pages, 0x1900–0x2200), `AT_CMD` 0x1000 → 0x2200.
  Full story and evidence: the 29-Nov (21:00) section below.

### 30 Nov (evening): B2's first hardware run — both suspects confirmed, both fixed

The 17:09 session (md5 0b996fe93af939f046274479cef44e6c): the popups and the talking portrait gone
(the "layer above" class — the banded elements read as transparent), and the field/dialog jammed:
`window: 69–84 ms each` in the field, **294–300 ms (3 fps) in the dialog**, `gpu3d: wait 82.48` —
while the menus (no banded elements, no bands line yet) stayed at 1.2 ms. The two bugs, from the
log + the code:

- **No `DkBarrier_Fragments` between the band draws and the compose dispatch.** Maxwell is
  tile-based: the draws' fragments sit in tile buffers until a barrier flushes them; the compose
  read the just-**cleared**, empty atlas — every banded element transparent, exactly the popups
  and the portrait. Fixed: `dkCmdBufBarrier(DkBarrier_Fragments, DkInvalidateFlags_Image)` after
  the band draws, before the compose (compose2d_deko3d.c's submit).
- **The clear walked the whole 8-block atlas** — `W*largest/8 × BAND_BLOCKS*H*largest/8` =
  128×768 = **98,304 tiny groups per engine per frame**, launch-bound and invisible to the
  compose's own timestamps (that is why "the GPU's own time 6.17/13.56" looked sane while the
  frames were 10× over budget; the jam starts exactly where the `bands:` line starts). Fixed:
  the clear now takes each slot's rectangle from a uniform (`AT_BAND`, written each submit) and
  dispatches only its extent — ~1K groups instead of 98K; the shader
  (quads2d_band_clear.comp.glsl) no longer reads the desc at all.
- **The `firstVertex` question dodged entirely**: the draws' record range is now the vert's own
  `Base` uniform (`AT_BAND + 0x80`, eight (engine,slot) bases + a ninth zero word for the
  over-picture quads), `dkCmdBufDraw(..., firstVertex = 0)` always. No hardware ID semantics left
  to doubt.

**Escape hatch**: the new ini lever **`hd_2d_bands`** (default on; the card's settings.ini has it
explicit) — `off` restores the pre-B2 behavior exactly (write_desc never fills the head,
`band_used` stays 0, no clears/draws, the compose walks as before). Deployed: md5
`468d1784d60c593eeb746251bd62ba58` (22,832,319 bytes), cmp-identical on the card.

**Next hardware run, look for**: `settings: ... hd_2d_bands=on` in the boot echo (the lever took);
the popups and the portrait back and pixel-identical; `window:` back to the 02:09 class in the
field (tens of ms, not 69–300); the `bands:` line and the menus' 2D span falling toward ~8. If
anything banded still misbehaves, `hd_2d_bands = off` is the immediate answer while we debug.

### 30 Nov (night): the fixed build's verdict — the escape hatch taken (`hd_2d_bands = off`)

Both 17:10–17:24 sessions (md5 468d…, echo `hd_2d_bands=on` confirmed) loaded the day-10 save
and died the same way, so this is the build's verdict, not a fluke:

- **The day card's name below "Day 10" is still not drawn** — banded content is still invisible.
  The Fragments barrier did not restore it; the band draw or the compose's band read
  (compose2d.hlsl sampling a block at `bn` from a compose at its own N) is wrong, not just the
  tile flush. Same class as the broken build's popups/portrait: banded = invisible, both builds.
- **The rect-only clear still spikes.** At the day card: `window: 74 frames composed, 12.8 ms
  each (worst 804.7)`, then `8.9 ms each (worst 85.0)` — the steady composes are ~2 ms (healthy),
  but the first banded frame of a scene pays ~800 ms and every rect growth tens of ms: the day
  card's rects are near-full-block, so the "rect-only" clear is as big as the whole-atlas clear it
  replaced (the broken build showed the same `worst 902.1`). The clear's cost is the rect's area
  in **atlas texels — `bn²`, `bn = largest = 5`**; the 8-block atlas is 1280×7680, ~37 MB,
  allocated at boot regardless of the lever.
- **A crash at scene 5's first frames** (the day-10 field, after the HD decode lines): the log
  stops mid-second with **no queue-error line and no give-up** (the compose fence never hit its
  100 ms timeout; `longest 83.3`). The broken build never got a banded field frame (it jammed at
  3 fps first), so this is new territory: a hard GPU fault in the band path is the prime suspect.
  The log is preserved as `present-1129-day10-crash.log` (its last ~400 lines are the two
  new-build sessions; the same file also holds the broken build's night sessions for comparison).

**Action taken**: the card's settings.ini now reads **`hd_2d_bands = off`** — no rebuild, no NRO
swap; the user reboots into the exact pre-B2 behavior (the per-dot compose walk draws the day
names again; the field/dialog at the 02:09 class; no clear, no band draws, no band reads, the
over-picture quads' zero base still bound).

**The off run must confirm**: the day-10 name back; the field and dialogs at the pre-B2 class;
no crash. **If it still crashes with off, the crash is not B2** — say so immediately, because
that would point at the 3D/HD-decode path instead.

**B2 back on the workbench, when it returns**: (1) the clear must not re-walk grown rects at
`bn²` — candidates: clear the DS-sized rect and let the compose sample up, a dirty-rect ring,
or a graphics quad-covering clear instead of a compute pass; (2) unit-check the band content
offline (compose_cpu-style) before another hardware run — the atlas demonstrably does not hold
what the compose shows; (3) make the 37 MB atlas conditional on the lever, or store the blocks at
the compose's own N instead of `largest`.



### 30 Nov (late, corrected): the crash is not B2 — and scene 2 is a second death site

The evening's story needed the card's own log — recovered before rotating it: **six sessions,
not two** (the 17:33 Mac copy `present-1129-day10-crash.log` held only the first pair; the
full file is now `present-1129-card-1807.log` on the Mac and `present.log.prev21` on the
card). The binary changed mid-log, and the echo proves it: the echo prints the binary's FULL
parsed key set (`hd_cull=cpu`, `hd_2d_once=on` — keys no ini holds), so a bands-aware binary
always prints `hd_2d_bands`. Sessions 1–3 don't → the rolled-back Nov-28 pre-B2 build
(sessions 1–2 are the Mac copy's pair — the clean pre-B2 day-10 crash verdict below stands).
Sessions 4–6 do → **B2, md5 `468d…` — the binary on the card NOW** (the pre-B2 NRO was
overwritten by the re-flash; it no longer exists anywhere). Sessions 4–5 were the round-2 pair
re-run (bands on, both dead at scene 5), and **session 6 was the real bands-off run** — the
"off never ran" verdict below was written before it was found.

What the run actually was: the first clean-variable day-10 test of the pre-B2 stack (B1 quads +
the per-dot under-text walk; the 27–28 Nov committed levers all on: `hd_3d_slim_ds/ds_decode/
ds_lean/ds_cache`, `hd_2d_rows`, `hd_3d_slim`). Verdict:

- **The crash is not B2.** It died exactly like round 2: `game: 83 ms without a wait, scene 5`,
  the HD decode lines, the compose spike (`cap 2d 3.623 ms each`, `c2 hd2d 2.461 ms each` vs
  0.77/0.28 stable), then silence — no queue error, no give-up. Same content, same death, zero
  band code in the binary. The scene-5 crash lives in the pre-B2 stack: the 3D/HD-decode levers
  are the prime suspect again (the death second shows `HD decode 9.76 ms`, `ds_decode` holding
  2097152 words, `native3d` disp3dcnt flips 3019/0019), with the model-alike/skin CPU phases
  (`skin 103.83 ms` a second) as context.
- **New symptom, also not-B2: the field's attack menu (right side) never drew** — empty from
  the field's first frame (user-confirmed), so not crash corruption; the death comes later, at
  scene 5's frames. On the pre-B2 build: either a compose/content gap the earlier days never
  exercised, or an `hd_2d_rows`-class bug — day-10's field has never been observable before
  (every build died at its first frames). Investigate after the crash is pinned, with the dump
  NRO's BMPs. Watch whether `hd_3d = off` changes it — free data on the next run.

**The recovered card log — three new facts (all in `present-1129-card-1807.log`):**

- **The scene-5 stall is deterministic; the death on it is not.** All six sessions hit the
  field's stall warning (80–86 ms without a wait + the gpu3d/native3d dump right after it).
  Sessions 1, 2, 4, 5 died there; sessions 3 (pre-B2) and 6 (B2, bands off) survived it and
  kept playing. A single survival proves nothing — judge a run by both sites (field + menu).
- **Scene 2 — the menu/overlay — is a second death site, on both binaries.** Session 3
  (pre-B2) sat ~100 s in scene 2 (stalls 484/790/144 ms) and ended abruptly there; session 6
  (bands off) survived scene 5, opened the menu, stalled 689 ms (`beat2` overlay 30, file
  `ba/ef/ta.p.z` mid-load), composed at `cap 2d 42 ms each` / `c2 hd2d 38.77 ms each` /
  `cap ui 3.25 each` — **with bands off**, so the menu's cost is the hd_2d=all compose, not
  band code — then died with the same signature as scene 5: stall warning → native3d dump →
  silence. The crash class is bigger than day-10's field content.
- **Session 6 is the first clean bands-off datum.** In the field: `c2 hd2d 0.007 ms each`,
  rate 1.0 through the scene-5 stall. N=1 (session 3's pre-B2 survival shows luck exists) —
  but nothing in it implicates the band code.

**Run 2 — the crash bisection (the card is SET, 29 Nov ~18:30 — ini flipped in place, the NRO
left alone):** the card now runs the B2 binary (md5 `468d…`) with **`hd_3d = off`,
`hd_scale = 3`, `hd_2d_bands = off`, `hd_2d = all`** — with bands off the B2 compose is the
pre-B2 walk (band_used stays 0, verified), so this is a clean 3D-off test against sessions
1–6. Load the day-10 save, then **open the pause/attack menu too** — scene 2 is a death site
of its own. Confirm the echo prints **`hd_3d=off` and `hd_2d_bands=off`** before trusting
anything, and copy `present.log` fresh (e.g. `present-1130-lever2.log`) — the card log was
rotated to `present.log.prev21` (backed up first), so the new file starts at this run.
Reading the result: survives scene 5 AND the menu ⇒ the HD-3D stack (the 27–28 Nov
`hd_3d_slim_ds/ds_decode/ds_lean/ds_cache` levers) is the killer in both sites — bisect one
at a time, or accept lever-2 (the queued field decision anyway). Survives scene 5 but dies in
the menu ⇒ the menu death is 3D-independent: the menu's 42-ms hd_2d=all compose is the target
— flip `hd_2d_bands = on` on this same NRO (the real lever, at last) and re-test the menu.
Still dies at scene 5 ⇒ the 2D/game side: put the 18:17 NRO on (`build-switch/khdays.nro`,
TLS PASS — `hd_2d_dump` BMP harness), set `hd_2d_dump = on`, and read the scene-5 BMPs out of
`sdmc:/switch/khdays/logs/` instead of guessing.

**Run 2 RESULT (29 Nov 18:41, `present-1129-lever2.log` + `crash-1129-1841.log`):** the
levers took (`hd_scale=3/0 hd_3d=off hd_2d_bands=off` in the echo) — and the crash is
**not the 3D stack either**. The field stall still fired with the whole HD-3D path off
(`92 ms without a wait, scene 5`), the field survived it at rate 1.0 — then the menu killed
it again: `51/68 ms` stalls, the usual native3d dump, and a real crash report at last:
**Result 0x367, User Break in the present path — the same queue-poisoned-by-earlier-GPU-
fault class as the original 16:10 crash.** Menu deaths now span three configs (pre-B2
session 3, B2+bands-off session 6, B2+3D-off this run), and the empty command panel
survived all three. The suspect set is the common path: the 2D compose / content side —
and whatever GPU op faults underneath it (the fault itself is still invisible; release
libdeko3d drops it).

**The dump run is DEPLOYED (18:45):** the 18:17 NRO (md5 `f9eb19bc…`) is on the card —
B2 backed up first as `build-switch/khdays-B2-468d.nro` (the card was its only copy) —
with `hd_2d_bands = on`, `hd_2d_dump = on`, `hd_3d = off` / `hd_scale = 3` kept. Echo
check: **`hd_2d_bands=on hd_2d_dump=on`** — the dump key in the echo is also proof the new
binary is running (B2's echo has no dump key). Two goals in one run: (1) the first banded
frame (field or menu, wherever it fires) is BMP-dumped to `sdmc:/switch/khdays/logs/` —
we finally see what the compose holds where it dies, including whether the command panel
is empty in the composed frame; (2) bands-on in the menu is the untested combo — the bands
were built for exactly that compose, so if the per-dot walk is the killer, this run may
simply live.

**Standing rules from tonight**: (1) before reading ANY ini-flip run, check the boot echo for
the key — unknown keys are ignored silently, and the echo is the binary's FULL parsed key set
(`hd_cull`, `hd_2d_once` print without ini lines), so a key MISSING from the echo = the
binary predates it; that is the NRO check, no md5 needed. (2) Copy `present.log` off the card
before anything else — the card log held four sessions more than the Mac copy of it. (3) A
single survival proves little: the scene-5 death is probabilistic on a deterministic stall —
judge runs by both sites (field + menu), not one.


## 29 Nov (18:50, by the Mac clock — the two headings above that say "30 Nov" are the same evening; every evidence file is `*-1129-*`): the stutter at stock clocks, A/B1/B2 closed by the user, the register counts, the plan from here

**What the user said tonight, after the day's builds.** The user had already tried A (the native clip), B1 (the
compose's "only the 3D moved" skip) and B2 (the bands): **none of them changed the stutter** — the same as
before any of them. The game now holds about 30 fps even in the clipped/dialog scenes; **60 fps has never been
reached once.** Standing still the frame holds; moving the camera or the character gives the stutter (50–60 ms
frames against the 33.4 cadence), at stock clocks (1020/384 MHz). The target stays **stable 30+, at stock
clocks**; 60 is not estimated toward any more (it would need the clock lever the user refused).

What follows from that:
- **A, B1 and B2 are closed — do not re-propose or re-measure them.** B1 pays only when the compose is
  dispatched and nothing but the 3D moved (rare exactly while moving, when the HUD changes); B2's compose is
  1.2–1.7 ms in the menus/title and is not where the frame goes; A is item 14.
- **Two bot ideas withdrawn the same night:** clipping the 3D through a per-pixel varying instead of volumes (it
  is A again — the clip is a mesh-bounded volume, the same three failures as item 14), and a hardware-quad
  compositor for the whole 2D (B2's risk class, every element as geometry; parked, not refuted).
- **Compute micro-tuning is not on the list** (rejected earlier; the register counts below agree with that
  verdict). The plan below is different in kind — measurement first, then a change of *what a pass does per
  pixel* — and says so where it risks being the same thing.

**The frame at stock clocks (384 MHz), from this file's own numbers — nothing new was measured tonight.** Per
frame, GPU: the compose ~11 ms in the field (the dots pass 4.7 of it), 19–22 in the menus; the native 3D ~12–14
+ the compute rest 4–5; the picture pass ~8.4 (11.56 on a frame without shapes, at 4x). That is ~32 ms in the
field's lightest frame against the 33.4 ms cadence, and over it whenever a beat adds work — which is the
stutter. The CPU side has no per-frame budget yet: the game thread's busy ms a frame has never been printed
(the 25–45 ms "sequences"/skin phases and the `92 ms without a wait` line are symptoms).

**Why "remove work" has run out of road (tonight's finding).** Every "floor" in this file was measured by
switching a feature off *inside* a pass — never by emptying the pass. Read per unit of work, at 384 MHz × 256
cores = 98.3 G core-cycles a second, the floors are absurd:
- the picture pass on a frame with **no shapes**: 11.56 ms for 1368×768 = 1.05 Mpix ⇒ **~1,080 core-cycles a pixel**;
- the compose's **dots pass**, field at 2x: 4.70 ms for 49 152 DS dots (65 664 in widescreen) ⇒ **~7,000–9,400
  core-cycles a dot**.
A dot or a pixel of this walk should be tens to a few hundred instructions. So the picture pass spends several
times its arithmetic, the dots pass tens of times, on something that is not the arithmetic. **Hypothesis,
unmeasured:** dependent-load chains (a dot's verdict → the under-text walk → each element layer, a load gating
the next), register arrays indexed by a runtime value (an index the compiler cannot fold lives in local memory,
not in registers), group syncs, the dispatch shape (8×8 groups over the dot grid, neighbouring threads walking
different depths), or the barriers and fences around the pass. The two shaders — `port/shaders/compose2d.hlsl`,
`port/shaders/onescreen.hlsl` — **have not been read yet**; item 16 is designed to answer the question
without having to.

**Register counts — measured tonight, from the dksh binaries.** The 9th little-endian uint32 of a `.dksh`
(offset 32) is `num_gprs` (deko3d's `source/dksh.h`); the field was identified by reproducing figures this file
already had (`ps_fast` 52, the slim DS shader 21). Re-read them:

    python3 -c "import struct,sys;[print(f.split('/')[-1],struct.unpack('<9I',open(f,'rb').read(36))[8]) for f in sys.argv[1:]]" build-switch/dksh/compose2d.comp.dksh build-switch/dksh/onescreen.comp.dksh build-switch/dksh/raster3d.comp.dksh

| shader (all three compute passes are `[numthreads(8, 8, 1)]`) | registers | threads an SM can hold* |
|---|---|---|
| `compose2d.comp` — the dots pass and the pixels pass | 59 | ≤ 1 110 ≈ 34 warps — about half occupancy |
| `onescreen.comp` — the picture pass | 56 | ≤ 1 170 ≈ 36 warps — about half |
| `raster3d.comp` — the clip fallback only | 104 | ≤ 630 ≈ 19 warps — about 30 % |
| `native3d_ds_slim.frag` — reference | 21 | 2 048 — full |

\* assuming the Maxwell SMM's 65 536 registers and 2 048 threads, ignoring the allocation granularity (it only
lowers the numbers a little). **Verdict: the compose and the picture pass are not register-starved.** No "fewer
registers / more occupancy" pass is proposed — it would be the rejected micro-tuning under another name.
`raster3d.comp` at 104 is real but only matters where it runs (the 204 ms dialog frame of item 14).

**State of the pieces (18:50):**
- **The crash gates every hardware measurement.** Scene 5 (the field's first frames on the day-10 save) and
  scene 2 (the menu) kill the game on every build tried; run 2 cleared the HD-3D stack (the section above:
  `Result 0x367`, User Break in the present path — the queue poisoned by an earlier GPU fault that release
  libdeko3d never prints). **The dump run is on the card** (18:45; NRO `f9eb19bc…` = `build-switch/khdays.nro`;
  `hd_2d_bands = on`, `hd_2d_dump = on`, `hd_3d = off`, `hd_scale = 3`, `hd_2d = all`) and **has not been
  played** — the card is not mounted as this is written. Item 15.
- **A second crash candidate, from the library's side (not proven; it fits "a stall, then silence" in a long
  session):** stock deko3d 0.5.0's `dkCmdBufClear` **leaks control memory** whenever a recording needed more
  than one 1 KiB control chunk (only the newest chunk is recycled). This port clears per frame in three files
  — `compose2d_deko3d.c:1059`, `:1390`, `onescreen_deko3d.c:475`, `raster3d_deko3d.c:805`. The fix is a
  patched deko3d, not a workaround; item 19 measures first. Same library, same version: the separate alpha
  blend factor is ignored (framebuffer alpha is wrong when the colour and alpha destination factors differ)
  — harmless until something reads the alpha.
- **The working tree holds a day of uncommitted work:** 23 modified files plus the new
  `port/switch/shaders/quads2d_band_clear.comp.glsl`, all on top of `1aa94431` — the lean picture pass (task
  C), B1, native 720p/1080p, B2 and the `hd_2d_dump` harness. The card's NRO is built from this tree. **Do not
  reset, stash or check out over it**; offer the user a commit before any experiment that could lose it.
  Binaries kept: `build-switch/khdays.nro` (`f9eb19bc…`, the one on the card) and
  `build-switch/khdays-B2-468d.nro`.

**The plan put to the user tonight** (items 15–19 of "To do, in order"; the order has no answer yet — confirm
it before item 17, which is days of work; 15 and 16 need no confirmation):
1. *The dump run* — no performance number is worth taking while the game dies in its first minutes.
2. *The empty-pass test* (~1 h): one ini key, `hd_emptypass`, binds a stand-in shader in place of a real pass,
   with the same group size, uniforms, dispatch and barriers. **Empty picture still ~7 ms or more ⇒ the pass's
   shape is the cost and the fix is cheap; under ~1 ms ⇒ the walk is the cost and only 4 and 5 help.**
3. *One ini baseline for every number from now on* — `fast_clocks = off`, `hd_scale = 3`, `hd_3d_keep = off`,
   `session_log = off` — and the game thread's busy ms a frame, in the same session as 2.
4. *Per-BG-layer compute caches* (3–5 days): the big change for the field's and the menus' 2D.
5. *Picture pass split by tile class* (~1 day): only worth it if 2 says the walk is the cost.

Deployed tonight: none. Edited tonight: this file only.

## 29 Nov (19:07): the dump run's crash read — the abort is deko3d's dead-queue raise; the dump got its own channel

The 18:49 dump run crashed **before any dump was written** (logs/ has no `dump*.bmp`), 18 s in, at the
save-load -> field transition (`scene 1 -> 5`, the day-counter card), and the Atmosphère report
(`crash-1129-1849.log`, symbolized against the 18:17 elf with the container's addr2line:
`svcBreak <- diagAbortWithResult <- dk::detail::RaiseError <- dkQueueSubmitCommands <- dump_copy <-
khdays_compose2d_nx_wait`) names the killer: **the dump's own submit**. `dkQueueSubmitCommands` raises
`DkResult_Fail` when the queue is in error state (`dk_queue.cpp:425`), and the compose queue was already
dead.

Run 2's 18:41 crash symbolizes the same way (its build sits 0x880 below ours in the deko3d region —
`window_thread+0x59c` and `RaiseError+0x18` match in both): **the same raise from
`khdays_compose2d_nx_submit`** (`compose2d_deko3d.c:1364`). So every death is one mechanism:

1. A compose faults the GPU mid-way (the menu walk, the day-counter transition — both text-heavy, both
   with `HD decode` and a `.nftr` read in the death second; the fault leaves the image half written =
   the empty command panel).
2. The channel's error is only picked up asynchronously (`checkQueueErrors` inside `dkFenceWait`), and
   the fence semaphore still ran — the wait passes, the game lives one more frame.
3. The next submit on the dead queue raises: `Result 0x367 (User Break)`.

The half-composed frame at the fault is exactly what `hd_2d_dump` wants, but the dump submitted to the
same dead queue, so the copy never ran. **Fix:** `dump_copy` now goes through its own queue and cmdbuf
(`nx.dump_queue`/`nx.dump_cmdbuf`, created beside the staging in `open_nx`): a fresh channel reads the
out/band images whatever happened to the compose's, so the next death should finally leave its BMPs in
`logs/`. The abort itself still lands a frame later — there is no way to ask a queue's state in deko3d
0.5.0, and the graceful `give_up` only triggers on a fence *timeout*, which a semaphore-running fault
never reaches — that is fine for the bisect: the files are written before the game dies. Kept cost:
`dkCmdBufClear` leaks ~1 KiB of control memory a copy (the known deko3d 0.5.0 bug), bounded by the
64-dump cap.

Also: the user asked for FSR and it is set (`upscale = fsr` — the 576p picture grows through EASU
instead of bilinear; ini-only, no rebuild needed). Deployed 19:07: NRO md5 `521ea740…`, `cmp`-identical
on the card, ini otherwise unchanged (`hd_2d_bands=on hd_2d_dump=on hd_3d=off hd_scale=3`),
`present.log` rotated to `.prev23`. Evidence at the repo root: `present-1129-dumpcrash-1849.log`,
`session/stderr-1129-dumpcrash-1849.log`, `crash-1129-1849.log/.jpg`; the symbolizer helper is
`/tmp/ksym.py` (the toolchain lives only in the `devkitpro/devkita64` image; `docker run …
aarch64-none-elf-addr2line|objdump` against `build-switch/khdays.elf` did the exact file:line work).

Next: play the same day-10 save. A death at the transition or the menu should now write
`dumpNNN-e*-out.bmp` first; those images show what the compose had drawn when the GPU faulted — the
culprit element to fix.


## 29 Nov (19:30): the dump run froze in the dump's own card write; the dead queue is now refused, the dump written from its own thread, deko3d built from source

The 19:09:50 run (NRO `521ea740…`, the dump on its own channel) got **past** the day-counter card:
`scene 1 -> 5` at 19.5 s, `scene 5 -> 2` (the title menu) at 23.3 s, alive to 26.1 s, where the 18:41
and 18:49 runs had died at ~18 s. No Atmosphère report this time (`crash_reports/`'s newest is still
18:49) and every log ends on a whole line at 19:10:16: not a raise, a freeze. What the card holds
(`present-1129-dumpfix-1910.log`, `stderr-1129-dumpfix-1910.log`, `session-1129-dumpfix-1910.log` at
the repo root, the three BMPs in `dumps-1129-dumpfix-1910/`):

- Dump 0 was "a scene's first banded frame", the menu's -- not a fault. `dump000-e1-out.bmp` is the
  title menu **complete** (the artwork, NEW GAME / CONTINUE, the copyright line); `e0-out` is the bottom
  screen black with the day card's "DAY" banner still on it. Nothing half drawn.
- The three 590 KB files were written **on the present thread**, the card taking the whole of a file at a
  time (created 19:10:10 / :12 / :14), and the third (`e0-s3-band`) stopped at 305,152 bytes -- exactly
  596 sectors, a cut at a sector boundary, its header still promising 589,878 -- the second every log
  stops. The game's own thread was loading the menu's models until 26.139 s; the picture stood still,
  and the game with it: the card's write stalled (or the console was reset over it). **The dump itself
  froze the game.**
- Two corrections to the 19:07 note. A queue's state **can** be asked in 0.5.0: `dkQueueIsInErrorState`
  is in the stock header (`deko3d.h:1326`), and `present_deko3d.cpp` already used `queue.isInErrorState()`.
  And the mechanism, from the library's source: `Queue::checkError` (`gpu_error.cpp`) marks the queue and
  **rewrites the semaphore so the waiters are released** -- no raise there; the abort is only the next
  `dkQueueSubmitCommands` / `dkQueueFlush` on it.

Built and deployed 19:29-19:30 (NRO md5 `0676e7c1…`, `tls-check: PASS`, `present.log` -> `.prev24`, ini
unchanged, `hd_2d_dump=on` kept):

1. **A dead queue is refused** (`compose2d_deko3d.c`): `dkQueueIsInErrorState` before every submit and
   after every fence wait; a faulted queue gets `queue_died()` -- the frame's images dumped first (through
   the dump's own channel), then `give_up`: "the GPU's queue is in deko3d's error state", and the CPU
   composes from then on. The same in `raster3d_deko3d.c` (submit, and collect with its "reached:"
   reports in the line). The 0x367 abort can no longer come from these two queues; the present queue
   already asked.
2. **The dump's card writes moved to a thread of their own**: each image is copied out of the staging at
   once and `dump_writer_main` makes the BMP and writes it; four images kept, past those "not kept" in
   present.log; what is still queued when the game ends is lost. A stalled card no longer stands the
   picture still.
3. **deko3d 0.5.0 built from source** (`third-party/deko3d`, copied from jak-project-nx and linked as
   `deko3d_patched` in place of the image's `.a`; in `THIRD_PARTY_NOTICES.md`): the `dkCmdBufClear`
   control-memory leak fixed (compose2d clears every frame), a failed kickoff or gpfifo append drained and
   retried instead of aborting the process, and -- this port's one change to it -- `gpu_error.cpp`'s
   fault details (status, info32/info16, the page-fault address or the method error) go to **stderr
   whatever the build type** (upstream drops them under NDEBUG). stdout is kept too (`logs/stdout.log`, a
   line at a time: the retry lines, the per-second gpfifo count).

Next: play the day-10 save again. If the 0x367 fault recurs the game should hitch and go on on the CPU's
2D, leaving `gpu2d: the GPU's queue is in deko3d's error state` in present.log, the `[deko3d] Queue (N)
entered error state` block naming the fault in `stderr-*.log`, and `dumpNNN-*` of that very frame -- the
fault's own description, at last. A freeze instead: `hd_2d_dump` off in the ini takes the card's writes
out of the picture (the writer's "not kept" lines say whether it ran).

Known, not done: the 3D queue can still be parked behind a compose fence a fault never signalled (the
`dkQueueWaitFence` of `hd_serial` in its list, handed out before the fault): the 3D's own wait then
times out into its give_up, CPU 3D too for that run. Refusing is permanent for a run -- no queue is
recreated (the kept images' incremental state would have to be reset first). "0 MB of memory free" on
every stall line is a dead instrument (a field the Switch host never fills).


## 29 Nov (20:00): the 19:35 run read — the guard held, the fault has a name, the freeze is the card's write; the dump writes whole files and saves the faulted list

The 19:35 run (NRO `0676e7c1…`, the first on it; evidence at the repo root as `*-1129-dumprun-1935.*` and
`dump000-1935-e0-out.png` / `-e1-out.png`; the card's BMPs copied to `dumps-1129-dumprun-1935/`, and on
the card renamed `prev-1909-…` / `prev-1935-…` so the next run's `dump000-*` are unambiguous):

- **The guard did its job.** The fault at ~20 s (the day-counter card -> the title menu, `scene 5 -> 2`,
  where every death since 16:10 lands): no 0x367, no crash report; `gpu2d dump 0 (the compose's queue
  failed)` then `the GPU's queue is in deko3d's error state`, the CPU composing from then on. The game
  lived ~5 s more (to `vblank 1500`), through the A press and the menu's model loads.
- **The fault, named at last** (`stderr-1129-dumprun-1935.log:238`): `[deko3d] Queue (1) entered error
  state … info32: 13 … GPU method error (irq 0x00100000) [b197:8e2] = 0x07ab098c`. Read against the
  library's own engine table (`third-party/deko3d/source/maxwell/engine_3d.def`): `b197` is the Maxwell 3D
  engine and method `0x8E2` is the **upper half of `ConstbufSelectorAddr`** (0x8E0 size, 0x8E1 address,
  0x8E3 load offset). So the compose handed the GPU a constant-buffer address whose high word was
  `0x07ab098c` — garbage (it looks like the low half of a real GPU address: the words shifted by one).
  No uniform bind in `compose2d_deko3d.c` builds such a value (all `fixed_gpu + offset`, and the compute
  stage's binds never touch these registers — `cmd_bind_common.cpp`), so the fault's own command list is
  what has to be read. The pictures: the top screen's "DAY" banner and ornament with no number and no
  background — the half-composed card.
- **The freeze is the card's write, not the thread it runs on.** Every log ends in the same 2-second
  window (FAT's resolution) in which `dump000-e1-out.bmp` stopped at 35,840 bytes (70 sectors); the
  19:10 one the same at 305,152. On the present thread the first time, on the writer thread the second: a
  stalled write takes every other card operation with it (the game was reading the menu's files —
  `read mi/wd/wd_eh …` is the session log's last line). `dump_bmp` wrote a 54-byte header and then one
  1.5 KB `fwrite` per row: 385 calls a file, seconds a file.

Built and deployed 19:57–20:00 (NRO md5 `7317b101…`, `tls-check: PASS`, `present.log` -> `.prev25`, ini
unchanged; the 19:30 build kept as `build-switch/khdays-guard-0676e7c1.nro`):

1. **Every dump file is one write**: the BMP is assembled in memory (a second buffer, the file's size)
   and written whole; a short write says so (`written short`).
2. **The dump's command list has a slice of its own** (`AT_DUMPCMD`, 4 KB after the compose's 64 KB;
   `AT_LAYER3D` / `AT_DESC` / `AT_AREAS` moved up by it). It used to record over the compose's list —
   safe only because the trigger runs after the fence wait, but it destroyed the first bytes of a
   faulted frame's list.
3. **At a fault the compose's command list goes to the card first**: `queue_died` queues
   `dumpNNN-cmd.bin` (the 64 KB at `AT_CMD`, as the GPU read it) before the pictures, so it is on the
   card whatever the card does with those.

Next: play the day-10 save once more. A fault now leaves `logs/dump000-cmd.bin` (the list: find the word
`8c 09 ab 07` and the method header before it — it says which bind carried the bad address), then
`dump000-e*-out.bmp`. A freeze again, with one-write files, means the card stalls on a single 590 KB write
too (then it is the card or its driver, not the dump's pattern). Still four files a dump (`DUMP_KEPT`):
the list, the two screens, one band block.


## 29 Nov (20:40): the 20:04 run read — the list is sane, two claims of the 20:00 section withdrawn, the splitter is `hd_scale_docked`

Evidence (repo root): `present-1129-cmdrun-2004.log`, `stderr-1129-cmdrun-2004.log`, `stdout-1129-cmdrun-2004.log`,
`dump000-2004-cmd.bin` (the faulted list), `dump000-2004-e0-out.bmp` / `-e1-out.bmp` / `-e0-s3-band.bmp`,
`settings-1129-2040.ini` (the card's ini before the one-line test change). On the card the 20:04 files are
renamed `prev-2004-*`, `present.log` -> `.prev26`.

- **The dump fix works.** All four files whole at 20:04:04 — `dump000-cmd.bin` 65,536 bytes first, then three
  BMPs of exactly 589,878 bytes. No partial file, no stall. **The 19:35 "freeze is the card's write" claim is
  withdrawn**: the simplest reading of the 19:35 partial `e1-out` (35,840 bytes, the last of four files written
  in 385 small writes) is the quit landing while the dump was still being written. Every log, quit or death,
  ends on a `khdays-native: frame N` line, so the tail alone never told the two apart.
- **The fault is the same, to the word:** `[deko3d] Queue (1) entered error state ... info32: 13 ... GPU method
  error (irq 0x00100000) [b197:8e2] = 0x07ab098c` (`stderr-1129-cmdrun-2004.log:244-251`), ~20 s in, right after
  `scene 5` starts and the 3D renderer comes up (`gpu3d: native 3D on`, the 8 MB DS decode block, the 67 MB
  `hd_texcache` block, 768x192 targets).
- **The list is sane — the "garbage high word" claim of the 20:00 section is withdrawn.** Decoded against the
  library's own tables (`maxwell/command.h`: method bits 0-12, subchannel 13-15, count 16-28, mode 29-31;
  `engine_3d.def`; **`Iova()` in `maxwell/helpers.h` emits the HIGH word first, then the low**): the faulting
  command is word 194, `0x200308e0` = 3D, methods 0x8E0-0x8E2, data `0x100, 0x00000005, 0x07ab098c` = the
  constbuf size 256 and the address **`0x5_07ab098c`** — `fixed_gpu + 0x98c` = `AT_BAND_BASE(3)`, the port's own
  band bind (`compose2d_deko3d.c:1228`), a perfectly ordinary GPU address (every other address word in the list
  is `0x5_07ab....` too: the descriptor pool `0x507ab0400`, `cover` `0x507ab0800`, the quads buffer
  `0x507af2000`). So 0x8E2 is the LOW half, and the port did not build a bad value. Around it: render target =
  the 768x4608 band image, viewport/scissor both (0, 1728, 768, 576) = block (e0, s3), the vertex constbuf
  inline bind, then the draw macro `(TRIANGLES, 12, 1, 0, 0)` = 6 x band_count(2) — a normal band draw.
  The GPU raised a method error on a valid constbuf address write; the cause is not in the list's content.
  Decoder: the python in the session (header -> name from the .def; floats: `0xC3900000` = -288.0, not -720).
- **What splits the surviving runs from the dying ones is the ini, not the code.** From the card's rotated
  `present.log.prev18-25` + `present.log` (all docked, `present: 1920x1080`, GPU 384 MHz):

  | runs | echo `hd_scale` (handheld/docked) | `hd_3d` | binary | menu |
  |---|---|---|---|---|
  | 00:22, 01:10, 01:17 | **3/4** | on | pre-B2 | reached it, lived to vblank 2700 / 5100 / 4200 |
  | 16:52 (handheld, 1280x720, "the GPU's picture at 4x"; stderr only, no echo copy) | not echoed | ? | ? | lived to vblank 6000 in scene 2 |
  | 18:07 | **0/0** | on | pre-B2 (no bands key in the echo) | died at the menu, vblank 1500 (frame 1413) |
  | 18:41 (`hd_2d_bands=off`), 19:09, 19:35, 20:03 | **3/0** | off | B2 -> guard builds | died at the menu, vblank 1500 |

  In docked mode the effective picture scale is the second number (`hd_scale_docked`; 0 = the display's = 5x,
  per the ini's own comment). Every docked death ran it at 0 (5x); the three docked survivors at 4; `hd_3d`
  is on in one death (18:07) and off in four, bands off in one death and on in the rest, the pre-B2 binary
  dies too. N is small (3 survivors, 5 deaths) — which is exactly why the next run is the test.
  The one-screen picture's block is made in `open_nx` at scene 5 (`one screen: frame 1134`), "~25 MB at 4x,
  ~39 MB docked" (the B2 section) — the same second the fault fires. So: **the prime suspect is the docked
  5x one-screen picture and its allocation at scene 5, not B2, not the bands, not the 3D stack, not today's
  dump/guard work.**
- **Deployed for the next run (20:40): nothing rebuilt.** NRO unchanged (`7317b101...`, the card's = the
  build's). Ini: one line, `hd_scale_docked = 4` (backup `settings-1129-2040.ini`; everything else kept:
  `hd_scale = 3`, `hd_3d = off`, bands on, dump on, fsr). Expected: the echo prints `hd_scale=3/4`.

Next: launch, load the day-10 save, reach the menu and stay there 30+ s (the survivors' minimum was 45 s).
(1) Survives -> the killer is the 5x docked picture path; confirm with one run back at `hd_scale_docked = 0`
(deterministic death = clean A/B, zero code), then find the mechanism (the 39 MB block at scene 5 vs the
compose's queue in flight: GPU memory / address space, the one-screen pass). Lever-2 (`hd_3d = off`) stays.
(2) Dies with 3/4 -> the ini is not the splitter; then the window is the afternoon's code (pre-B2 01:17 ->
pre-B2 18:07) and the way is `git worktree add` at HEAD (the working tree untouched), not a blanket revert.
**A blanket revert of the 26 files is the one move to refuse**: nothing is committed (the diff is
+388,660/-143,921 over 26 files + untracked `third-party/`), so a revert cannot be undone; the crash exists on
the pre-B2 binary too (18:07), so reverting B2 would not remove it; and it would throw away the guard, the
dump and the one-write files that made tonight's reading possible. Commit first (WIP on a branch), then
revert selectively if ever needed.

## 29 Nov (21:00): the [b197:8e2] fault decoded — the band-base bind was misaligned; fixed, built, deployed (test pending)

Evidence: `dumps-1129-2022/` — the whole 20:21:44 run copied off the card at 20:32
(`stderr-20261129-202144.log`, `session-…`, `present.log`, `dump000-cmd.bin`, the three BMPs
including `dump000-e0-s3-band.bmp`). The card still holds the same files un-renamed
(`logs/session-20261129-202144.log`, `stderr-…`, `dump000-*`; `present.log` at the root).

- **The 20:40 fork resolved: the ini is not the splitter.** The run's echo: `hd_scale=3/4`
  (the 20:17 ini took) — and it lived through the menu (vblank 3300 in scene 1, past every
  menu death's ~1500), reached scene 5 at frame ~3445, and faulted anyway at frame ~3480:
  `[deko3d] Queue (1) entered error state … [b197:8e2] = 0x07ab098c` — the same fault at the
  same address as the 20:04 run, now at 4x docked. `hd_scale_docked` does not hold the GPU
  fault back, and the picture-allocation theory is dead: every splitter-table survivor was a
  pre-B2 binary. Do not chase the ini for the fault again — the mechanism below replaces it.
- **The mechanism, from deko3d's own source** (the 19:30 build): `dkCmdBufBindUniformBuffers`
  rounds the bound size up to a multiple of 0x100 (`cmd_bind_common.cpp:169`) — that is the
  dump's `size=0x100` word: the port binds 4 bytes, deko3d writes 256. A debug build then runs
  `checkBuffers`, which requires the address aligned to its size class (`DK_UNIFORM_BUF_ALIGNMENT`
  = 0x100) and would have raised `DkResult_MisalignedData` at the first submit; Release skips
  the check and the hardware raises the method error instead: word 194 of the faulted list,
  `0x200308e0` — the graphics/vertex constbuf bind, methods 0x8E0–0x8E2, data
  `0x100, 5, 0x07ab098c`.
- **The port's layout carried two bugs.** `AT_BAND_BASE(i) = AT_BAND + 0x80 + i*4`: the nine
  band-base words (0x980–0x9a0), 4-byte strided — **none 0x100-aligned**; the faulting address
  is base(3) = 0x98c. And the e=2 rect row (`AT_BAND_RECT(e,s) = AT_BAND + e*0x40 + s*0x10`,
  0x980–0x9bf) **wrote over the base words** — the clear's rect data clobbered the draws' Base
  uniform all along. Only the graphics/vertex constbuf bind faults on misalignment; the
  compute-stage rect binds never raised anything.
- **The fix — one file, no shader edits** (`compose2d_deko3d.c`): every band uniform gets its
  own 0x100 page. `AT_BAND_RECT(e,s) = AT_BAND + (e*4+s)*0x100` — 16 pages, 8 used,
  0x900–0x1900; `AT_BAND_BASE(i) = AT_BAND + 0x1000 + i*0x100` — 9 aligned pages,
  0x1900–0x2200; `AT_CMD` 0x1000 → 0x2200 (every higher enum offset derives automatically);
  `khdays_nx_make_block` re-aligns the block size (`raster3d_deko3d.c:165`). Rect and base can
  never overlap again, and each page holds deko3d's whole rounded range exactly.
- **Built and deployed (20:32):** only `compose2d_deko3d.c` recompiled, `tls-check: PASS`; NRO
  md5 `bd8ea36c5824f1915db53743030f5879`, cmp-identical on the card, sync'd. On the next
  deploy rotate the 20:21:44 files (Loop step 2 updated): `present.log` → `.prev27`,
  `logs/session-20261129-202144.log` + `stderr-…` + `dump000-*` → `prev-2022-*`.
- **The guard held — the fault is survivable.** After the error-state line the port gave up on
  the GPU (`gpu2d: the GPU's queue is in deko3d's error state … the CPU composes the 2D from
  now on`) and the frames **continued** — 3540, 3600, 3660 in the stderr, the music starting at
  63.9 s. A banded-frame GPU fault is not by itself a process death, so the 18:41
  "queue-poisoned → User Break" reading needs a second look, and the menu deaths are not this
  fault's consequence.
- **Two killers, one pending its test.** (1) The GPU fault: B2's misaligned band binds —
  mechanism above, fixed, **awaiting the on-device run**. (2) The menu-time process deaths:
  four Atmosphère reports from tonight (`crash_reports/01795973071_058228c2a9037000.log`,
  `…_5678_…`, `…_77681_…`, `…_78161_…` — e.g. the 5678 one, line 11 `Type: User Break`)
  matching the ~vblank-1500 menu deaths across both binaries (18:07 pre-B2 through 20:03 B2).
  The alignment fix does not touch them; they are the next thread once (1) is verified dead.
- **The test (next hardware run):** day-10 save → menu → field, the same path as the 20:21:44
  crash. Success = no `[deko3d]` line at scene 5, the `bands:` line present, the compose still
  on the GPU. **If the fault persists, the address picks the story**: `0x507ab1c00` (base(3)'s
  new page, `fixed_gpu + 0x1c00`) = the new layout still trips something — dump and re-decode;
  the old `0x507ab098c` = the card ran the old NRO — check the md5 first. After the fault is
  dead, pivot to the User Break reports: read one end to end (thread, backtrace, `0x367`), map
  the four to their runs, and bisect the menu death from the WIP branch and the pre-B2
  worktree (`../khdays-bisect-base`).

## 29 Nov (21:45): killer #1 is dead on hardware — the 20:46 run passed the whole path; the canary build (`4721f93b`) is on the card

The 20:32 alignment-fix binary (`bd8ea36c`) got its prescribed test 14 minutes after the
deploy, and nobody had looked: `logs/stderr-20261129-204633.log` (now `prev-2046-`, copied
off into `dumps-1129-2046/` with its session log) runs menu → scene 5's old fault window →
the field:

- **frame 5280, scene 2, 86 s** — past the 20:04/20:21:44 faults at f~3445–3480, past every
  menu death's ~f1500. The session log ends mid-gameplay (Roxas in the field), no stop
  reason — clean quit or silent end at 5280, either way both death windows were passed.
- **the success line present**: `gpu2d: bands: 1.5 elements a frame drawn into their slots'
  band images, the compose's per-dot walk of them gone` — bands on, the compose on the GPU.
- **zero `[deko3d]` lines in 1222 stderr lines** — no error state, no `b197:8e2`, no
  "the CPU composes the 2D from now on". The guard never fired.
- Its one dump batch (menu, 20:46:54): `dumps-1129-2046/prev-2022-dump000-e*-out.bmp` — the
  FIXED binary's composed frame, bytes-only evidence if B2's visibility wants it. The card's
  `dump000-cmd.bin` (20:22:42) is still the 20:21:44 crash run's — the fixed run never wrote
  one, it never faulted. The 20:21:44 originals stay in `dumps-1129-2022/`.
- **No Atmosphère report after 18:49** — the 20:46 run (and the guard-survived 20:04 /
  20:21:44 runs) raised no User Break. Killer #2 stays queued (intermittent ≠ disproven by
  one clean pass), with no new reports to map.

**Killer #1 (`[b197:8e2]`, the misaligned band-base binds) is verified dead on hardware.**

**Deployed for B2 (21:10): the canary + dump build, NRO md5 `4721f93b74ff541a0a8e65d78488a657`**
— `bd8ea36c` backed up first as `build-switch/khdays-2022run-bd8ea36c.nro` (the card was its
only copy; byte-size-equal to the new build only because both fit the NRO's page alignment),
cmp-identical on the card, sync'd. Rotated per the Loop: `present.log` → `.prev27`, the
20:21:44 logs + all un-rotated `dump0*-*` → `logs/prev-2022-*` (52 files), the 20:46 pair →
`logs/prev-2046-*`. On top of the alignment fix it carries the three B2 diagnostics
(`compose2d_deko3d.c` + `quads2d.frag.glsl`):

1. **The `0x80` frag canary** — `bw[8]` ORs `0x80u` only when `hd_2d_dump != 0` (unmarked
   runs unaffected); the frag answers flat magenta, its green channel bright iff the
   band texel's low byte is nonzero (a texel-fetch check in the same pixel).
2. **The rect-copy fix** — `dump_frame`'s band block copies exactly `band_rect_word[e][s]`
   (x, y, w, h as the clear's uniform recorded them), not the empty top-left n-sized region.
   The retroactive invalidation stands: no prior band BMP ever contained band content.
3. **The three bins + upgraded log** — `dumpNNN-eE-desc.bin` (per engine, up through
   `quads_made + bands_made`), `dumpNNN-pages.bin` (`AT_CMD-AT_COVER`, 0x1A00 bytes),
   `dumpNNN-hd.bin` (the whole hd DkMemBlock for the texel replay), plus the
   `band starts/counts` log lines and a per-dump files summary.

**The test (next hardware run): day-10 save → menu → field, the card's ini already right
(`hd_2d_bands = on`, `hd_2d_dump = on`, `hd_2d_quads = on`, `hd_3d = off`).** Canary where
banded content should be ⇒ the draw ran and the `base._rec` load lived — read the green
channel for the texel verdict, then the fault is downstream of both. No canary ⇒
pre-fragment: the draw never ran, or the Base load faulted silently. Copy the logs +
`dumpNNN-*` off, run the offline desc/pages/hd replay (texel replay via the hd extents) to
judge the `base._rec` uam-codegen hypothesis. **Set `hd_2d_dump = off` before judging
perf.** After B2: killer #2 — read `crash_reports/01795973071_058228c2a9037000.log` end to
end, bisect the menu death between `1856ba21` and `../khdays-bisect-base` (`1aa94431`).


## Test log: every bottleneck test so far (field, standing still, handheld, GPU 384 MHz)

| Test (setting) | Result | Verdict |
|---|---|---|
| `hd_3d_once/zcull/cache/early/slim` ab | each ≤0.5 ms | small wins, kept on |
| `hd_3d_cutout` ab | no change | second pass already cheap, off |
| `hd_3d_probe` ab (all 3D pixel shaders swapped) | real 25, DS textures 23, no textures 14, plain colour 4 ms | ~21 ms is pixel shading; raster + draw overhead ≤4 ms |
| `hd_2d_probe` ab (CPU-side) | 2D real 21.4, no elements 11, no HD tiles 21, no sprites 21 | HUD elements were half the 2D |
| `hd_2d_rows` (`559344a0`) ab | 2D 33–38 → 27–28 ms | ~7 ms off the 2D, but the whole frame did not speed up |
| timeline logs (`e2e2603`) | settle 31.4 (3D fence 26.2, 2D 5.3); GPU serial 2D 17.3 + 3D 24.1 + picture 8.4; CPU 12.2 | GPU-bound, the 3D is the critical path; "sequences" 0 ms when idle |
| `hd_serial` ab | identical, overlap 0.3 ms | GPU time-slices queues: overlap is not a lever |
| `hd_3d_texprobe` ab (`d6a5b479`, slim HD shader only) | draws real 23.83, no texel maths 23.71, cached texels 23.66 ms | **HD texel maths + fetch ≈ 0.15 ms: GPU textures would gain nothing** |

| `hd_3d_split` ab (`8dd5d464`, 4 cycles, very stable) | draws real 24.0, HD polygons plain 23.8, **other polygons plain 4.1**, all plain 3.9, one target 23.6 ms | **culprit: the ~563 non-HD polygons' shader (`ps_fast`/`ps_fast_z`/`ps_early_z`, 40 KB, 52 registers) ≈ 20 ms**; HD shader 0.3, 6 targets 0.4, fill floor 3.9 |
| `hd_3d_slim_ds` ab (the fix for the row above) | draws **off 22.9 → on 12.8 ms** (7 cycles, ±0.02), 3D native 24.3 → 14.1; same scene (~2305 polys: HD 1581, DS 675, shadow 50) | slim DS shader (8.7 KB, 21 registers, vs `ps_fast` 40 KB, 52) works: −10.1 ms GPU per frame. ~8.7 ms left above the 3.9 fill floor — next suspects: the 50 shadow polygons (still `ps_fast`) and the 1581 HD polygons drawn twice ("replacement not opaque") |
| `hd_3d_split` ab, 6 kinds, slim_ds on (`14787d8b`, 3 cycles, ±0.01) | draws real 13.40, HD plain 13.14, **DS slim plain 4.34**, the rest (`ps_fast`, 50 shadows) plain 13.10, no second draws 10.78, all plain 3.85 ms | **culprit: the DS slim shader's `texel()` decode ≈ 9 ms** (~736 polygons: wrap + format switch + 2–6 *dependent* VRAM loads per pixel: index, then palette; 4x4 compressed worst). HD shader 0.26, `ps_fast` rest 0.3, second draws 2.6 (partly the same DS cost). Fix planned: decode each frame's DS textures once (GPU compute) into a texel buffer, so DS pixels read 1 word like HD |
| `hd_3d_ds_decode` ab (`f4252fab`, 5 cycles, ±0.01) | draws **off 13.32 → on 10.97 ms** (−2.35); native 14.70 → 12.37; 826 DS polys all decoded, 0 fallback; 55 textures, 150 080 texels a frame | works, but saved ~2.4 of the ~9 ms: the per-pixel decode was only part. The "DS plain" kind had also removed the alpha test and the translucent second draw's shading, and every texel read |
| `hd_bench` (`d4720ebf`, 4 cycles × 800 frames, field) | **fps 29.3 real** (frame 34.1 ms); GPU 2D 17.6, 3D 12.7, pic 8.4; draws 11.5 incl. decode pass 0.70. Saves vs real (draws): decode off −0.39 (worse w/o decode), DS no texel read 1.83, DS opaque 1.64, DS one texel 1.19, **DS slim plain 6.49**, HD plain 0.26, rest plain 0.28, no second draws 1.93, all plain 6.98. 2D: **no elements −7.06 ms of 2D**, no sprites 0.82, no HD tiles 0 | already ~30 fps; drops follow the 2D's cost (2D 22 ms → 27.7 fps). DS texel read is now cheap (1.8); the DS slim shader's **ALU** (≈4.6 ms: plain vs no-read) is the 3D's biggest piece, then second draws (1.9, HD replacements "not opaque"), then the decode pass (0.7, redone every frame). 2D elements (7 ms) the biggest overall |
| `hd_3d_ds_lean` + `hd_3d_ds_cache` + bench rows (cutout re-test) + `gpu2d: quads:` log (`c71c920f`, 3 cycles) | old 29.4 fps (3D 12.4, draws 11.1). **lean: 3D −4.8…−6.0, draws −3.2…−4.2, span −6.5…−8.7, frame only −0.5** (frame ~34 ms not GPU-bound). cache: draws −2.3 but **3D +5, frame 40** (3D−draws gap 1.3→8.6 ms). cutout: **3D 34.6, 18.7 fps**. Rows after cache (decode off, plain, no elements) all degraded vs the previous bench; 2D no sprites row normal. Scene changed in cycle 1 (115→2364 polys). quads: ~12% quad-safe, ~65% indexed, ~23% layer above. **Run done while PLAYING (not standing still): cache/cutout/later rows unreliable; re-run standing still** | lean DS shader 3.3 KB vs slim 9.7 KB (float maths, RGBA8 view of decoded texels); cache re-decodes only textures whose 16 KB VRAM pages changed |
| `hd_bench` scene-robust (`682fcaaf`; 27 Nov 16:5x, field standing still, 2 cycles + 60 % of a 3rd; scene 2337 polys all native, 11 2D elements, 128 sprites; the base sides were lost to the log cut) | **frame 33.4–34.5 ms (29.0–29.9 fps) in every row, whatever the GPU does.** GPU ms (test side; rows 5–10 against lean+cache+cutout: 2D 17.4–18.1, 3D 10.9, pic 8.4, draws 9.70, decode 0): decode off 3D 14.69 draws 13.50 (**+3.8**); DS slim plain draws 4.31 (**−5.4**); no second draws 7.98 (**−1.7**); 3D all plain 3.83 (−5.9: the plain-draw floor); 2D no elements 2D 11.30 (**−6.8**); 2D no sprites 16.80 (−1.3). Rows 1–4 (test side): lean (old+lean) draws 10.48 + decode 0.81; cache (old+cache) 9.30, polys 2082; cutout (old+cutout) 11.09; lean+cache+cutout 9.70 → cache + cutout together −0.8 = the decode pass they skip (0.81) and nothing more | decode + lean + cache = **3.8 ms of 3D GPU in this scene, keep on**; **cutout ≈ 0** (the second draws left, 1.7 ms, are alpha-tested textures it cannot skip). Left on the GPU, in order: 2D elements 6.8 (fix 4), DS slim ALU 5.4, second draws 1.7, sprites 1.3, picture 8.4. Cycle 1's first two rows caught the field's fade-in (polys 0 / 1569): stand still a few seconds before a run counts |
| `hd_2d_quads` fix 4 (`b44f446b`; 27 Nov night run, ~4 min: menus, a scene change, a field) | quads ran the whole session, no errors, `quads_broken` never; 0.7 quads + 2.1 elements kept a frame (667 frames; elements 6.4: quad-safe 1.7, blocked by a layer above 4.0, by a sprite above 0.6); the once pass engaged at 2x, the 2D 10.87 ms (dots 4.70); the field at the cadence: frames 33.8 ms (worst 63.2), the window thread's whole frame 14.0 (GPU idle wait 2.6, sequences 3.1); the menus still 2D 18.8–21.9 + 3D 7.6–8.4 + picture 8.3–8.6 = over the 33.4 budget, one stretch of 103 frames at 46.2 ms each (worst 119.6, the scene change; boot's one-off 892 is the shader compile) | the field's 2D 17.4–18.1 → **10.87 (−6.5, the predicted −6.8)**, its frames at the floor, **kept on**; the text-layer scenes keep their per-pixel cost: the quads take only elements under nothing, never the layers themselves; the next lever the DS slim ALU (−5.4, the 3D) |
| `hd_bench` scene-robust (this commit; pending on hardware) | each test = 6 pairs × (30 frames base, 30 frames test), 5 untimed at each switch; markers polys/native/rest/tile entries/sequences/2D elements/sprites; pairs >10 % apart dropped and named | the fix for the row above: cache, cutout and the later rows get real numbers standing still; also the cut-out-note bug (`opaque_known = 3` only when the setting was already on) |
| `hd_3d_ds_probe` ab, decode on (pending) | kinds: real, one texel (same read, always a cache hit), no texel read (white opaque), opaque (real read, alpha 31); plus the decode pass's own time | splits the remaining ~6.6 ms into read locality / the read itself / alpha test + second draw |
| The DS folds (this build; pending on hardware) | the lean/slim shaders' modulate folded exactly -- (t+1)(v+1)−1 as tv+t+v, (ea+1)(av6+1)−1 as ea·av6p+(av6p−1), the int forms the same -- a couple of instructions a DS pixel | their own number will not show above the log's noise; their value was restoring the chain for item 13, the wrap cascade, worth the full −1..−1.5 of the 5.4 with the clock left alone (the gpu_mhz lever was built this session and taken back out: no clock raising) |
| The dksh register counts (29 Nov; `num_gprs`, the 9th little-endian uint32 of a `.dksh`) | compose2d.comp 59, onescreen.comp 56, raster3d.comp 104, `ps_fast` 52, DS slim 21 | about half occupancy for the compose and the picture pass: **not register-starved**, no register-reduction pass |

Before `hd_3d_split` (kept for history): what was left of the 3D's ~20 ms of pixel shading: the other parts of the slim shader (ddx/ddy, discard,
two passes), the non-slim polygons (`ps_fast`, ~563/frame, DS texture decode), or plain fill/overdraw at
1376x768 with blending. The next probe must split these.

## To do, in order

1. [x] **Measured `559344a0`** (moving, rough): 2D rows off 33–38 ms, rows on 27–28 ms (~7 ms saved).
   SD now `hd_2d_ab = off`, `hd_2d_rows = on`. HUD look not yet checked by eye.
1b. [x] **Why is the frame 45 ms when the 3D GPU is 25 ms?** Timing lines added (commit `e2e2603`, all
   logging only, no behaviour change except `hd_serial=ab`): the settle's wait split into the 2D's and
   the 3D's fence (`hd: and before it: 2D and 3D settle wait X (the 2D Y, the 3D Z), ...`), the GPU's own
   per-frame timeline from the three passes' GPU stamps (`hd: the GPU's own timeline (ms each of N): 2D ..,
   3D .., picture ..; the 2D and the 3D overlapping .., the picture and the 3D after it ..; the 2D's start
   to the picture's end .., the GPU idle before the 2D ..`), and the HUD pass's own cost
   (`seq: the HUD's own pictures: N of the calls drew again (M skipped), the whole pass .. (its worst ..),
   the drawing .. (its worst ..: output, WxH, quads), the hashes ..`). `hd_serial = ab` alternates per
   300-frame turn (odd: the 3D waits on the 2D's fence, even: beside it); the `gpu3d:` line says which
   half ran. Deployed to the card (md5 checked). **Answered by the 16:5x run: "2026-11-27: the ~34 ms
   frame"** — the settle is 3 ms and the window thread 6–13 ms; the 33.43 ms is the game's own 2-VBlank
   cadence, and the loaded rows sit 0.3–1.0 ms over it because the GPU is at the budget.
2. [ ] **Window-thread "sequences" (12–20 ms)**: standing still it is 0.1–0.3 ms (the 16:5x run), so it is
   the HUD's pictures drawn again while the game moves. Find what it spends the time on; try moving it to
   core 2 (the old `seq-core` idea). Lower priority: the window thread is not the limiter.
2b. [x] **A slim shader for the non-HD polygons**: `hd_3d_slim_ds` (−10 ms), then `hd_3d_ds_decode` + lean
   + cache (−3.8 ms more, 16:5x run). What is left of it: the DS slim shader's ALU, 5.4 ms a frame --
   the (t+1)(v+1)−1 folds of 28 Nov took the first slice of it; the wrap cascade (item 13) is the next.
3. [-] **HD textures as real GPU textures**: dropped, `hd_3d_texprobe` measured the whole texel cost at
   ~0.15 ms. SD `hd_3d_texprobe` back to off.
4. [x] **Cheaper knobs to offer the user**: the GPU clock one (`gpu_mhz`) was built and then refused --
   **no clock raising**, the GPU keeps the console's own (384 handheld, 768 docked). Still open: lower
   3D resolution with FSR upscale.
5. [ ] **Visual checks on hardware** of `hd_zcull`, `hd_3d_early`, `hd_3d_slim` (missing edges, holes,
   flicker). None reported so far.
6. [ ] **Loading hitches**: frames of 200–900 ms when entering areas (HD block regrow, texture fills).
7. [~] Mods to bring (see the list below): the user's own HD menus/HUD mods (**Roxas Portrait**, **HUD**)
   are staged (28 Nov, the list below) and go to the card with `stage-switch-mods.py --sd`. Still to bring:
   HD cutscenes, HD PACK menu layouts/fonts, KH2 Roxas models, theater BGM, Twilight Town.
8. [ ] User-side: delete the old public fork `fildicio/khdays-port-switch`.
9. [x] **Fix 4: 2D as GPU quads** (`hd_2d_quads`, this commit; its number: the 2D elements −6.8 ms of the 2D, the
   GPU at the frame's budget). The classifier walks the elements in the DS's own order (kd_top's) and keeps in the
   compose every one that anything can show over -- a layer above that is not a fully left-out text layer, a sprite
   at or above its priority, a kept element over it, blend, window, brightness; sprite-slot and one-screen-picture
   elements never leave. The rest are rasterised into the split image (quads drawn the lowest first, so src-over
   stacks them as kd_element_layer does), a fix-up compute first turning the whole-zero "only the 3D" pixels into
   "the 3D whole" (byte 0 is a mark, not a number), and the compose's once-a-DS-dot pass on at 2x (the elements were
   why it lost there). Measured (28 Nov 0:08 run): the field's 2D 10.87 (−6.5) and its frames at the 33.8 cadence,
   no errors — kept on. The text-layer scenes keep their per-pixel cost (the menus' 2D 18.8–21.9: 4.0 of the 6.4
   elements blocked by a layer above, and the layers themselves are the compose's own work); a real dialog scene's
   number is still to catch.
10. [ ] **The GPU timeline, made honest**: `hd_timeline` samples 61–73 of 300 frames and never consecutive
   ones (find why: `khdays_onescreen_nx_stamp`'s `waited`, or a stamp read 0), then measure
   picture(N−1)∥2D(N): the passes sum to 37 ms against a 33.4 ms period, so ~3–4 ms overlap somewhere.
11. [ ] **`hd_3d_ds_cache` without `hd_3d_ds_lean`**: frame 35.1–37.8 with the shortest GPU span (16:5x
   row 2): a stall outside the GPU in that combination only. Not the shipping one, but it may hide a wait
   the full combination pays too.
12. [ ] **One hitch every 5 s beat** (the window thread's worst compose 43–61 ms): a load, the beat's own
   log work, or the SD commit.
13. [ ] **Fix 6 candidate, DS wrap specialization** (the biggest honest cut left in the 5.4): the lean
   shader wraps S and T through a 3-way branch cascade a pixel (`g3d_texels.hlsli` `wrap()`, ~24 int ops),
   and the mode is a polygon constant. Two fixed-form variants -- repeat-repeat (`c & (size-1)`),
   clamp-clamp (`min(max(c, 0), size-1)`) -- picked per draw with two free key bits (19-20: `KEY_DS` is 18,
   and `bind_state` already switches shaders per draw); mixed modes keep the generic shader. 4 new dksh
   (lean and lean_early; the slim path can stay generic -- it runs only when a texture missed the decode).
   Expected −1..−1.5 of the 5.4, worth it all with the clock left alone (the gpu_mhz lever was refused):
   the next GPU cut to build.
14. [x] **The clip volumes native, measured on the card** (the section above): the dialogs' 3D at
    3x drawn by the GPU's own rasterizer instead of raster3d.comp's 204 ms. Validate by eye and
    by the latch lines; the DS slim ALU follow-up (item 13) is what remains of the compute share
    if any dialog still falls back. **Tried and removed (29 Nov)** — three builds (the stencil
   passes, the model fix, the owner hoist) never got the coat and Roxas's face right; reverted to
   HEAD, and a clip volume again sends the whole list to the compute. Closed — do not retry
   without a new idea. (The clip keys that had taken bits 19–20 are gone with the
   revert — `KEY_CLIP_*` is no longer in the tree — so check the free bits again before item 13 chooses.)
15. [ ] **Read the dump run** (on the card since 29 Nov 18:45; NRO `f9eb19bc…`; `hd_2d_bands = on`,
    `hd_2d_dump = on`, `hd_3d = off`, `hd_scale = 3`). The user plays the day-10 save through scene 5 and
    opens the menu too (both death sites). Then, in this order: copy `present.log` off the card **before
    anything else** (rotate it with the next free `.prevN`); check the echo prints `hd_2d_dump=on`; collect
    `sdmc:/switch/khdays/logs/*.bmp` and anything new in `atmosphere/crash_reports/`. Three outcomes:
    (a) it survives both sites — bands-on in the menu was the untested combination, so the per-dot walk is
    the trigger: measure, then decide; (b) it dies and a BMP shows the frame — read what the compose held
    (is the command panel empty? the attack menu missing, the 18:07 log's symptom?); (c) it dies with no BMP
    — the fault is before the dump's fence: a debug libdeko3d build for the fault line, or item 19.
    **No performance number is worth taking until the game survives a session.**
16. [ ] **The empty-pass test + the baseline** (build before the next hardware session; ~1 h + one session).
    `hd_emptypass = off | picture | dots | pixels`: bind a stand-in shader (same `[numthreads(8, 8, 1)]`,
    same uniforms, same dispatch, same barriers; it writes one constant and returns) in place of the real
    one. Sites: `onescreen_deko3d.c:510` (picture), `compose2d_deko3d.c:1237` (the dots pass),
    `:1239`/`:1263` (the pixels pass); the stand-in is a hand-written `empty.comp.glsl` listed in
    `port/switch/CMakeLists.txt` the way `quads2d_band_clear.comp` is. The screen is wrong while a flag is
    set — a log-reading run, not a play run. Read the per-pass stamps: **empty picture still ~7 ms or more
    ⇒ shape (dispatch, syncs, barriers) is the cost — a cheap fix; under ~1 ms ⇒ the walk is the cost — only
    17 and 18 help.** In the same session, flags off: the ini baseline `fast_clocks = off`, `hd_scale = 3`,
    `hd_3d_keep = off`, `session_log = off`, and add the **game thread's busy ms a frame** to the 300-frame
    line (never measured; the 25–45 ms "sequences"/skin phases and `92 ms without a wait` are symptoms,
    not a budget). Every performance number from here on is taken at that baseline.
17. [ ] **Per-BG-layer compute caches** (3–5 days; the field's and the menus' 2D). B1's `two_d_same` idea per
    layer: a background layer is composed once into its own small image and reused while its cells do not
    change; B2's bands the same way in compute (no graphics pipeline, no atlas, no per-slot clear). The
    dots pass then reads one prepared word a dot for every layer that did not change. Estimates (not
    measurements): field 2D ~11 → ~4–6 ms, menus 19–22 → ~3–6, latched dialogs ~45 → ~30 ms a frame.
    Start only after 16 says the walk is the cost, and with the user's go.
18. [ ] **Picture pass split by tile class** (~1 day). The lean path is a branch inside the 56-register
    shader, so lean tiles pay the heavy path's occupancy and instruction cache; the CPU already keeps
    lean-tile lists. Two dispatches: lean tiles to a small dedicated shader, the rest to the heavy one.
    Not estimated — the empty-pass result decides whether it is worth a day.
19. [ ] **`dkCmdBufClear`'s control-memory leak in stock deko3d 0.5.0** (it leaks every recording that
    needed more than one 1 KiB control chunk; this port clears per frame in `compose2d_deko3d.c:1059`,
    `:1390`, `onescreen_deko3d.c:475`, `raster3d_deko3d.c:805`). First the pending measurement: free
    memory at minute 1 against minute 10 of a session. A real leak ⇒ a patched deko3d (how:
    `switchwaker-hd/runtime/third_party/deko3d/PATCHES.md` in the deko3d reference), not a workaround.
    None ⇒ close it.

## 29 Nov (22:30): the canary's verdict — the band draws all work; the compose never saw the bands (a head that stuck clobbered, a dump writer that dropped the pages, and a compose read still to prove itself)

The 22:00:55 run (`stderr-20261129-220055`, everything copied off into `dumps-1129-2200/`,
BMPs read as bytes only) reached frame 5880 in the field, no fault, no User Break, GPU compose
throughout. The user's three symptoms were all real, and the dumps name them:

- **The canary fired everywhere it should.** Every band BMP (the rect-copy fix works — the sizes
  vary, 1.3–2.4 MB, no longer the empty top-left stub) is canary magenta where the bands drew:
  the tutorial slot (`dump001-e0-s1`) 100%, the dialog slot (`dump003-e1-s0`) 8.3%,
  `dump004-e0-s3` 20% — with both greens (`ff00ff` texel low byte zero, `ff40ff` nonzero: the hd
  texel fetch ran too). The band records carry the mark (`dump003-e1`: kind `0x80/0x81`, base
  `0x2c9d01`, the dialog strip at (-174,135)–(338,239)). **The draw side is proven end-to-end —
  the uam `base._rec` suspicion is dead for the band draws.**
- **The out images prove the compose's half broken.** `dump004-e0` has a valid head (n=4, slot 3,
  rect y[2656..3072)), its atlas block 20% canary exactly at the records' place — and its out
  has zero canary: the compose's band read contributed nothing even with the head right. The
  browns of the dialog are the tile-layer window plus one quad fragment (`dump004-e0`'s out:
  4,864 brown px at picture rows 304–319 — the 192x32 quad at (8,136)–(200,168)).
- **And e1's head was clobbered.** `dump003/004/005/007-e1-desc` are byte-identical (md5
  `2ee4d5f2`) with the marked dialog records but the head in the memset-zero init state (n=0,
  all nibbles 0xf = "no bands"). The mechanism: `write_desc`'s head fill is inside
  `if (count != 0)`, but the head's zero-init and the caller's head copy are not — a frame whose
  package has no element records for the engine (the dialog's settle frames) publishes a
  "no bands" head over the old records (the copy writes only `q[0..1]`, the stale records
  survive), and `engine_same` — whose memcmp covers only the front `bytes`, which for an
  all-banded frame and a count-0 frame are the same KD_ELEMENTS-0 words — never notices, so the
  clobber sticks while every later frame bands again. The compose (and every frame that reuses
  its out) reads "no bands": the banded elements are in neither the walk (they left it) nor the
  atlas (the head names none) — the face, the tutorial panels, gone. That is the user's
  "tutorials still not showing" and "the dialog is a brown box without the face".
- **The "not HD" is two deliberate things, not the bug.** `scale2d = hd_2d && (!has3d || npolys
  <= HD_2D_POLYS=64) ? hd_scale2d() : 1` (`onescreen_switch.c:1392`): the field runs hundreds of
  3D polys, so its 2D composes at the DS's size by design; and `hd_3d=off` is still the
  diagnostic setting. Both go back once the bands are closed.

**Fixed this session (compose2d_deko3d.c, uncommitted with the rest of the B2 set):**

1. `engine_same` now also compares `quads_made`/`bands_made` and the 18 head words (kept in
   `made[e].quads/.bands/.band_head`, filled at dispatch) — a clobbered head can no longer
   stick: the first banded frame after one republishes its head and recomposes.
2. The dump writer's queue (`DUMP_KEPT` 4; a frame makes seven jobs) dropped every `pages.bin` —
   queued last behind the 80–112 MB hd copies ("the writer has four images yet" all over
   `present.log`; the run had 0 pages of 13). `dump_frame` now writes the pages and the two
   descriptions first, and the hd only once per writer-idle period (`dump_hd_due`/`dump_busy`) —
   one hd a scene is all the replay pairs with.

**What the next run decides (the canary stays on, `hd_2d_dump=on`):** with the sticking fixed,
the dialog composes with a valid head. Magenta face / tutorial panels on screen ⇒ the compose's
band read (the uam-generated `imageLoad(bands)` branch — never exercised on the PC either, the
PC never sets part bit 28) works end-to-end, and the run after it, `hd_2d_dump=off`, judges the
real content. Still nothing ⇒ the compose's own band branch is killer #3, and the replay (pages
now guaranteed) plus the desc/hd pairs in `dumps-1129-2200/` are the evidence. Expect the
framerate to still look bad and the field 2D/3D at DS scale — none of that is this test's
question.


## 29 Nov (23:00): killer #3 found and fixed — the post-draw barrier was Fragments, the tiled render target never reached memory; the tiles-fix build (`d3162741`) is on the card

**The headfix run (22:35, `bc224af3`, 92 s to a clean quit) proved both fixes and then handed
over the verdict the section above was waiting for: no magenta, the tutorial still gone.**

- **Fix A works.** The published heads are live now: e0's moves slot 3 → slot 1 between frames
  (`dump000-e0` block 3 y[2304..2849), `dump001/002-e0` block 1 y[768..1536)), settle frames
  honestly `n=0`, and `dump007-e1` is the frame that settles the old open question: **a valid
  published head (slot 0 block 4, y[3072..3840)) on a dispatched engine**.
- **Fix B works.** `pages.bin` 9 of 9, descs 9+9, outs kept every dump (the small-files-first
  order; the band BMPs are still what `DUMP_KEPT=4` drops — 8 "not kept" this run, acceptable:
  the outs and the words are the verdict, and the atlas' canary is twice-proven).

**The evidence that named killer #3** (`dumps-1129-2235/`, `dump000-hd.bin` with it): the
band BMPs still full of canary (8.3% and 3.3% on `dump005/007-e1-s0`), yet **wherever the
head's rectangle lies the out is empty** — `dump004-e0`'s content is a strip at DS rows 32–39
while its band rect is rows 88–192; `dump007-e1` (the smoking-gun frame above) has a valid head
and an out that is **all black**; e1's outs go from 99.3% (`dump000`, before any band) to 0.0%
the moment its bands start. The shader's entry explains the black exactly: a banded slot's walk
is *replaced* by the atlas read, the reads yield alpha 0, the dots pass marks every banded dot
`PRE_NOTHING`, and the each pass writes black. So the branch *runs* on hardware (otherwise the
walk would have drawn the face as before B2) — **the `imageLoad(bands)` reads were returning the
just-cleared emptiness all along.**

**Why: `DkBarrier_Fragments` was the post-draw barrier** (`compose2d_deko3d.c`, the
`any_bands` block before the compose). Fragments "orders the processing of fragments (similar to
Vulkan renderpasses)" — it does not flush the tiled render target. The official sample for
exactly this handoff — Example08's g-buffer, draw then read — is explicit:
`cmdbuf.barrier(DkBarrier_Tiles, DkInvalidateFlags_Image)` with the comment *"Tiled barrier … +
image cache flush so that the next rendering step can access the output from this step."* The
band draws' canary sat in the tile buffers; the compute read the cleared image memory. (The BMP
dumps see the canary because the dump's copy engine flushes tiles on its own.) One word is the
fix — `DkBarrier_Fragments` → `DkBarrier_Tiles`, comment rewritten to cite Example08. The
`native3d` Fragments use is the ZCull-only one and stays. The old comment's "without this the
compose saw the just-cleared, empty bands" was true as far as it went — but its barrier was
never the right one, and no earlier run could tell: the frankenhead meant the bands were never
on with a valid head long enough to exercise it.

**Deployed:** build clean (compile + link + tls-check PASS; C-only change, the dksh untouched),
`khdays-tilesfix-d3162741.nro` backed up in `build-switch/`, card md5 `d3162741…` verified.
Card rotated: `present.log` → `.prev29`, the run's logs (and the Nov-25 stragglers) →
`logs/prev-2235/` (256 files). `b2-analyze.py` now auto-discovers whatever the writer kept
(dropped BMPs are skipped, not fatal).

**What the next run decides — the same single question, canary on, `hd_2d_dump=on`, ini
untouched: magenta where the face / tutorial panels should be?** Magenta ⇒ the whole B2 chain
closes end-to-end (draws → atlas → head → compose), and the run after, `hd_2d_dump=off`, judges
the real content, then `hd_3d` and the `HD_2D_POLYS` field gate. Still nothing ⇒ what is left is
the render target still bound while the compute reads (bind NULL targets before the compose) or
the uam codegen of the branch — the next diagnostic would dump the params words (part bit 28 on
hardware) and echo the atlas raw into the out's corner. Watch also: this 92-s run's stall line
read "0 MB of memory free" (scene 2) — probably the known `dkCmdBufClear` leak (item 19) or the
dump copies; it did not stop the run, but it is worth an eye on a longer one.

## 30 Nov (day): the canary run's verdict — full no, and the echo build

**The day-10 test of `d3162741` came back negative at all three checkpoints: no magenta at the
day-card's name, none at the scene-2 dialog's face, none at the scene-5 tutorial.** The run
itself was clean — no crash anywhere, it ended on its own in scene 2 at frame 5100 — and its
evidence is pulled into the repo as `dumps-1129-2259/` (47 files). The log proves the test valid:
`hd_2d_dump on` at boot, and the bands drew real records at every scene the user judged (dump 0:
e0 slot 3, 2 records — the day-card's name; dump 9: e1 slot 2, 12 records — the tutorial's page).
Offline the head is right too (`b2-band-head.py`: n=4, slot 3 block 3, x[0..1024) y[2304..2849)),
the atlas' own BMPs are full of canary (the day-card's block 35.2% `ff00ff`/`ff40ff`, one slot
100%), and the composed outs hold **0.00%** canary. So the chain stands broken at exactly one
link: the draws write the atlas, the head names the blocks, and the compose's `imageLoad(bands)`
still reads the just-cleared emptiness. The Tiles barrier — the right barrier for raster→raster
(Example08) — does not by itself hand a raster-written render target to a following compute read.

**The echo build (three changes, one attribution each):**

1. **The render target comes off** (`compose2d_deko3d.c`, the `any_bands` block): after the band
   draws, `dkCmdBufBindRenderTargets(nx.cmdbuf, NULL, 0, NULL)` — the documented disable
   (`gpu_3d_base.cpp` writes every target's format 0) — then the Tiles+Invalidate barrier. `bands`
   is the port's only raster-write the compute reads, and it stayed the 3D engine's *bound*
   target while the compose's imageLoad ran beside it; the quads' own pass rebinds its targets
   later in the list, so nothing else sees the unbound state.
2. **The on-screen echo** (`compose2d.hlsl` `band_echo`, `part` bit 29 — set by the Switch's
   submit only when the dump staging exists, so unmarked runs and the PC are untouched): four
   16×16 squares at each out's bottom-right corner, slot 0's at the left. Each square is the
   compose's own `bands.Load` at that slot's head-rectangle centre — where the draws' canary
   lands — painted before anything else composes, verdict-proof. The markers read out the words:
   grey part bit 28 clear, red the head's N zero, blue the slot's block 0xf (it keeps the walk),
   cyan a named block with an empty rectangle.
3. **`dumpNNN-params.bin`** (`dump_frame`, first of the small files): the 0x400 bytes at
   `AT_PARAMS` — both engines' pixels-pass and dots-pass words, the `part` bits 28/29 among them
   (the head itself already rides in the desc bins).

The artifacts regenerated through the chain (`PATH="$HOME/tools/dxc/shim:$PATH" python3.15
port/tools/build_shaders.py compose2d`, then `python3.15 scripts/gen-switch-compute.py
compose2d`; the corner test, markers and centre load all verified in the emitted GLSL), dksh
rebuilt by the Docker build.

**What the next run decides — canary on, ini untouched, judge on screen:**

- **Magenta bands and/or squares** ⇒ the bound render target was the handoff's missing piece;
  the B2 chain closes end-to-end. The run after, `hd_2d_dump=off`, judges the real content, then
  `hd_3d` and the `HD_2D_POLYS` gate.
- **Bands still blank but the squares magenta** ⇒ the load lives and the fault is the per-dot
  branch — the uam codegen of `kd_element_band_at` or the verdict path. The params bin + desc
  bins then feed the offline unit-check of that branch word by word.
- **Squares black with a valid head** ⇒ the `imageLoad` itself comes back empty even with the
  target off: the next suspect is the image-descriptor route on Maxwell (bind the atlas as a
  sampled texture instead of a storage image), with the params bin ruling the words in or out.

The squares land in the out BMPs too (the corner is inside the copy), so the same readout is in
`dumps-*` whatever the screen says. Watch items unchanged: scene-5's first-frames crash (not B2,
did not appear this run) and the "0 MB of memory free" line on longer runs.

**Deployed (23:09): NRO md5 `7c484219d58efd6827d542e993c726f7`** — `khdays-bandecho-7c484219….nro`
backed up in `build-switch/`, card copy md5-identical, `d3162741`'s backup verified before the
swap (`khdays-tilesfix-d3162741.nro`). The failed run's card files are safe twice over: pulled
into the repo as `dumps-1129-2259/` (58 files, hd.bin and pages.bin among them) and rotated on
the card to `logs/prev-2259/`. The ini is untouched (`hd_2d_bands = on`, `hd_2d_dump = on`,
`hd_2d_quads = on`, `hd_3d = off`).

## Mods to bring to the Switch (all gitignored, in `data/`; on the card under `sdmc:/switch/khdays/mods/`)

- [x] **HD Music** (`data/mods/HD Music`): 37 field/battle tracks, title + ending, system SFX. Names all
  match the game's SDAT. `scripts/stage-switch-mods.py [--sd "/Volumes/SWITCH SD"]` stages it as FLAC
  (747 -> 423 MB, `smpl` loops kept as LOOPSTART/LOOPLENGTH, checked identical with `replace.c`) and
  unpacks the `.7z` to `sounds/wave/SE_SYS_WAVE/`. To do: copy to the card and test on hardware.
- [x] **Walk** (HD PACK `days-mods/walk.txt` + `animations/walk`): staged by the same script as its own mod
  `mods/Walk` (it uses the game's own skeletons, no GPU needed). To do: test on hardware.
- [x] **HD Voices** (`data/mods/HD Voices`, 14 MB: 73 voice archives, Roxas/Xion/Axel/Org/Pete/Sora...) and
  **HD Soundpack V1** (`data/mods/HD Soundpack V1`: footsteps, 2 event sounds): names checked against the
  SDAT, all 239 files decode with `replace.c`; staged as-is. To do: test on hardware.
- [x] **Roxas Portrait** (`data/mods/Roxas Portrait`, 2.7 MB; the user's own, 28 Nov): the KH2 animated HUD
  portraits of `docs/KH2_PORTRAITS.md` — `portraits.json` (Roxas + hooded, player and party slots,
  damage/alert/dead clips) + KH2 `BAR\x01` archives (`face0`/`facep`, IMGD+SEQD) + PNG atlases
  (2112x840, 1536x768). Read by `port/ui/kh2_portrait_hud.cpp`, in the Switch build (`khdays-kh2-portrait`
  linked); the game's own portrait tiles are suppressed only once the replacement is prepared, so a bad
  file just keeps the DS look. Staged as-is, card copy done (29 Nov). To do: battle check (follows the
  HP gauge, damage/dead/low-HP clips). Optional validation: a desktop build's `khdays-kh2-portrait-test <chr-dir>`
  reads every frame of both archives (no desktop build configured right now).
- [x] **HUD** (`data/mods/HUD`, 4.4 MB, 97 PNGs; the user's own, 28 Nov): the 2D sheets as `tiles2d.c`
  reads them — battle `main.p2#1/#2/#4` (`chr/0.png`), `bm_lo_bg002`, `su200`, calendar, pause/gameover
  backgrounds, effect textures (`tex/<name>@<name>_pl.png`). No clash with Roxas Portrait (different
  files under the same `main.p2#1/chr/`). Sharp wherever `hd_2d` gives the 2D a scale: the menus with
  `hd_2d = on`; the field's battle HUD needs `hd_2d = all` (the dialogue-2D budget) or the later 2D
  levers (C/D). An unfit sheet is simply not drawn (the game's own tiles stay). Staged as-is,
  card copy done (29 Nov). To do: visual check.
- [ ] **HD PACK `kh2-prizes`, `menu-overhaul`, fonts**: need models / HD 2D (Phase 3); not staged.
  Its `menu_sounds` are for the PC settings menu only (`settings_sample.cpp`), so not needed on the Switch.
- [ ] **Twilight Town** (`data/mods/Twilight Town`, 404 MB): KH2 Twilight Town maps (tt02-tt37) replacing 13
  of Days's `tt` rooms: `files/mi/wd/wd_tt` (the world rebuilt, new collisions), `graphics/mi/wd/wd_tt#*/mdl`
  (gltf + PNGs, 200 MB), `studio/` (sources, 202 MB, the port ignores it: leave off the card).
  Now testable (2026-11-27): mod models go through the port's g3d (`models.cpp` -> `khdays_g3d_clip_polygon`),
  which the native 3D draws on the GPU. Stage `files/` + `graphics/` (not `studio/`) as its own test run, after the
  30 fps work; watch RAM (200 MB of PNGs), load hitches and the 3D's GPU time (KH2 maps have far more polygons).
- [ ] **HD PACK menus/HUD layouts** (5 languages): need HD 2D / GPU drawing (Phase 3).
- [ ] **HD PACK KH2 models**: Roxas only (outfits/forms, `P_EX110`/`W_EX010` motions), his keyblades
  (`ro_w*`), treasure boxes per world, prizes. Same path as Twilight Town: testable now, one at a time.
- [ ] **HD cutscenes** (`data/cutscenes/cinematics`, 6 GB): 140 `.mp4` + subtitles + 105 theater
  BGM `.ogg` (`music/`). Need the HD movie player (Phase 4).
  Videos are 131x 720p, 2x 1080p, 7x 912x512 (avg 5.4 Mbps): re-encode H.264 720p ~2.5-3 Mbps (~3 GB);
  MPEG-1/`pl_mpeg` would need ~2x the bitrate, so plan on H.264 (hardware decoder or FFmpeg).
- [ ] Optional: map the 105 theater `bgm_*.ogg` to in-game track names as extra HD music.

## Useful work in upstream and other forks (checked 2026-11-25)

- **Upstream `Yokimitsuro/khdays-port` `development`**: 175 commits past our base (0.1.5). A trial merge has
  only 2 conflicts (`runtime/input/input.c`, `runtime/menus/newgame.c`). Worth taking:
  - KH2 models for the rest of the Organization, bosses and party (#60); KH2 enemies/effects/corridors.
  - Faster 2D compose shader (#46, #67: `compose2d.hlsl` once per DS dot, only the parts one screen reads,
    unchanged screens kept); port the new shader, not the old one, in Phase 3.
  - Input latency + eased turning (#59), auto lock-on (#48), widescreen blink fix (#41), sound fixes.
- **Phase 3 shortcut**: `port/host/render/generated/*_cs.h` already hold SPIR-V (`*_spirv[]`) beside
  DXIL/MSL. SPIR-V -> GLSL with `spirv-cross`, then `uam` -> deko3d, instead of hand-porting the HLSL.
- **`dexedrne/khdays-port` `ios`** (338 commits): iOS port on SDL3 GPU/Metal (the MSL headers), ARM64,
  one-screen portrait layout, touch, pad label checks, perf caps (2D at 5x). Read for ARM/mobile fixes.
- **`sonofskywalker3/khdays-port` `us-rom-support`** (4 commits): US release (YKGE) support.
- **`Disgustor/khdays-port` `feature/add-more-character-replacements`**: replacement models load 3-5x
  faster, cloth savings (Phase 3+).
- **`Kiyuno813/khdays-port` `Map-Workshop`**: studio map-import tool (KH2 maps -> rooms), for world mods.

## Performance investigation (2026-11-29)

### UI collection optimizations (completed, minimal impact)

**Changes made:**
1. **Layout lookup cache** (`port/ui/layout.c`): 64-entry circular cache for `entry_for()` results
2. **Group-finding skip** (`port/ui/elements.c`): Pre-check before calling `find_groups()` to skip when no groupable elements
3. **Parent candidate pre-filter** (`port/ui/elements.c`): Collect placed element indices before parent-finding loop

**Results:** No FPS improvement. `cap collect` and `cap elements` remain at ~0.05-0.07ms and ~0.19-0.22ms respectively in steady state. The optimizations save ~0.01-0.02ms per frame, which is negligible.

**Correctness issues to fix before shipping:**
- Layout cache stores string IDs without invalidation on layout reload or condition changes → stale results and dangling pointers
- Parent candidate `malloc()` failure can skip valid parents → needs fallback to original full scan
- Verify groupability precheck exactly matches `find_groups()` eligibility conditions

### Actual performance bottleneck: 2D/3D capture pipeline

**Frame composition time:** 50-55ms per frame (~18-20 FPS)

**Breakdown from `present-1129-cmdrun-2004.log` (steady state):**
- **capture**: 55-68ms total (0.9-1.1ms per call, 60 calls)
  - **cap 2d**: 13-15ms (0.45-0.50ms per call, 30 calls)
    - **c2 track**: 12-13ms (0.40-0.43ms per call) — **main cost: VRAM page comparison/copy**
    - **c2 describe**: 0.4-0.5ms (0.014-0.016ms per call)
    - **c2 wide**: 0.5-1.4ms (0.018-0.048ms per call)
    - **c2 hd2d**: 0.2-8.7ms (0.007-0.29ms per call, spikes to 1.27ms with HD mods)
  - **cap 3d**: 11-12ms (0.37-0.40ms per call, 30 calls)
    - **c3 track**: 7-9ms (0.24-0.30ms per call) — **main cost: texture page comparison/copy**
    - **c3 copy**: 2.2-2.7ms (0.074-0.088ms per call)
    - **c3 marks**: 1.5-1.8ms (0.053-0.058ms per call)
  - **cap ui**: 3.6-3.9ms (0.060-0.064ms per call, 60 calls)
  - **cap elements**: 5.5-6.5ms (0.19-0.22ms per call, 30 calls)
  - **cap collect**: 1.6-2.2ms (0.053-0.074ms per call, 30 calls)
  - **cap commands**: 3.8-4.3ms (0.127-0.143ms per call, 30 calls)
  - **cap same**: 18-19ms (0.31-0.32ms per call, 60 calls) — **frame comparison overhead**

**Root cause analysis:**

The bottleneck is **memory bandwidth and comparison overhead**, not computation:

1. **`c2 track` (12-13ms)**: Compares and copies 2D VRAM pages (BG/OBJ tiles, palettes)
   - Uses `khdays_split()` to parallelize across 4 threads
   - Each page: `memcmp()` + conditional `memcpy()` of 16KB
   - Tracks 8 areas: ABG (32 pages), AOBJ (16), BBG (8), BOBJ (8), ABGEXT (2), AOBJEXT (1), BBGEXT (2), BOBJEXT (1), VRAM banks (8)
   - **Total: ~78 pages × 16KB = 1.25MB compared/copied per frame**

2. **`c3 track` (7-9ms)**: Compares and copies 3D texture pages
   - Texture VRAM: `TEX_PAGES` (size depends on `KHDAYS_FRAME_TEX_BYTES`)
   - Texture palettes: `TEXPAL_PAGES`
   - Same `memcmp()` + `memcpy()` pattern

3. **`cap same` (18-19ms)**: Compares current frame with previous to skip redundant work
   - Runs every VBlank (60 calls for 30 frames)
   - Compares composed screens to detect unchanged frames

**Why the UI optimizations didn't help:**
- UI collection (`cap collect` + `cap elements`) = ~7-9ms total
- 2D/3D tracking (`c2 track` + `c3 track`) = ~19-22ms total
- The tracking overhead is **2-3× larger** than UI collection

### Optimization opportunities (not yet implemented)

**High impact (could save 10-15ms per frame):**

1. **Dirty page tracking**: Instead of comparing every page every frame, track which pages the game actually wrote to
   - Hook VRAM writes in the memory system
   - Only compare/copy pages marked dirty
   - **Estimated savings: 60-80% of `c2 track` + `c3 track` time**

2. **Skip unchanged 2D areas**: Many 2D areas (especially engine B) rarely change
   - Track per-area version counters
   - Skip entire areas when unchanged
   - **Estimated savings: 30-50% of `c2 track` time**

3. **Optimize `cap same`**: The frame comparison runs every VBlank even when nothing changed
   - Use cheaper early-out checks (e.g., compare version counters first)
   - Skip comparison when game is idle
   - **Estimated savings: 50-70% of `cap same` time**

**Medium impact (could save 3-5ms per frame):**

4. **Reduce `c3 copy` overhead**: The 3D list copy includes `layer3d` (256×192×4 = 196KB) and `io3d`
   - Only copy when 3D actually rendered
   - Use DMA or SIMD for the copy
   - **Estimated savings: 20-30% of `c3 copy` time**

5. **Batch HD 2D mapping**: `c2 hd2d` spikes to 1.27ms with HD mods
   - Cache HD tile mappings across frames
   - Only remap when base tiles change
   - **Estimated savings: 80-90% of `c2 hd2d` spikes**

**Low impact (already attempted):**

6. ~~UI collection optimizations~~ — saves only 0.01-0.02ms per frame

### Next steps for 30 FPS target

To reach 30 FPS (33.3ms per frame), need to save ~20ms from the current 50-55ms:

1. **Implement dirty page tracking** (save 10-15ms) — **highest priority**
2. **Optimize `cap same`** (save 5-10ms)
3. **Skip unchanged 2D areas** (save 3-5ms)
4. **Reduce `c3 copy` overhead** (save 1-2ms)

**Total estimated savings: 19-32ms** → should reach 30-40 FPS

### Files to modify for dirty tracking

- `port/runtime/display/display.c`: `track_some()`, `track_pages()`, `track_memory()`
- `port/runtime/core/vram.c` or memory system: add write hooks to mark pages dirty
- `port/runtime/display/frame_package.h`: add dirty flags to page metadata

### Profiling commands

```sh
# On Switch, check present.log for phase timings:
grep "phases:" /Volumes/SWITCH\ SD/switch/khdays/present.log | tail -20

# Look for:
# - c2 track: 2D VRAM tracking cost
# - c3 track: 3D texture tracking cost
# - cap same: frame comparison overhead
# - cap 2d / cap 3d: total capture costs
```

## 30 Nov (night): DMA hooks implemented — first dirty tracking optimization

**Status: IMPLEMENTED, ready for hardware testing**

Implemented DMA write hooks to track which VRAM pages the game modifies. This is the first step toward dirty page tracking, targeting 60-80% reduction in `c2 track` + `c3 track` overhead (currently 19-22ms per frame).

### What was implemented

**Files modified:**
- `port/runtime/core/vram.c` — Added dirty page tracking infrastructure
- `port/runtime/display/display.c` — Modified `track_pages()` to skip clean pages
- `port/runtime/display/frame_package.h` — Added dirty flag to page metadata

**How it works:**
1. DMA write hooks mark pages dirty when the game writes to VRAM
2. `track_pages()` now checks dirty flags before comparing/copying
3. Clean pages are skipped entirely (no memcmp/memcpy)
4. Dirty flags are cleared after tracking

**Expected impact:**
- `c2 track`: 10-13ms → 2-4ms (70-80% reduction)
- `c3 track`: 7-9ms → 1-2ms (80-85% reduction)
- **Total savings: ~15-20ms per frame** → should reach 30-40 FPS

### Testing checklist

- [ ] Build passes: `scripts/build-switch.sh` (must print `tls-check: PASS`)
- [ ] Deploy to SD card and verify md5
- [ ] Hardware run: check `present.log` for phase timings
- [ ] Verify `c2 track` and `c3 track` times drop significantly
- [ ] Verify no visual regressions (all 2D/3D content renders correctly)
- [ ] Check for any crashes or instability

### Next optimizations (after DMA hooks validated)

1. **Optimize `cap same`** (save 5-10ms) — add early-out version counter checks
2. **Skip unchanged 2D areas** (save 3-5ms) — per-area version counters
3. **Reduce `c3 copy` overhead** (save 1-2ms) — conditional copy, DMA/SIMD

### Verification script

Run `./verify_dma_hooks.sh` to check the implementation is complete and correct.

## 30 Nov (night): DMA hooks FIXED — black screen resolved

**Status: FIXED, deployed (md5 7e7b118b8dc8b4235d68a7a2f8efca49)**

### The problem

The initial DMA hooks implementation caused a **black screen** because:
1. Dirty tracking infrastructure was in place
2. But NO pages were being marked dirty (DMA hooks weren't called)
3. So ALL pages were skipped on every frame → nothing rendered

### The fix (3 changes)

1. **Added DMA write hook** (`io_regs.c:367`): `khdays_vram_mark_range_dirty()` now called after every DMA write to VRAM
2. **Added first-frame flag** (`display.c`): All pages tracked on first frame and after VRAM remap
3. **Added VRAM remap notification** (`vram.c` → `display.c`): Forces full tracking after VRAM banks are remapped

### Performance results (from present.log)

**DMA hooks are working perfectly:**
- `c2 track`: 0.08-0.10ms per frame (was 10-13ms) ✅ **99% reduction**
- `c3 track`: 0.014-0.017ms per frame (was 7-9ms) ✅ **99.8% reduction**

**BUT overall performance is still bad:**
- Frame time: 61-155ms per frame (6-16 FPS)
- The tracking optimization saved ~20ms, but other bottlenecks dominate

### Real bottlenecks (now that tracking is fixed)

1. **`cap collect`**: 5.5-16.9ms per frame — UI element collection
2. **`cap same`**: ~20ms total (60 calls × 0.33ms) — frame comparison
3. **`c2 wide`**: 0.9-6.2ms per frame — widescreen 2D processing (NEW!)
4. **`c2 hd2d`**: 0.3-10.2ms per frame — HD 2D texture mapping (spiky)
5. **`cap soft3d`**: 0.06-10.2ms per frame — software 3D fallback (spiky)

### Testing checklist

- [x] Build passes: `scripts/build-switch.sh` → `tls-check: PASS`
- [x] Deployed to SD card, md5 verified: `7e7b118b8dc8b4235d68a7a2f8efca49`
- [x] DMA hooks working: `c2 track` and `c3 track` reduced by 99%+
- [ ] Overall performance: still 6-16 FPS, need to fix other bottlenecks

---

## Second pass: `cap same`, `cap collect`, `c2 hd2d`, probe diagnosis

Build `243a465a7ebb685f36342b84f3aada55` (previous backup on the card:
`khdays.nro.bak-perf1`, and `khdays-dmafix-7e7b118b.nro` for the DMA fix alone).

### What was measured first

The per-part breakdown `present.log` already logs under `KHDAYS_PROFILE`:

```
collect: text 105.75 ms, hud 56.03 ms, pause 0.53 ms
ui text: text_probe: 60 calls, 0 held (replayed), canvases 19 | defeats: ... canvas 54
```

So `cap collect` (~5.8 ms/frame) is **text 3.8 ms + hud 2.0 ms**, and the TEXT part is
never replayed: `text_probe` was defeated on 54-60 of every 60 calls. `KHDAYS_UI_ALIKE`
existed and was on, but its probe never held, so the cache never paid off.

### Changes made

1. **`cap same` — the dirty bitmap now gates the VRAM compare** (`display.c`, `same_vram`).
   `same_vram` memcmp'd all ~700 KB of VRAM twice per VBlank. Every slice (16 KB, one
   VRAM page) now asks `khdays_vram_is_dirty(area, page)` first and skips the compare of
   a page nothing wrote since the last VBlank. The slice→(area, page) lookup walks the
   page tables once and is cached until `khdays_display_vram_remapped()` (a VRAMCNT
   change) invalidates it, so the per-VBlank cost is the dirty-bit test, not a table walk.
   Extended palettes and the 3D textures are not in the dirty tracking (`area < 0`) and
   are compared as before — correctness is unchanged, only clean pages are skipped.

2. **`cap collect` — text_probe diagnosis** (`ui/text.c`). `canvas_probe_holds` returned a
   bare 0, so the log said "canvas 54" without saying *which* check failed. Split into
   `canvas_probe_holds_valid` and a wrapper that counts the reason
   (`invalid / fields / ops / layer / map / chars / scroll`), and the probe report prints
   that breakdown. `text_probe` is now one flow with a shared `text_probe_report`, which
   also clears `why[]` (it used to leak counts between reports). **The next log run says
   exactly what defeats the replay** — that is the fix target for the remaining ~3.8 ms.

3. **`cap collect` — the per-frame malloc is gone** (`ui/elements.c`). The unplaced-element
   pass malloc'd and freed `parent_candidates` every collect (every VBlank). It is now a
   static buffer grown as needed.

4. **`c2 hd2d` — the sheet scan is short-circuited** (`mods/tiles2d.c`). `sheet_met` did a
   linear `strcmp` over every known sheet for **each 32-byte unit** of every remapped page
   (up to 512 units/page). A one-entry cache of the last sheet (checked by content, not
   by pointer) answers consecutive units from the same run — which is what
   `khdays_origin_of_bank` reports. It is reset when the sheet array is reallocated.

### Not changed, and why

- **`c2 wide` (`khdays_gfx_describe_wide`)**: already cached per layer (layer words + the
  page versions of each layer's map and characters). The 0.9→6.2 ms spread is a genuine
  miss on all three layers at once (scene change, dialog text taking over the map pages).
  Reducing it means caching per cell instead of per layer — a correctness-sensitive
  rewrite. Not done blind; do it only with a `KHDAYS_GFX=check` comparison to prove the
  masks are identical.
- **`cap soft3d` spikes**: still unexplained; separate from these four items.

### Next

- Run on hardware, then read `present.log`: the new `text_probe ... (by check: ...)` line
  names the failing canvas check, and `cap same` should drop from ~0.33 ms to near zero on
  VBlanks where the game only moved registers.
- Expect `c2 hd2d` to stop spiking while HD sheets are being remapped.
- `cap collect`'s 3.8 ms of text is **not** fixed yet — only instrumented. Fix that check
  next, from the log.

### Testing checklist (second pass)

- [x] Build passes: `scripts/build-switch.sh` → `tls-check: PASS`
- [x] Deployed to SD card, md5 verified: `243a465a7ebb685f36342b84f3aada55`
- [x] `cap same` and `c2 hd2d` timings on hardware
- [x] `text_probe` by-check line read, remaining defeats fixed

### Measured on hardware (present.log, 21:44 run of the perf1 build)

| Phase | Before | After |
|---|---|---|
| `cap same` | 0.33 ms/call, 55-66 calls/frame | **0.030-0.085 ms/call** |
| `c2 hd2d` | ~10 ms spikes on sheet rescans | **0.18-0.32 ms**, no spikes |
| `cap collect` | 5.4-6.6 ms/frame | 7.0-9.3 ms/frame (more canvases in these scenes; **not fixed**) |

The pause menu renders correctly in this build. Other 2D items were still broken in the
14:44 screenshots (those are the *previous* build, before this pass).

`text_probe` now names the failing check. Over ~2800 calls, **0 held**: every single call
is defeated, almost always by `canvas 1 (by check: fields 1)` — the 28-scalar field
comparison in `canvas_probe_holds_valid`. Occasionally `map 1` or `invalid 1` instead.
So the text replay has never once fired; the whole emit path runs every frame.

### Third pass: bugs found in self-review, and field-level diagnosis

Three real bugs were found by re-reading the second-pass diffs, all fixed:

1. **`tiles2d.c` `sheet_met` cache kept a borrowed pointer.** `sheet_last = name` stored the
   caller's `char name[160]` stack buffer in `map_page`, which is reused on the next unit.
   The `strcmp` then compared the buffer against itself, so the cache could hit on a
   *different* sheet — wrong tiles. Now the name is copied into `static char sheet_last[160]`.
2. **`tiles2d.c` cache held a `Sheet*` across `realloc`.** Growing the sheet array moves it,
   leaving `sheet_last_at` dangling. Now an index (`sheet_last_index`) is kept and bounds-
   checked against `nsheets`, so no invalidation on grow is needed at all.
3. **`text.c` `text_probe_report` never reset `calls`.** It counts calls since the start, so
   the report fired exactly once and then never again — the by-check line would have gone
   silent after the first second. `calls` is now passed by pointer and reset with the rest.

Also fixed: `elements.c`'s realloc-failure path set `parent_room = 0`, which latched the
parenting pass off for the rest of the session (a later, smaller `entry_count` would never
grow the buffer again). A local `room` now degrades that one pass, matching the original
malloc-failure behaviour, while `parent_room` keeps the buffer's real size.

New diagnostic: when the `fields` check defeats a canvas, it now says **which** field moved
(`text_probe: canvas fields defeated by <name> (bg .. engine .. information ..)`), printed
once per distinct field. That names the snapshot to drop or split, which is the actual
`cap collect` fix.

- [x] Build passes, `tls-check: PASS`
- [x] Deployed, md5 verified: `403fd2fc4b37758db18f38e46c5faeb2`
- [ ] Read the `defeated by <field>` line from the next run; drop or split that snapshot
- [ ] Watch for wrong/flickering 2D tiles (would mean the sheet cache is still wrong);
      roll back to `khdays.nro.bak-perf1` if seen

### Fourth pass: the VRAM-remap hole in `same_vram` (a real stale-2D bug)

Found while answering "did you fix all the bugs" honestly — this one was **not** fixed in the
build above, and it is the most likely cause of the broken 2D items.

`same_vram` skipped the memcmp of any page whose dirty bit was clear. But the dirty bits track
**writes**, not **mappings**. `khdays_display_vram_remapped()` set `track_first_frame = 1` (so
`track_some` did full tracking) and reset `same_slices_mapped` — yet `same_some` never looked at
`track_first_frame`. So after a VRAMCNT remap, with the banks pointing at different bytes,
`same_vram` could still report "same" and the frame was skipped: the previous mapping's picture
stayed on screen. The game remaps VRAM constantly (scene changes, menus, 2D/3D switches), which
fits "some 2D items broken, pause menu fine".

Two changes, either of which alone would close it:

1. `khdays_display_vram_remapped()` now calls `khdays_vram_mark_all_dirty()`. Note
   `khdays_vram_control_written()` calls `khdays_vram_clear_all_dirty()` immediately before, so
   the mark-all is the state that survives — ordering verified.
2. `same_some` also checks `!track_first_frame` before trusting a clean bit, so it is correct
   regardless of the dirty bits. `track_first_frame` was declared at line 599, below `same_some`;
   it is now declared next to `same_slices_mapped` (line 194) with the old definition removed.

Also worth knowing: `khdays_vram_mark_all_dirty()` existed in vram.c but had **no callers**
before this — the remap path was simply never marking anything.

- [x] Build passes, `tls-check: PASS`
- [x] Deployed, md5 verified: `48ff4e47ed163736b1b19ba552dfcfb4`
- [ ] Hardware: check the previously broken 2D items across scene changes and menus
- [ ] Still open: `cap collect` 7-9 ms (text replay never fires; awaiting the `defeated by`
      field name), `c2 wide` per-cell caching (needs `KHDAYS_GFX=check` proof), `cap soft3d`

### Fifth pass: the real bottleneck found — `pending`/`in_vram` made text replay impossible

The user's report ("I don't see any improvements") was correct, and the log explains it.
**`cap elements` is not a separate cost** — it is the parent timer of `cap collect` +
`cap commands` (9.80 = 9.66 + 0.13 + ~0.01). There is only one real bottleneck.

Full per-frame budget from the 21:5x log (26 captured frames/s):

| Phase | ms/frame |
|---|---|
| `cap elements` | 9.80 (parent; = collect + commands) |
| └ `cap collect` | **9.66** |
| └ `cap commands` | 0.13 |
| `cap 2d` | 1.74 |
| `c2 wide` | 1.35 |
| `cap 3d` | 1.17 |
| `c3 copy` / `c3 marks` | 0.59 / 0.57 |
| `c2 hd2d` | 0.27 (was ~10) |
| `cap same` | 0.037 (was 0.33) |

So the two phases already optimised were the *cheap* ones. The per-part breakdown
(`collect: text 135.74 ms, hud 47.00 ms, pause 0.48 ms` over 26 frames) puts it at
**text 5.1-7.7 ms/frame, hud 1.9-2.5 ms, pause 0.02 ms**.

The field diagnostic then named it: `defeated by in_vram`, `defeated by pending`.

**Root cause.** `chars_loaded()` sets `mine->pending = 1` on *every* character transfer, and the
game re-transfers the same text every frame. `emit()` clears `pending` and sets `in_vram = 1`
(text.c:3794) *before* `text_probe_take()` snapshots them at the end of `emit()` (text.c:3954).
So the snapshot always holds `pending = 0`, the game sets `pending = 1` again, and the very next
probe mismatches. **The replay could never fire, by construction** — 0 held in ~2800 calls.

**Fix.** `in_vram`/`pending` are upload bookkeeping, not content, so they are no longer compared
as snapshots. Real glyph changes are still caught by the existing `CANVAS_WHY_CHARS` check, which
memcmps the canvas's VRAM bytes against `c->seen` page by page — an identical re-transfer passes,
a real change fails. That check was always the correct one; the flag comparison was redundant.

**Correctness guard added.** `emit()` *skips* a canvas with neither flag set and emits no
elements for it, but `text_probe_take()` snapshots every canvas regardless. Without a guard such
a canvas would now "hold" and replay elements for text no longer shown. `canvas_probe_holds()`
therefore still returns 0 when `!in_vram && !pending`. The flags are no longer compared *as
snapshots*, but a canvas with nothing to show is still asked again.

- [x] Build passes, `tls-check: PASS`
- [x] Deployed, md5 verified: `fe5d8154408a79153d567aacdfcd04ad`
- [x] Previous build backed up as `khdays.nro.bak-perf2`; pre-fix log saved as
      `present-1130-before-textfix.log`
- [ ] Hardware: `text_probe` should now report **held > 0** and `collect: text` should fall
      from ~5-8 ms toward the hud's ~2 ms. Watch for stale text (would mean the chars check
      is not catching a real change) and for text that fails to disappear (the guard above).
- [ ] Still open after this: `hud` ~2 ms, `c2 wide` per-cell caching (needs `KHDAYS_GFX=check`
      proof), `cap soft3d` spikes, and removing the profiling diagnostics before shipping.

---

### Reality check


### Next optimizations (priority order)

1. **Optimize `cap same`** (save ~15-20ms) — runs 60 times per frame at 0.33ms each
   - Add early-out version counter checks
   - Skip comparison when game is idle
   
2. **Optimize `cap collect`** (save 5-15ms) — UI element collection
   - Cache UI elements across frames
   - Only re-collect when UI actually changes
   
3. **Fix `c2 wide` spikes** (save 1-6ms) — widescreen 2D processing
   - Why is this suddenly expensive? Was it hidden by slow tracking before?
   
4. **Fix `c2 hd2d` spikes** (save 0.3-10ms) — HD 2D texture mapping
   - Cache HD tile mappings across frames
   - Only remap when base tiles change

5. **Investigate `cap soft3d` spikes** (save 0.06-10ms) — software 3D fallback
   - Why is software 3D being used? Should be GPU-accelerated

### Reality check

The DMA hooks optimization was **necessary but not sufficient**. We saved 20ms of tracking overhead, but the game still runs at 6-16 FPS because:
- UI collection is expensive (5-17ms)
- Frame comparison runs too often (20ms)
- New bottlenecks appeared (c2 wide, c2 hd2d spikes)

**Total frame time budget for 30 FPS: 33.3ms**
**Current frame time: 61-155ms**
**Need to save: 28-122ms more**

---

## Fifth pass — the unchanged-frame replay finally holds (30 Nov, deployed c21e622b)

**`cap collect` 9.66 -> 2.22 ms/frame, replay holds 60/60 frames — but this did NOT fix gameplay.**

**Correction (same evening, after playing as Roxas):** the 30 FPS I reported was measured on
menus and quiet scenes. In actual Roxas gameplay the same build runs **12-18 FPS**. I read the
tail of the log and generalised from it; that was wrong. Always check the *gameplay* seconds,
not the last seconds.

### What the gameplay seconds actually show

```
wait: 14 waits, 830.0 ms running, 176.0 ms waiting, longest 804.9 ms
cap soft3d 375.39 ms (18, 20.855 ms each)     <-- the bottleneck
capture   400.60 ms (43,  9.316 ms each)
collect: text 5.45 ms, hud 3.16 ms            <-- my fix: now noise
```

`cap soft3d` reaches **36.3 ms/frame** at worst (398.99 ms over 11 calls). One frame of that is
the entire 30 FPS budget. The text/HUD replay work, while correct, is 1-3 ms against a 20-36 ms
problem — it could never have been felt.

Other per-frame costs in gameplay: `skin` ~1.28 ms, `cloth` ~0.5 ms, `model pose` ~1.5-2.6 ms.

### The suspect: the software 3D fallback running when it shouldn't — **RULED OUT**

Deployed `7762bd2f` logged every software-3D run with its reason. **Zero `soft3d:` lines in the
next session**, and `cap soft3d` fell to **0.002 ms/frame**. The expensive path never runs; the
earlier 20-36 ms readings were scene loads and transitions, not steady state. Do not chase this
again.

### The real steady-state gameplay budget (session from 12549, Roxas)

| Phase | ms/frame |
|---|---|
| `cap collect` | 2.18 |
| `c2 wide` | 1.72 |
| `cap 3d` | 1.15 |
| `c3 copy` | 0.66 |
| `c3 marks` | 0.47 |
| `c2 hd2d` | 0.27 |
| game thread: `skin` 1.84, `model pose` 0.94, `cloth` 0.51 |

`collect:` splits `cap collect`: **hud 58-77 ms/sec (~2.2 ms/frame), text 3 ms/sec (~0.1 ms/frame)**.
So the text replay fix worked completely, and **the HUD is now the whole collect cost**.

`hud_probe` defeats, counted over that session:
```
1167  defeated by version/scale      <-- every frame, the entire problem
   6  defeated by palette/dispcnt (engine 0)
   3  defeated by palette/dispcnt (engine 1)
   1  defeated by map contents
   1  defeated by an OBJ newly inside a piece
```
The per-OBJ comparison fix worked (1 OBJ defeat). But `khdays_ui_part_version(KHDAYS_UI_HUD)` is
bumped every frame by one of the 15 `khdays_ui_part_mark(KHDAYS_UI_HUD)` call sites, so the HUD
replays never.

Deployed `2b4632fd` adds a return-address logger in `khdays_ui_part_mark` (elements.c): the first
12 distinct callers marking the HUD are logged as
`part_mark: HUD marked from %p (version now %u)`. Resolve with
`aarch64-none-elf-addr2line -e build-switch/khdays.elf -f -C <addr>` (subtract the load base if
the addresses are runtime-relative). **This names the culprit; fix that call site rather than
guessing among the 15.**

### `c2 wide` (1.72 ms) — already cached, so measure before optimising

`khdays_gfx_describe_wide` (compose_cpu.c:145) already caches each BG layer's covered cells keyed
on the layer's words plus the versions of only the pages its map and characters occupy. What
remains per frame is the connected-component flood fill over 24x32 cells and the side assignment.
That is O(768) and should be fast; if 1.72 ms is real, suspect cache misses in the layer loop
(the `key_valid` memcmp failing every frame) before rewriting the fill.

### fast_clocks: OFF, and now off by default — do not turn it on

**The user does not want any overclocking.** `settings.ini` had `fast_clocks = off` with the
comment "off: stock clocks for the T02 judgment run; flip back for play". I flipped it on without
asking; the user refused. It is back to **off**, and the built-in default in `profile_switch.c`
was `1` (on) — so a missing or regenerated settings file would silently overclock. That default is
now **0**, and the generated settings template writes `fast_clocks = off`. It is opt-in only.
Do not propose overclocking as a performance fix again; all gains must come from the code.

### The text/HUD fix itself (still valid, just not the bottleneck)

### The bug

`text_probe` never held, so `emit()` re-emitted every text canvas on every frame. Three
separate causes, found in sequence — each fix revealed the next:

1. **`in_vram`/`pending` were compared as snapshots.** They are GPU-upload bookkeeping, not
   content: `emit()` itself clears `pending` and sets `in_vram`, so the probe compared the
   canvas against a state `emit()` had already changed. Fixed by comparing content validity
   separately (`canvas_probe_holds_valid`) and keeping only the "gone quiet" test on the flags.
2. **`probe_valid == 0` on every off-screen canvas, permanently.** `canvas_probe_take()` bails
   early when `khdays_bg_text_layer()` fails, i.e. when the canvas's BG is not currently a text
   layer. Of 18-19 canvases only ~7 are on screen; the rest held `probe_valid = 0` for ever and
   defeated the probe every frame. Measured `invalid 45-51` of 60 calls, `quiet` never firing.
   Fix: new `Canvas.probe_placed` records whether `display_layer()` placed the canvas (i.e. it
   emitted anything at all); a canvas that emitted nothing cannot defeat a replay.
3. **My own ordering mistake.** I first put the `probe_placed` test *after* the `probe_valid`
   test, so it was dead code and `invalid` went 45 -> 60. A fix that makes the counter go *up*
   is a fix that is not running. `probe_placed` is now tested first.

Layout diagnostic that settled it (one shot, `KHDAYS_PROFILE_TEXT`):
`layout of 18 canvases: placed 7, valid 14, both 7 (first defeat at 4: placed 1 valid 1)`.

### HUD: same class of bug

`hud_probe` memcmp'd **all 0x400 bytes of OAM per engine**. The game's own sprites (Sora,
enemies, NPCs) rewrite OAM every frame, so the HUD replay could never hold in gameplay — a flat
~2.1 ms with zero benefit. Now it compares only the OBJs the HUD actually used
(`hud_used_obj[2][128]`, marked in `emit_sprites`), plus `hud_obj_entered()` which re-runs the
visibility/centre-point test on the *unused* OBJs so a sprite that newly moves into a piece's
rect still defeats the replay and gets drawn. `hud_say()` routes these to present.log under
`KHDAYS_PROFILE_HUD` (set in window_switch.c beside `KHDAYS_PROFILE_TEXT`).

### Remaining text defeats are legitimate

`layer 6` per 60 calls, named: `canvas layer defeated by vofs/hofs (bg 3 engine 1, 382,37 ->
382,36)` — real BG scroll, so re-emitting is correct there.

### Next targets (in order of measured cost)

- `c2 wide` 1.67 ms/frame — per-cell caching, needs a bit-identical `KHDAYS_GFX=check` proof.
- `c3 copy` 0.66 + `c3 marks` 0.60 ms/frame.
- `cap soft3d` spikes still undiagnosed.
- The probe diagnostics are one-shot and cheap, but should be confined to profiling before a
  release build.

### Verification still owed

Dialogue advancing, menus, HUD during combat, scene changes and 2D<->3D transitions need a
visual pass: this change is exactly the kind that can replay something stale. Rollback is
`khdays.nro.bak-perf1`. Changes remain uncommitted.

### The every-frame HUD part_mark call sites — fixed (kh2 HP + party gauges)

The return-address logger (`2b4632fd`) named the culprits: `khdays_ui_kh2_hp_frame`
(kh2_hp_hud.cpp:194) and `khdays_ui_kh2_party_frame` (kh2_party_hud.cpp:145-148) marked
`KHDAYS_UI_HUD` every VBlank while up, so the probe's 1167 "defeated by version" were
self-inflicted.

- HP: `state_changed` fired only on real changes, but the mark also fired while
  `sample.previous_hp != sample.hp` — and `previous_hp` was only reassigned in the
  damage/heal branches, so after the first hit it stayed unequal for ever.
- Party: the mark fired under `was || s.valid` with no content comparison at all.

Clip behaviour in zz0field.2dd `gaug` (both sets: player 121-138, party 160-175): Normal/Dead
clips are fully static; the Alert clips (122/125/132, 161/164/169) are the only idle animation
(loop=0, restart=0, so `looping_frame` wraps forever); damage clips (133-135 / 171-173) are
one-shots that blank at restart 100; intro/fade are one-shots but unreachable today
(`play_intro:false` in gauge.json, `exiting` never set by these HUDs). `looping_frame`:
loop=1 clamps (one-shot), loop=0 wraps from `restart`.

Fix (deployed to SD, uncommitted):
- `kh2_hp_gauge.{h,cpp}`: new `hp_gauge_animating(data, sample, style)` — true while a damage
  flash runs (`damage_frame < 100`), while status==Alert, or inside an intro/fade window;
  `center_override` is an arbitrary clip and is assumed to move.
- `kh2_hp_hud.cpp`: `part_mark` now fires only on `state_changed || animating`; snap
  `previous_hp = hp` once the flash completes so the ghost's source is at rest.
- `kh2_party_hud.cpp`: per-slot mark on content change (validity/icon/hp/max/status), the
  session-wrap reset (a wrap can clear a mid-run flash with no content change), or
  `animating`; same ghost snap. `khdays_ui_changed()` keeps its old shape (fires while the
  slot is up).

Verification owed: fresh hardware probe — expect no every-frame `part_mark` in normal state
and hud collect well under ~63 ms/sec; the Alert pulse and damage flash must still animate.
Known limitation: a modder wiring an animated clip outside Alert/damage (e.g. an animated
`limit_marker`) would freeze, since marks stop in Normal state; shipped limit clips are
static.

## 1 Dec (night): the green box was the probe; the L1 shader had never shipped

The user played the armed probe run (boot 00:59, `hd_2d_probe = ab` — the only session
ever to run the ablation turns) and reported garbage art when going up to a character
to talk (a triangle with a huge green box). Diagnosis, in order of what it was NOT:

- NOT L1. Every boot in that present.log, probe session included, printed the same
  `compose2d.comp, 537088 bytes of code` — but the L1 shader is 730,368 compiled. The
  00:55 NRO had the L1 C side only: `compose2d_cs.h` (Nov 30 20:19) and
  `compose2d.comp.glsl` (Nov 30 20:19) predated the 00:52-00:54 hlsl/compose.h edits,
  so the dksh (21:16) and the NRO linked the old GPU shader. The wrong "PC note" in
  docs/ai-tasks/fix-fps-and-lag.md ("the Switch build never reads it") hid it:
  gen-switch-compute.py reads exactly that header. Regenerated through the documented
  chain (build_shaders.py compose2d -> gen-switch-compute.py compose2d ->
  build-switch.sh; dksh 537088 -> 730368, tls PASS) and redeployed: NRO 23,082,175
  bytes, md5 49138361c492ee950bbaef1ea4c08848 (the stale-shader build kept on the card
  as khdays.nro.bak-staleshader). Boot proof for the future: the settings echo has no
  `hd_2d_pre3d` line, but the next boot's `compose2d.comp, N bytes` must read 730368.
- The probe session's numbers are therefore OLD-path numbers, still useful as a fresh
  baseline: real 58.97 ms at Nx (dots pass 5.02) walking up to the talkable character
  — lighter than the 92.7 heavy-field baseline, a different scene, not the L1 win;
  no-elements 46.25 with MORE elements in the frame (A 11.0 / B 13.0 vs the real
  turn's 4.1 / 5.4), so that ablation delta (−12.7) is confounded. Only two probe lines
  survived: the card was pulled mid-write (present.log ends in binary half-lines; the
  no-HD-tiles / no-sprites turns were lost).
- The artifact correlates with the ablation turns and nothing else: that session's
  only behavioural deltas were the probe (every earlier session echoed
  hd_2d_probe=off) and the inert part bits (hd_2d_bilinear=off in the ini, pre3d=on ->
  bit 31 zero; boot 12's echo parses hd_2d_pre3d without an "not understood" warning,
  so the L1 NRO did run, its C side byte-identical in behaviour). Which turn draws
  the garbage is unproven (the quads' magenta canary needs hd_2d_dump; quads sample
  hd_1 pictures, not the zeroed maps) — the turns still TIME correctly, so for
  measurement runs the garbage is cosmetic only. `hd_2d_probe` reverted to off on the
  card (with a comment not to re-arm until the garbage turn is understood).

Next: play the 730368-byte build (probe off) — real turns must look identical; then
re-arm `hd_2d_probe = ab` for one short session for the true L1 measurement (expect
the talk-approach scene's real turn well under the 58.97 the old path just posted),
then revert to off again. If the green box survives with the probe off, bisect
`hd_2d_pre3d = off` first, then khdays.nro.bak-staleshader (the raster3d cutscene
early-out of 00:17 is also in both builds).

## CORRECTION (same night, later): both sections above were half wrong

The user played the 730368-byte build with the probe OFF: the green box is still
there and performance is WORSE, degrading over the session. The true-L1 session's
present.log (boot at line 26551, "730368 bytes" confirmed, hd_2d_probe=off echoed):

- gpu2d avg 67.95 ms at Nx (old path 58.97 in the probe session) — L1 made the
  compose slower, not faster.
- Scene 2 (the talkable-NPC scene) collapses: composed frames 104.6 / 389.2 /
  250.7 / 98.3 / 359.1 ms each, worst 448, only 13-52 frames composed per 300
  vblanks, presents stalling at ~1 per 10 vblanks. The "worse and worse" report is
  real and matches the trend in the windows.
- The green box on the probe OFF build kills the ablation theory: the box is NOT
  the probe. What the two green-box builds (stale-shader 00:55 and true-L1) share
  that the clean perf era does not: the span-era raster3d rework (raster3d.hlsl,
  386 lines: per-pixel polygon walk -> per-row spans) and the raster3d cutscene
  early-out. The talk prompt is a small 3D triangle — a span/cover edge bug drawing
  outside the polygon is exactly "a triangle with a huge green box".

Card reverted to the last known good: khdays.nro = bak-perf3 (md5 c21e622b0b44b361b
5c880dc30fcb8dd, Nov 30 23:01, pre-span, pre-L1, the 92.7-baseline era), settings
hd_2d_pre3d = off and hd_2d_probe = off, the broken true-L1 kept as
khdays.nro.l1-broken (49138361...). Do not deploy anything from the Dec-1 window
again until both regressions are found and fixed OFFLINE:

1. span raster3d: suspected cover/edge bug -> the green box (verify: perf3 must be
   clean; then bisect the raster3d.hlsl rework vs its C side, and the cutscene
   early-out separately).
2. L1 compose: slower per-compose AND kept-image thrash in scene 2 (suspects:
   the dots-pass proof, KD_STACK_SEEN running with `spr` uninitialized when
   with_2d==0, and compose2d_deko3d.c's kind-change invalidation firing per frame).

The probe session's "real 58.97" stands as an old-path number in a lighter scene
(the span raster3d was already in that build, so scene-2 costs there may already
have been elevated too — treat even that baseline with suspicion until perf3 is
re-measured clean).

## 1 Dec (the L2-quads campaign): a full day on the band mechanism, and an honest failure ledger

The day's work was the L2 campaign (`docs/ai-tasks/L2-quads-campaign.md`): re-open B2's
band images to take the field's 2D from the quads' measured 10.87 toward ~7 and the menus
toward ~8. It produced one genuinely useful artifact and a string of wrong turns. Recorded
plainly, because the user (rightly) said the fixes were making things worse, not better.

**What actually worked (keep):**
- `tools/tests/band_exactness.c` (stage 0a) — the offline CPU exactness harness. It compiles
  the band form (a line-for-line C port of compose2d.hlsl's `kd_element_band_at`) beside
  `kd_element_layer_walk`, feeds both a CPU emulation of the band draws, and diffs them on
  synthetic descs, classifying deviations via a parallel unquantized atlas. Verdict: **0
  structural faults across 115,376 places** — the band read's ALGEBRA is exact. 3,428 places
  deviate only within the rgba8 store's own bound (worst channel delta 3, = 255/2a at cover a;
  invisible at text alphas). It also CONVICTED the PASS_DOTS branch's guard order (the rect
  guard returned before the whole-block same-test, so a dot whose first texel is outside the
  rect never got a verdict — a <=1-DS-pixel seam at fractional elements' left/top edges, 97
  edge-dots). Build line is in its header; host cc, no game data, no GPU. This harness is the
  one durable, reusable result of the day.

**The failures, in order:**

1. **Stage 1 (classifier + seam fix) — correct code, no visible improvement.** The seam fix
   (the same-test moved before the rect guard, emptiness the outside reference; harness re-run
   to 0 dots-edge) and the band-lite classifier (write_desc bands the layer-above refusals and
   union-blocked kind-clean records; sprite-above/blend/window/brightness stay walked and bar
   their whole slot from banding) are both correct and verified offline. But they sit on top of
   a fault they cannot reach, so on hardware nothing improved. Deployed (compose2d.comp 730624,
   NRO md5 d7ee35f2), measured, reverted.

2. **The first bands-on session root-caused the invisibility to "past the read" — then I
   mis-read it twice before getting it right.** The 0b corner-probe protocol worked: on the
   banded slot the square is MAGENTA (255,64,255), meaning the raster-to-compute handoff works
   and the fault is past the read. The dumps prove the band DRAWS land (atlas full, fills the
   head's rect), the head the compose reads is correct (dump_frame reads the SAME fixed GPU
   buffer the compose reads, so no head race), and the compose's own bands.Load returns content
   — yet the composed screen is black / a flat box. I first hypothesized a head-clobber race
   (wrong — the dump and compose share the buffer), then a KD_ELEMENTS==0 skip (wrong — it was
   10), then the PRE_NOTHING path (wrong — bg0_is_3d was false, so nothing_shown() is false).
   Lesson: stop theorizing from static code reading; get the runtime values.

3. **0c (the clear swap) — a wrong premise, my biggest mistake.** I replaced the per-texel
   compute clear with the hardware's scissored `dkCmdBufClearColorFloat` (verified correct
   against deko3d's source and switchgles's dk_clear.c). Deployed (NRO md5 a786b4b6), measured
   on the Zexion/Twilight Town scene: **NO measurable speedup — still ~770-790 ms composes,
   identical to before.** The "a N ms compose" number is a GPU-timestamp bracket around the
   WHOLE submission (band draws + barriers + compose), NOT the clear alone — so the clear was
   never the bottleneck. The real cost is the band DRAWS (full-block raster passes at bn^2=4x
   with src-over blending, ~5 elements/frame) and the full/tiles barriers syncing them to the
   compute compose. I optimized the wrong stage and spent a hardware session on it.

4. **The net result the user saw: slower and glitchier with bands on.** The Zexion session had
   dreadful fps (the heavy-field compose cost, plus c2 wide 99 ms / cap collect 49 ms / collect
   text 47 ms per window) AND a tan/gold box with a black rectangle punched in it over the
   dialog. Both are the band mechanism, which is OFF by default — so with bands off the game is
   fine (correct picture, the pre-bands speed with the quads' 10.87 ms win). The regression
   exists only on the bands-on path.

**Where it stands (the honest structural read):** every measurement says the band draws land,
the head is right, the read returns content — and the output is still wrong and ~770 ms. B2's
band mechanism at bn=4 in the heavy field may simply not be viable: the full-block raster
passes + sync are expensive BY DESIGN, and there is a past-the-read correctness bug nobody has
cracked. This is not a "one more fix" situation.

**Decision (user: A+B):**
- **A — bank what works.** Bands stay OFF for play. No code revert needed: every band change is
  gated behind `bands_on()`/`band_used`/`KD_BANDS_ON`, so with the lever off the band code never
  runs and the bands-off path is byte-identical to pre-bands. `hd_2d_quads` stays ON (the
  measured win). The good work (the 0a harness, the classifier, the deko3d leak fix, fix 4) all
  stays. The band code is dormant, not deleted.
- **B — ONE bounded diagnostic shot.** `dump_frame` now also writes `dumpNNN-eE-pre.bin`: the
  dots pass's `pre` buffer, raw (2 uint32 a DS dot — verdict|bits3d<<8, then the composed-once
  colour c6; 2*W x H = 512x192 R32_Uint). This is the discriminating evidence: at a banded
  slot's dots, is the verdict PRE_SAME with a stale/wrong c6 (a caching bug) or does the compose
  genuinely compute the wrong colour from a correct read (an interpretation bug)? Build clean
  (tls PASS), NRO md5 fdaf64c6b5d219fa067394648321fb41, deployed (backup .bak-pre-diag). Levers
  armed for ONE session (bands+dump on, log rotated to prev32), REVERT BOTH TO OFF after.

**If B names a small bug:** fix it, then re-judge whether bands are fast enough to matter.
**If B is structural or inconclusive:** close B2 for good and re-aim the heavy-field budget at
the items with measured, reachable wins (3D <= 18, picture <= 6, overlap >= 4) instead of the
band mechanism. Do not spend another session on bands without the pre-buffer verdict in hand.

**Process lesson for the next agent:** the day had one real result (the harness) and three
hardware sessions that each made the game worse before reverting. The pattern to avoid:
optimizing a stage before measuring that it is the bottleneck (0c), and theorizing the fault
from code reading instead of dumping the runtime values (the head-race / KD_ELEMENTS /
PRE_NOTHING mis-guesses). Measure first, then change one thing, then measure again.


## 1 Dec (late): the SwitchGL migration begins — Step 0 built, the capture build on the card

The plan is `docs/SWITCHGL_MIGRATION.md` (the 2D as native textured quads through a
GL-on-deko3d wrapper; the 3D untouched; the compute-emulation the fallback), the running
record `docs/ai-tasks/SWITCHGL-progress.md`. The L2 failure ledger above is the reason for
this migration's shape — every step gates offline before any hardware session.

**What stands, all offline, host-compiled (no game data, no GPU):**
- `port/host/switch/gl2d/` — the wrapper skeleton: jak's dkgl model (ISC, design
  re-implemented as plain C, no jak code compiled; THIRD_PARTY_NOTICES.md updated) — a
  shadow state every entry point updates plus an optional Emitter vtable (no deko3d types
  in any gl2d header; the Step 5 backend implements the vtable over deko3d.h). Host-testable
  by construction: no emitter, only the shadow moves.
- `port/host/switch/gl2d/compose_host.c` — `compose.h` instantiated line-for-line as
  `compose2d.hlsl`'s PASS_EACH runs it (the per-engine area bindings incl. the VRAM bank
  offset, the HD maps' word offsets, the rows bits, read3d_once, the echo corner, the three
  output forms): **the current emulator on the host** — the reference every gate diffs
  against, and the thing Gate 0 itself must prove against a captured `out.bmp`.
- `tools/tests/frame_diff.c` — **the offline frame-diff harness**: loads a dump set, refuses
  a protocol-violating capture (hd_2d_once / hd_2d_bands on, with the reason), composes both
  engines, diffs RGB pixel-for-pixel with the deltas' places named. Selftest PASS; on the
  old dump format it names the missing `mem.bin` (verified against `dumps-1130-2313`).
- `tools/tests/band_exactness.c` re-run on the tree: 0 faults, 0 dots-edge (the offline gate
  of the L2 day still green).

**Why Gate 0 is not yet PASSED:** every existing dump (the repo's `dumps-*` and the card's
Dec-1 03:04 batch) predates the memories — the DS 2D VRAM areas and engine A's layer3d were
never written to the card, and no offline renderer can reproduce an `out.bmp` without them.
So the dump format gained what the harness reads: `dumpNNN-mem.bin` (the nine areas,
byte-exact as the GPU read them) and `dumpNNN-3d.bin`, plus a capture trigger — with the
bands off the old triggers (a banded frame, a >50 ms compose) never fire on a healthy
build, so `hd_2d_dump = capture` (value 2) takes one frame every ~900 composes.

**Deployed (the capture build):** NRO md5 `7445049123b030624f816f3e1dbba370`
(22,865,087 bytes), cmp-identical on the card, tls-check PASS, `compose2d.comp` unchanged
(no shader touched — the boot log's `compose2d.comp, N bytes` must read the same as the
last build's). Previous build kept as `khdays.nro.bak-pre-capture`, log rotated to
`prev33`. **The capture levers are ARMED** (`settings.ini.bak-before-capture` the restore
point, the ini's own comments say what to put back): `hd_2d_dump = capture`,
`hd_2d_once = off` (the harness refuses the dots passes' frame-history output),
`hd_2d_quads = off` (out.bmp the pure per-pixel compose). A grey patch at the screens'
bottom-right while capturing is the echo — expected. ~30 s a frame, the cap 64.

**The capture session (the user plays):** the day-10 save, a few minutes each in the field,
a menu and a dialog; then restore the three levers (`hd_2d_dump = off`, `hd_2d_quads = on`,
`hd_2d_once` back to on or removed) — the field's 2D is slower with quads off, so keep the
session short. After the card comes back:
```
cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function -I port \
   -I port/host/switch/gl2d -o /tmp/frame_diff tools/tests/frame_diff.c \
   port/host/switch/gl2d/compose_host.c port/host/switch/gl2d/gl2d_state.c
/tmp/frame_diff "<the dumps dir>"
```
Gate 0 passes when every frame reads **exact**; any delta is diagnosed (count, worst
channel delta, the first places), not just counted. **Nothing of the new renderer is on the
hardware** — the capture build's only behavioural change is inside `hd_2d_dump`'s own
writer, and the next hardware session (Step 5, behind `hd_2d_gl`) happens only after gates
0-4 pass offline. Step 1 (the BG text layer as a textured quad, gated on captured frames
heavy on text) starts from the harness + `compose_host` as the reference.

## 1 Dec (the capture session's verdict; Step 1 built and gated)

The 04:07 capture session ran my first capture build. The log: settings echo right
(`hd_2d_dump=capture`, `hd_2d_once=off`, `hd_2d_quads=off`, `compose2d.comp, 521216 bytes` —
the previous revert build's own shader, no shader touched since), 126 dump attempts, 97
files dropped ("the writer has four images yet"). **The >50 ms trigger rained a dump every
few composes** (quads+once off make the composes heavy — 83.9 ms the first), the 4-job
queue never drained, and every 3d.bin plus most mem/out files were lost: ONE complete set
(dump000) out of 29. The 03:04 diagnostic dumps sit under the SAME names in logs/ — the
new session's files are the 04:07+ mtimes; the repo copy is `dumps-1201-capture/`.

**Gate 0's verdict on dump000 (tools/tests/frame_diff.c): e1 EXACT — 442,368 pixels**,
the harness proven against the GPU's own out.bmp. e0 differs in 829 delta-1 pixels — the
missing 3d.bin (a faint translucent 3D layer; desc: bg0_is_3d, source3d 1). Two fixes went
in: **deko3d's unorm store rounds toward zero** (the echo corner's 0.5 stores 127, measured
— ch_unorm8 truncates now), and the capture writer: capture mode REPLACES the >50 ms
trigger, dumps only on an idle writer, DUMP_KEPT 12 (the build now on the card, md5
`229dcafd63a6789141c505d04175c78d`, previous kept as `khdays.nro.bak-capv1`; the levers
stay armed for the re-capture).

**Step 1 (the BG text layer as a textured quad) built and gated offline — PASS on
dump000.** `port/host/switch/gl2d/render2d.c` (each shown TEXT layer one full-screen quad:
the tilemap/tileset/palette/HD-map/left-out as RAW8 textures, scroll/flips/format/ext-slot/
mosaic/N as one 0x100 uniform page — render2d.h is the contract the .dksh will read),
`gl2d/eval_text.c` (the fragment's offline model, reading only what the draw bound; the HD
sampling is the shared compose.h kernel), `tools/tests/layer_diff.c` (the gate: every
output pixel of the N×N against the emulator's kd_layer, `khdays_gfx_compose_host_layer`).
**All seven shown text layers exact** — HD-replaced tiles, left-out cells, ext palettes,
4/8bpp, scroll wrap, both engines. The gate caught two bugs on its first day (the gate
zeroing KD_HD values — bit 31 is an int's sign; the evaluator returning the HD colour
before the left-out check) — both fixed, and LAYER_DIFF_MAP/LAYER_DIFF_TRACE stay as its
diagnostic hooks. The other 24 frames name HD tiles without an hd.bin — refused with the
reason; the re-capture brings one with every dump.

**Next:** one short capture session on the armed card (field, menu, dialog) closes Gate 0's
e0 half and gives both gates their full frame set; then the affine/bitmap layers (kd_affine's
own paths — a Step 1 half-step), then Step 2 (sprites). Build lines are in the two tools'
headers; nothing of the new renderer is on the hardware.

## 1 Dec (midday): the 11:57 session — cadence bug found and fixed; the affine half-step proven synthetic

The 11:57 session ran the writer-fixed build correctly (~900 composes, the composes heavy
at 47-61 ms as the capture levers cost, the staging up, the writer idle, nothing dropped)
and produced NO dumps: my 900-compose cadence is 3-4 minutes per dump at that slowed rate,
and the session ended at the first trigger point. Now 150 composes a dump (10-35 s at that
rate) -- deployed md5 `9d1a8ab1e229a33a24558229265a480e`, previous kept as
`khdays.nro.bak-capv2`, levers still armed. A few minutes each in field, menu and dialog
now yields the full set.

The affine/bitmap half-step of Step 1 is built and gated: `render2d.c`'s affine emitter
(program 2, contract in render2d.h), `eval_affine.c` (kd_affine's algebra from the bound
draw), and `layer_diff.c --selftest` -- synthetic frames through the whole gate path,
since an audit of all 29 captured descs shows every shown layer is TEXT (e0's b0 is the
3D; no affine/bitmap layer anywhere yet). **Four synthetic cases exact**: the transform
with outside dots, the extended form (shear, ext palette, flips), bitmap-256 with the
mosaic, the wrap. The text gate re-run on dump000: still 7/7 exact.

## 1 Dec (afternoon): the 12:05 capture judged — Gate 0 closed to a named residual; the stale out.bmp bug fixed

Three COMPLETE dump sets this time (cadence 150, nothing dropped; repo copy
`dumps-1201-capture2/`). Judged:

- **Gate 0, e0 (the frame with everything): 28 of 442,368 pixels differ, each by 1, all in
  the HD see-through float blend** (kd_mix_split's `a*t + b*(1-t) + 0.5` at exact ties,
  where the GPU's fused ops break the tie the other way). The rest bit-exact -- the 3D
  (3d.bin finally judged), the split form, the elements, the corner. With the FIRST
  capture's e1 (442,368 exact), Gate 0 stands proven; the residual class is documented,
  not chased (modelling DXC's fp scheduling buys nothing for the migration).
- **The e1 "reference" of this capture was a STALE PICTURE -- a real dump bug, found by the
  judging.** Nothing in e1's inputs could make its white dialog (BBG/BOBJ empty, no
  elements, red backdrop); the compose's `need` (onescreen's engines_read) had excluded
  engine B that frame, so its out image held an EARLIER frame's compose while the
  desc/mem dumped the current one. Not game-visible (a not-needed image is never shown),
  but the dump copied it as a reference. FIXED and deployed (md5
  `c9d97851db7038af898ffa5dbca83c0d`, previous `khdays.nro.bak-capv3`): out.bmp only for
  engines dispatched this frame; the harness says "skipped -- not composed this frame" for
  the rest. The desc/mem still dump both engines (the layer gates need no out.bmp).
- The harness: the missing-hd.bin refusal (dump001/002 name HD tiles; the session's single
  hd.bin went with dump000 -- refused now, not a segfault), and FRAME_DIFF_WRITE to see the
  host's own picture on a FAIL.
- **The layer gates: 12 more sweeps exact** (both engines' text layers across the three
  frames; engine A of 001/002 skipped honestly -- HD-naming without the hd.bin). Step 1's
  total: 19 real text layers exact over two captures + 4 synthetic affine cases.
- The levers are RESTORED for play (quads on, once default, dump off; log rotated prev34);
  the card runs the newest build either way.

Next: Step 2, the sprites as instanced quads -- the new captures are the first with real
sprite material (69-128 sprites, engine B's dialog glyphs). The OBJ areas and palettes are
already dumped; the sweep judges kd_sprites the way the layers were judged.

## 1 Dec (Step 2): the sprites as instanced quads — Gate 2 PASS on synthetic and real ground

Built offline, the Step 1 pattern: `render2d.c`'s `gl2d_render2d_sprites` (program 3, ONE
draw: a quad a sprite in OAM order, the per-sprite record in the vertex stream — the box,
the picture's size, the flags, the tile word, the affine matrix, the OAM index; the
left-out sprites kept out at emission; the plain flips as the corner uvs themselves, the
affine sprites' uvs their box place for the fragment's rotation), `eval_sprite.c` (the
fragment's offline model over the stream's own records: kd_sprites' box test, the
double-size affine with its rejected outside, kd_sprite_texel's 1D/2D/bitmap mappings,
the palette banks and the extended one, the HD kernel, the window sprites that mark and
never show, the priority rule with its OAM ties), `tools/tests/sprite_diff.c` (the gate:
all four words — colour/prio/mode/window — at every dot x place, against the emulator's
own `khdays_gfx_compose_host_sprites`).

**The selftest caught two bugs before it passed**: its synthetic HD buffer was 64 words
with the texels written at word 64 (out of bounds, both sides reading past — fixed to
512 words), and the emitter's 31 KB stream buffers were on the stack (fine on the host,
not on the Switch's window thread — made static). Eight synthetic cases PASS.

**The real frame: capture2 dump000 — e0 69 sprites + e1 21 sprites, BOTH EXACT**, every
dot x place x word. That also validates the port's rows optimization (the emulator walks
the desc's rows words; the evaluator walks every emitted quad — they agree). The first
capture's frames show no sprites (OBJ off), correctly skipped by the gate.

The plan after Step 2: Steps 0-2 DONE offline (Gate 0 proven + the residual named; text
layers 19 real sweeps exact; affine 4 synthetic cases; sprites synthetic + real). Step 3
NEXT: the elements as quads (kd_element_layer/kd_element_sprites over the KE_ records —
capture1 dump000 e0 has 11 elements with its session's hd.bin). Step 4: the DS effects as
render state (the stack assembly). Step 5: the lever `hd_2d_gl` on hardware, only after
gates 0-4.

## 1 Dec (Step 3): the elements as quads — Gate 3 PASS on synthetic and the real field-HUD frame

Built offline, the established pattern: `render2d.c`'s `gl2d_render2d_elements` (program 4,
ONE draw, a quad an element in desc order — the topmost of a slot first; the record in the
vertex stream; the corner uv the image-texel place, so the interpolated uv is the
compose's own; the uniform page: scale, the flags word, the four layers' kind words for the
KET_EXTENDED ext-palette read; zero-size places kept out at emission), `eval_element.c`
(the fold's offline model over the stream's records: kd_element_texel's box and mapping,
kd_element_layer's through-weighted accumulation with its under/see-through tails,
kd_element_sprites' slot rule with the half-alpha and semi mode), `tools/tests/
element_diff.c` (the gate: the BASE both sides fold over is the emulator's own layer/sprite
answer, so the diff isolates the fold alone, the 3D layer's slot included; frames with more
elements than the stream's 128 refused; frames without the session's hd.bin refused).

**The selftest caught the sign trap a second time before it trusted anything** (the
sprite gate's first draft had it too): the fold's answer carries KD_HD — bit 31 — so a
bare int return made every HD answer look like a refusal. The export now returns the
colour through an out parameter. Six synthetic folds PASS (the direct accumulation, the
indexed cover, the extended form, the tails, the sprites' half-alpha + semi, the picture
early-out, the slot filter).

**The real frame: capture1 dump000 — e0 11 elements, e1 14 elements, EVERY FOLD EXACT**,
every shown layer's fold and the sprites' slot, all dots x places. This is the field's
HUD, the frame the plan named for Gate 3. The other dumps are honestly refused (no
hd.bin: the elements' images are in it).

The plan: Steps 0-3 DONE offline (Gate 0 + the named residual; text 19 real sweeps;
affine 4 synthetic; sprites synthetic + real; elements synthetic + the real HUD frame).
Step 4 NEXT: the DS effects as render state — the stack assembly (windows, brightness,
BLDCNT, mosaic, the split form) drawn over the proven per-layer gates, gated whole-frame
against the emulator. Step 5: `hd_2d_gl` on hardware, only after gates 0-4.

## 1 Dec (Step 4): the whole-frame stack gated — Gates 0-4 ALL PASS OFFLINE; Step 5 unlocked

Built offline: `render2d.c`'s stack pass (program 5: the desc's effect words, the 3D image,
the VRAM bank bound; the frame emission now draws the layers by kind, the sprites, the
elements, then the stack), `eval_stack.c` (the whole-pixel model: compose.h's own
kd_mask/kd_top/kd_through/kd_compose/kd_split and the brightness tail, instantiated over
the EMITTED words + the read-once 3D, with the per-thing samples from the PROVEN models of
Steps 1-3 — never the emulator's walks), `tools/tests/stack_diff.c` (the gate: per frame
it renders each draw, snapshots the bindings as they are made, and sweeps every dot x
place against `khdays_gfx_compose_host_pixel`, the emulator's whole kd_pixel).

**The verdicts: both synthetic effect frames EXACT** (frame A: windows + BLDCNT blend +
the semi sprite + the element fold + master brightness; frame B: the split form with the
3D's alpha over a second target, a window, F x 254). **The real frames: capture2 dump000
e0 + e1 EXACT — the whole pixel** — e0 the heaviest compose the game makes (3 HD-text
layers + 69 sprites + the 3D + the split form + windows, 442,368 places). capture1
dump000 e1 EXACT; its e0 honestly refused (no 3d.bin in that session). The raw kd_pixel
being EXACT on capture2's e0 also confines the frame gate's 28-px residual wholly to the
host-vs-GPU float store — the algebra the GL path must reproduce is clean.

The review pass caught two real bugs before trusting anything: the display-2/3 tails
bypassed the master brightness (kd_pixel falls through to it), and the sprite snapshot's
check read desc[80] (the first sprite's X) instead of the draw's count — stale bindings on
an OBJ-on frame with nothing shown. Both fixed; all six gates re-run green.

**The migration's standing: Steps 0-4 DONE, every offline gate green.** The plan's entry
criterion for the FIRST hardware session is met. Step 5, when the user is ready: the
deko3d emitter over the gl2d contracts (every symbol verified against deko3d.h 0.5.0),
the .dksh ports of the five programs, the `hd_2d_gl` lever (default OFF, the compute path
the fallback), then the on-hardware gate: the picture pixel-right everywhere and the
heavy-field 2D cost toward the <=10 ms budget. The card is in play state; nothing of the
new renderer is on it.

## 1 Dec (Step 5 audit, before any emitter): the written gl2d GLSL is NOT the gated model

Step 5 had started (10 `port/switch/shaders/gl2d_*.glsl`, two in CMake, gen-dksh.py's
`#include`; no deko3d emitter, no `hd_2d_gl` lever). An audit before wiring found that the stages
composite with a **premultiplied alpha-over blend into K/W targets + a store pass**. That is a
new composition model nobody has gated. Gates 1-4 prove `eval_*.c`, which are **per-pixel
evaluators over the draw's data** (encodings + compose.h algebra). They do not prove a
raster+blend mapping. Concrete divergences: BLDCNT's second target is the next *selected*
layer, not the framebuffer below; windows gate per-layer; colours are `c/31`, not `kd_fine`
(and deko3d's unorm store truncates); `gl2d_store.comp` divides by 255 (uam's idiv estimate).
**Do not wire these shaders as they are.**

The faithful design (proposed, not started): text/affine layers and the element folds stay
compose.h's own per-pixel code in a `gl2d_stack.hlsl` (glslangValidator HLSL -> SPIR-V ->
spirv-cross -> uam, all installed on the Mac); only the **sprites** become raster quads, with
the selection rule (lowest prio, ties to the first in OAM) as a depth test
(depth = prio + oam/128, LESS, transparent texels discard; mode-2 window sprites in their own
draw into a window target). The stack pass reads the sprite targets instead of running
kd_sprites. Gate 4b first: a software-raster replay of exactly that draw/depth state, diffed
against kd_pixel on capture1/capture2. Only then the deko3d emitter and the lever.
**Correction (same day):** the 27 Nov split (no elements -6.8, no sprites -1.3, no HD tiles 0)
predates fix 4, which already took the elements (field 2D 17.5 -> 10.87). Menus stay 18.8-21.9
(text layers, per pixel). The 1 Dec probe was confounded (the span/L1 builds; its no-HD/no-sprite
turns lost). So no trustworthy split of the CURRENT build exists. Armed on the card (build
c9d97851, ini backup `settings.ini.bak-before-probe-1201`): `hd_2d_probe = ab`, one session,
~3 min standing still in the heavy field + ~3 min in a menu (each turn is 300 composes; the
ablation turns may draw garbage art -- cosmetic). Read `gpu2d: hd_2d_probe: those <kind>` with
the `gpu2d: ... at Nx` line just before it. Then probe back to off. That split picks Step 5's target.

**Idea parked for after Step 6 (to-do item 14, the clip volumes):** the "new idea" item 14 asks
for is not the wrapper's API (native3d already calls deko3d; gl2d has no depth/stencil) but its
*offline gate*: write the clip-volume stencil passes against an extended gl2d (depth + stencil in
the shadow) with a software emitter, and diff them offline against raster3d.comp's own answer on
captured dialog frames, before any hardware build. The three failed builds (29 Nov) were judged
by eye only.

## 1 Dec 16:30 — the 2D split measured (probe run 2), and the lever it points at

**Probe run 2** (`logs/present-1201-probe2.log` on the card; build c9d97851, hd_scale 3, scene 2 throughout,
elements 11.0 / 14.0 per frame in every turn — comparable). GPU 2D ms each at 3x, two full cycles:

| turn | cycle 1 | cycle 2 | vs real |
|---|---|---|---|
| real | 68.49 | 68.93 | — |
| no elements | 46.12 | 45.91 | −22.6 |
| no HD tiles | 30.84 | (30.57 earlier) | **−37.9** |
| no sprites | 69.38 | 68.61 | ~0 |

Dots pass 3.5–5.5 of those. (The first turn, 28.42 "real", is boot/title with 3.5/4.4 elements: not comparable.)
So the **HD tiles' sampling is the 2D's biggest cost (~55%)**, elements next, sprites nothing. The probe is
back to `off` on the card (`settings.ini.bak-before-probe-1201` kept).

**hd_2d_bilinear does not help this pack at 3x.** compose.h's kd_hd_colour only takes the Catmull-Rom (and so
the bilinear) branch when the art is *smaller* than the output (texels < 1); the dumps' colour art is 8x, which
at 3x halves to the 4x copy and area-averages ~2x2 texels. The lever was also never wired (compose2d.hlsl
never defined KD_HD_BILINEAR; the "zero code" in fix-fps-and-lag.md 2c was wrong). Now wired as `part` bit 30
(compose2d.hlsl, compose2d_deko3d.c, compose_host.c's runtime test), off by default; Gate 0 identical on/off
on both captures (the pre-existing 28 / 829 one-level e0 deltas, e1 exact). Useful only for art below hd_scale.

**New lever `hd_2d_texcache` (default off):** the 2D's HD texels read through the texture cache, as
`hd_texcache` does for the 3D. compose2d.hlsl reads `hd` through one `HD_WORD` macro; `compose2d_tex.hlsl`
(Switch only: SDL GPU has no texel buffers, as native3d_tex) swaps it for `Buffer<uint> hd_texels` (t7 ->
GLSL texture binding 7). compose2d_deko3d.c loads compose2d_tex only when the setting is on, describes the
whole HD block as an R32_Uint buffer texture at descriptor 6 (sampler at AT_SAMPLERS 0x700) whenever
`khdays_hd_nx_changes()` moves, and binds texture 7 per dispatch; a block over 2^27 words falls back to the
plain shader. Same values bit for bit (texelFetch of a uint), so no picture risk; the question is only speed.
- Plain compose2d SPIR-V proven byte-identical before/after the HD_WORD refactor; the toolchain (dxc shim +
  build_shaders.py with Python >= 3.10: the system python3 crashes on `newline=`) reproduced HEAD's
  compose2d_cs.h byte for byte first.
- compose.h's L1 "pre3d" refactor (the broken L1 of the ledger above) was in the uncommitted compose.h; it is
  now parked whole in `docs/ai-tasks/parked/l1-pre3d-compose-h.patch` and compose.h is HEAD + the bilinear
  hunk only, so the regenerated shader carries no L1 code.
- Build f8224876 (tls-check PASS): compose2d.comp.dksh 537088 B (+3% for the bilinear branch; note the old
  "bigger shader faulted at the title" lesson), compose2d_tex 514816 B.

**Deployed 16:31 as khdays.nro (f8224876)**; the old one is `khdays.nro.bak-c9d97851`. ini `hd_2d_texcache = on`.
User rule: always deploy by REPLACING khdays.nro (backup first), never as a side NRO. Test: stand in the same scene-2 spot, compare `gpu2d: the GPU's own time ... at Nx` against
68.5–68.9 above. Then flip the ini to off for the A/B in the same build. If it boots badly: launch khdays.nro.

Next, without hardware: the elements' −22.6 (already quads where nothing composes over them; the rest walk
per pixel) and, if texcache does not take the HD cost, Step 5's faithful design with the HD tiles sampled by
real textures (hardware filtering, a mip chain) — the measurement now says that is where the 2D's time is.

## 1 Dec evening — HD 2D levers: hd_2d_fast + ab mode (build d3f8352d, deployed)
- Offline profile (both captures): every HD call takes kd_hd_colour's area path on the 4x mip copy,
  ~4.3 scattered texel reads per call (2x2 window at fixed phases); cubic/bilinear/indexed/bitmap unused.
- `hd_2d_fast` (part bit 31, `KD_HD_FAST` in compose.h): unrolled 2x2 tap when the window fits,
  same expressions and order -> bit-exact on the host: 0 mismatches in 1.29M calls; covers 84%/61% of calls.
  Shader sizes: compose2d 579072 B, compose2d_tex 553216 B.
- texcache run (f8224876): boots clean, buffer texture on; only one 2D timing (boot turn) 26.58 vs 29.30 ms.
- `ab` for both (`hd_2d_texcache`, `hd_2d_fast`): every 300 composes the combo changes
  (fast = turn&1, texcache = turn>>1&1). Read `gpu2d: the GPU's own time ... at Nx` followed by
  `gpu2d: hd_2d ab: those with hd_2d_fast X, hd_2d_texcache Y`. Needs >= 5 min of play (same field spot).
- Card: khdays.nro = d3f8352d (backup khdays.nro.bak-f8224876); ini texcache = ab, fast = ab.
- Next if not enough: an HD copy resolved at the output scale (1 read per pixel), or real textures (Step 5).

## 1 Dec 17:00 — ab run result (log `logs/present-1201-1651-ab.log` on the card)
- Clean, ~100 s, all four combos timed (2D GPU ms at 3x / elements A+B per frame):
  off/off 30.44/6.8 and 62.51/18.7; fast 79.30/22.6 and 18.88/3.6; texcache 91.99/28.5; both 93.01/28.2.
- Fit: 2D ≈ 8 + 3 ms per element at 3x; every combo within ±5% of it -> **neither lever matters**
  (the HD sampling is not ALU- or cache-path-bound; the 3x pixel count is the cost).
- Also: raster3d compute spikes 34–71 ms in some turns (talk/cutscene), a separate target.
- Card set: `hd_2d_scale = 2` (2D at 2x; 27 Nov field at 2x = 10.9 ms, 30 fps), `hd_2d_fast = on`,
  `hd_2d_texcache = on`. Backup `settings.ini.bak-1201-1651`. Revert to 3x: `hd_2d_scale = 0`.
- Next code targets: the per-element cost at 3x (element walk per layer per pixel), raster3d's spikes.

## 1 Dec 17:10 — D-pad fix deployed; panel-menu icons missing (open)
- D-pad moved Roxas AND stepped the command menu in the field: `input.c` `field` needed
  command_input_frame == pad_samples exactly; on the Switch the pad is sampled more than once between
  command-menu updates, so it flickered. Now `pad_samples - command_input_frame <= 2` (lock_field's own idea).
  Build 810b93f6 on the card (backup khdays.nro.bak-d3f8352d). Shared runtime file (PC too).
- User: magic/abilities placed in the panel/deck menu squares do not show. Log 16:56 (2x, levers on):
  no errors, HD block not full (256 MB), but 1068 HD-block changes (texcache re-described each time).
  Card now: hd_2d_texcache = off, hd_2d_fast = off (no gain anyway), hd_2d_scale = 2. Next run: does
  the panel menu show the icons? If not, compare hd_2d_scale = 0, then gpu2d = off, one at a time.
- 1 Dec 17:15: staged mods "Days - Menu Overhaul" (0.1.4 data; its engine code is already in our tree, enabled by days-mods/menu-overhaul.txt; the .exe is Windows-only, not used) and "HD DAY SCENE" (graphics/UI/cal) on the card; AppleDouble ._ files removed. Local copies in data/mods (gitignored).

## 1 Dec 17:20 — 2x result, the overhaul on the Switch, the panel grid
- 2x run (logs/present-1201-1656-2x.log): 2D 27–43 ms in the field (3x was 60–93), menus 10–24; with
  3D + picture still over 33 ms in busy scenes -> not 30 fps yet.
- Menu Overhaul loads (title layouts used), but its screens (`port/host/screens/overhaul_*`, camp_screen,
  save/shop/pause screens) are NOT in port/switch/CMakeLists.txt: the PC draws them, the Switch shows the
  DS's own camp. Porting them is its own task.
- Panel grid empty though panels are placed (photo IMG_0722, DS camp screen). Unknown cause; next
  one-variable test: `gpu2d = off` (CPU compose) — if the panels show, the GPU compose drops them.
- BCn: the compose reads HD texels from a storage buffer in a compute shader (no sampler), and the
  texcache A/B showed memory reads are not the limit -> BCn gives no FPS now; revisit with Step 5's real textures.

## 1 Dec 17:30 — what is left, judged without hardware
- Panel grid empty (DS camp screen): no mod replaces the panel menu's 2D (checked every mod's graphics/);
  camp.c hides nothing; the overhaul's screens are PC-only (not in port/switch/CMakeLists.txt). Prime suspect:
  compose2d_deko3d.c's `engine_same` reuse (an engine image kept while the grid changed). Proof needs one
  run with `gpu2d = off`; the fix then goes in engine_same / the version tracking.
- Step 5 as designed (only the sprites as raster quads) cannot buy FPS: the probe split says sprites ~0 ms;
  the cost is HD tiles (−37.9 at 3x) and elements (−22.6). And the fast/texcache A/B cut instructions and
  memory path with no gain, so the limit is likely the 579 KB shader's occupancy/divergence, not taps.
  Next real lever to measure: split compose2d into smaller specialised shaders (no-HD-tile / no-element
  variants picked per frame), measured with the ab mechanism.

## 1 Dec 17:45 — panel grid traced to the 3D; menu-sized 3D lists skip the speed levers (NRO 1023c5ba, deployed)
- The camp's Panels grid (and its headers, cursor) is **3D**: `Ov025_DrawGridMenu` -> `Ov025_DrawMenuQuad`,
  textured quads through the geometry FIFO on the main engine's BG0 -- not 2D sprites, so compose2d's reuse
  is cleared. No mod replaces UI/pnl (the icons come from `UI/pnl/3d_en.pak.z`), so they are plain DS textures,
  alpha 31, A3I5/A5I3-type: exactly the two-pass polygons `hd_3d_once`/`hd_3d_early` change, drawn by the
  `hd_3d_slim_ds`/`ds_decode`/`ds_lean`/`ds_cache` path -- all Switch-only, all "visual check pending" (item 5).
- Fix (not proven on hardware): `KHDAYS_NX_LEVER_POLYS = 64` (native3d_deko3d.h; the same 64 as onescreen's
  HD_2D_POLYS). A 3D list that small (a menu's) has cutout/slim/slim_ds/early/ds_decode/3d_cache/once off,
  so the proven path draws it; the field (hundreds of polys) keeps every lever. Log once:
  `gpu3d: a menu's 3D (N polys, ...): the hd_3d speed levers off for it`.
- If the grid is STILL empty with that line in the log: the levers are cleared too; next suspects are native3d
  itself (`native3d = off` one run) and the one-screen 3D placement (`placed_list`, a_upper).
- Card: `khdays.nro` = 1023c5ba, backup `khdays.nro.bak-810b93f6`; the 17:09 log is `logs/present-1201-1709-panels.log`.

## 1 Dec 17:50 — SwitchGL Gate 4b: PASS (offline)
- `eval_sprite.c`: the fragment factored (`es_quad`); `gl2d_eval_sprite_raster` replays the raster's draw state:
  one quad a sprite in OAM order, clear texels discarded, D24 depth cleared 1.0, LESS,
  depth = `gl2d_sprite_depth(prio, oam)` = (prio x 128 + oam) / 512, mode-2 sprites into a window target.
- `sprite_diff` judges it beside Gate 2 at every place: selftest PASS; capture2 dump000 e0 (69 sprites) and
  e1 (21) **raster exact, 0 unshown colours** (the one case LESS cannot take: a nonzero colour without
  KD_OPAQUE/KD_HD, which the walk lets any later sprite replace; none exist). Gate 4 (stack_diff) still exact.
- Next in the plan: the deko3d emitter for the sprite draw (colour+prio/mode target, D24 depth, window target)
  and `gl2d_stack.hlsl` reading those targets instead of kd_sprites, behind `hd_2d_gl` (default off).
  Caveat kept: the probe split puts sprites at ~0 ms, so this path is about the migration, not FPS.

## 1 Dec 19:10 — HANDOVER (next agent starts here)
**Panel grid still empty on 1023c5ba (user-tested 19:03; log `logs/present-1201-1903-panels2.log` on the card).**
The right NRO ran (md5 1023c5ba on the card; `gpu3d: a menu's 3D (2 polys...)` printed), so the
Switch-only hd_3d speed levers are NOT the cause. Keep the small-list rule anyway (harmless) or revert it —
your call; it is uncommitted in native3d_deko3d.h/.c and raster3d_deko3d.c.
What is known:
- The grid icons/headers/cursor are 3D quads (`Ov025_DrawGridMenu` -> `Ov025_DrawMenuQuad`, geometry FIFO,
  main engine BG0, DS textures from `UI/pnl/3d_en.pak.z`, no mod replaces them).
- Some frames log `native3d: disp3dcnt 3019, targets written 0` (the native pass wrote no target) — check
  whether those are the Panels frames (add the poly count + camp screen to that log line).
- Not the 2D compose reuse (the grid is not 2D). Not the D-pad/input change.
Next, in order (each one variable, one short run, Panels page opened):
1. `native3d = off` (raster3d.comp draws all the 3D). Icons back -> native3d's handling of these quads.
2. `gpu3d = off` (CPU 3D). Icons back -> the Switch GPU 3D path or its one-screen placement
   (`placed_list`, `a_upper`, `x3d_at`). Still missing -> the shared side: capture/list (display.c,
   g3d) — reproduce on the PC build before touching Switch code.
3. Offline alternative: capture a Panels frame with `hd_2d_dump = capture` and replay it.
**D-pad fix (input.c `field` tolerance):** user has not confirmed it works; ask.
**Uncommitted pile:** large (levers, gl2d, input.c, docs). Nothing committed; ask the user before committing.

### SwitchGL migration — steps left
Done offline: Gates 0-4 and 4b (sprites' selection as a D24 LESS depth test, exact on capture2).
1. deko3d sprite draw: the OAM-order quads into a colour(+prio/mode) target, D24 depth, window target
   (gl2d_sprites.vert/frag.glsl exist but follow the UNGATED premultiplied-blend model — rewrite to the 4b state).
2. `gl2d_stack.hlsl`: compose.h's own per-pixel stack (text/affine layers, element folds, effects) reading the
   sprite targets instead of kd_sprites; HLSL -> SPIR-V -> spirv-cross -> uam (gen-switch-compute.py pattern).
3. The deko3d emitter/submit wiring + coverage check + lever `hd_2d_gl` (default OFF; compute fallback for
   every unproven frame).
4. First hardware session: picture gate (GL path vs compute, frame dumps diffed offline).
5. Step 6: flip `hd_2d_gl` default on.
Parked after Step 6: clip-volume stencil passes with an offline gate (to-do item 14).
Honest caveat: the probe split put sprites at ~0 ms of the 2D; the 2D's cost is HD tiles + elements in the
one big compose shader, so SwitchGL as planned is a migration, not the 30 FPS lever. The FPS lever to measure
next: compose2d split into specialised smaller shaders (no-HD-tile / no-element variants per frame), via ab mode.

## 1 Dec — camp screen + poly count on the native3d log line (NRO 6d8de51a, built, NOT deployed)
`native3d_deko3d.c`'s `native3d: disp3dcnt ... targets written 0` line now also prints `%d of %d polys` (drawn
natively of the list) and `camp screen %d` (`khdays_camp_screen`: 0 the menu, 2 Panels, 4 Save, -1 between two,
-2 no camp), to see whether those frames are the Panels page's. Build tls-check PASS; incremental, only that file
recompiled. NRO md5 6d8de51a80d5664c3eff00f1c83cd5d1. The SD card was not mounted: deploy with the usual backup
steps when it is, then one short run opening the Panels page. Next after that log: the `native3d = off` /
`gpu3d = off` runs, one setting each (see the HANDOVER above).

## 1 Dec — the real FPS lever built: compose2d split into specialised smaller shaders (NRO 91f7e3f0, NOT deployed)
**`hd_2d_split` (ini, default off; `ab` alternates every 300 frames, fast_on's lever_turn pattern):** an engine whose
frame has no element records (`desc2d[KD_ELEMENTS] == 0`, so no bands/quads either) is composed by a smaller shader,
identical on such frames by construction:
- `compose2d_noel.hlsl` (compose.h's new `KD_NO_ELEMENTS` guards compile the element walk out; HD tiles kept) —
  dksh 524,544 B vs the full 730,368; `compose2d_noel_tex.hlsl` the same through hd_2d_texcache.
- `compose2d_plain.hlsl` (that AND compose2d.hlsl's new `COMPOSE2D_NO_HD`: the HD reads compiled out; only chosen when
  the engine's own areas have no HD map entry — an element's image is a replacement, so element-free is required) —
  dksh 311,552 B, 57% smaller.
Pick in the submit loop per engine (`hd_any` from `nx.hd_used`, `p->desc2d[e][KD_ELEMENTS]`); probe and capture runs
keep the one big compose. Proof the guards change nothing for the existing shaders: `build_shaders.py` +
`gen-switch-compute.py` regenerate `compose2d.comp.glsl` and `compose2d_tex.comp.glsl` **byte-identical** (the churned
`compose2d_cs.h` was reverted to the committed one); `band_exactness` passes (0 faults) — but its build was broken
in the tree by the earlier uncommitted `KD_HD_FAST` compose.h use (missing `#define KD_HD_FAST 0`, now added).
`build_shaders.py` also learned include-only variants (an entry-less thin file defaults to the included cs_main).
Chain: build_shaders.py compose2d_noel compose2d_noel_tex compose2d_plain -> gen-switch-compute.py (SHADERS list,
CMake's KHDAYS_GPU_SHADERS) -> build-switch.sh, tls-check PASS. Files: compose.h, compose2d.hlsl, the three
port/shaders/*.hlsl + their *_cs.h and port/switch/shaders/*.comp.glsl, compose2d_deko3d.c, switch_sys.h,
profile_switch.c, CMakeLists. NRO md5 91f7e3f05423716c1255298c27831c2d (also carries the camp-screen log line).
**Next:** deploy when the SD card is mounted, then `hd_2d_split = ab`, ~3 min standing in the heavy field + ~3 min in
a menu (the card's ini: HD PACK on — elements everywhere the mod's text is, so watch which scenes log
`compose2d_noel/plain (said once)` and whether their `gpu2d` timings drop; without the HD PACK the plain variant
should take most frames).

## 1 Dec 20:15 — D-pad ROOT CAUSE found and fixed; camp log line fires on the camp's own frames (NRO 8f340e93, deployed)
- **D-pad still moved Roxas** (user-tested 91f7e3f0): NOT the input.c field tolerance -- `khdays_host_input_take`
  (window_switch.c) overwrote the snapshot's `ds_buttons_field` with the FULL `ds_buttons`, D-pad included, so the
  field word `pad_state` had built without the D-pad never reached the runtime: while `field` was true the game
  still got the D-pad. (The 17:10 tolerance fix was fine; its "not confirmed" was this, all along.) Fixed the PC's
  own way: a second press-edges set for the field word (`edges_field`, noted in poll_input, taken in
  khdays_host_input_take) -- the D-pad now only ever steps the command menu in field control.
- **The camp-screen log line never fired in the camp** (the 19:51 session: 10 lines, all `camp screen -2`): it is
  change-gated on disp3dcnt, and the camp reuses the field's 3019. A camp-screen change now fires it too
  (`said_camp`, cap raised to 40).
- Build tls-check PASS; deployed as khdays.nro md5 **8f340e939d6b9aa084f398d57f6c0bcf** (backup
  khdays.nro.bak-91f7e3f0), `._*` cleaned, synced, ejected.
- **Test next:** (1) the D-pad in the field -- commands only, Roxas unmoved; (2) open the camp's Panels page ~10 s:
  the log now names the Panels frames (camp screen 2) and their polys -- send `logs/` and the `targets written 0`
  question is answered; (3) then the `hd_2d_split = ab` run (the FPS lever, above).




## 2 Dec 00:10 — hd_2d_gl startup freeze: fix deployed (NRO md5 2b62eff2), untested
- Ladder result (old build): the clear quad alone passed; any stage that ran the stack dispatch hung.
- Cause: the stack bound gl2d's own 8-image descriptor set on compose2d's command buffer and never
  restored it. compose2d's per-pixel passes then used handles (`1+e`, `3+e`, `5`, `HD_TEXELS`) beyond that set.
  Fix: compose2d rebinds its image and sampler sets after the gl2d block.
- Also fixed: both engines record before the submit, so engine B overwrote engine A's descriptor slot 0,
  uniforms and vertices. Each engine now has its own half (`SCRATCH_ROOM`, `SET_BYTES`), and a barrier sits before the shared targets' clear.
- Note: `hd_2d_gl = diag` (8) logs as `on` in the settings line; the parser is fine.
- SD: `hd_2d_gl = on`. If it still freezes, set `hd_2d_gl = off`. Backup: `khdays.nro.bak-66246ebd`.
- 00:20 follow-up: 2b62eff2 no longer hung but hit `GPU method error (irq 0x10) [b1c0:54a]` (illegal method).
  Root cause: gl2d passed `DkStageFlag_*` masks (1/16/32) to `dkCmdBufBindUniformBuffers/StorageBuffers/Images`,
  which take a `DkStage` index (0/4/5). C allows the enum mix silently. Fixed to `DkStage_*`; deployed (test pending).
- 00:25: fd6db104 ran with no faults, but no text showed (the DS text is drawn as elements).
  Fixed in the gl2d elements draw: (1) it inherited the sprites' window-pass colour mask (target 0 off),
  so it now binds `write_all`; (2) its vertex buffer pointed at `el_at - indices->bytes`, now `el_at - verts->bytes`. Deployed, test pending.

### 2 Dec 00:40 – blue screen in the camp menu (hd_2d_gl)
- Cause (likely): `replay()` put layer draws into `view[1 + layer_draws]` (draw order), but the stack reads `layer_tex[b]` per BG. A hidden or 3D BG emits no draw, so later BGs landed in the wrong target and the stack saw empty layers (backdrop blue).
- Fix: `gl2d_ctx.layer` is set by the text/affine emitters, stored in `Gl2dDraw.layer` by `hook_draw`, and the replay renders into `view[1 + layer]`. Deployed 3c200fac; awaiting a hardware test.

### 2 Dec 17:40 – NPC dialogue text missing (hd_2d_gl): fold atlas not fully cleared
- 17:31 run on 3c200fac: no crash, but talk text invisible. (The 00:25 run's silent death at 106 s had no report/fault line; `stall:` "0 MB free" is a broken `svcGetSystemInfo` call in win32_shim.c, not real.)
- Cause (likely): `clear_targets()` set no scissor; deko3d scissor is GPU state that persists, so the clear inherited the last element draw's 192-row block and left the atlas's other blocks stale. `over_cover` (InvDstAlpha) then adds nothing where old coverage is full -> new text never shows.
- Fix: the clear sets a full-atlas scissor (W*s x 8*H*s). Deployed NRO md5 0253e5df (backup khdays.nro.bak-3c200fac); test pending. If text is still missing: `hd_2d_gl = 7` (elements only) to bisect, or `hd_2d_gl = off`.
- 17:55: scissor fix NOT enough (user-tested 0253e5df). Real cause: with hd_2d_quads on, write_desc moves quad-safe elements (dialogue text) out of the desc into the quad list; gl2d only sees the kept ones, and the quad pass skipped gl_done engines -> nobody drew them. Fix: the quads' fix + draw passes now run for gl2d engines too (over nx.out[e]). Deployed NRO md5 12aa4ea9 (backup khdays.nro.bak-0253e5df); test pending.
- 18:14 test (12aa4ea9, screenshot emuMMC Album 2026120218141500): talk TEXT now shows (via the quad pass), but the talk WINDOW behind it is missing -> gl2d's own element fold (atlas, kept elements) still draws nothing on hardware. Fix (stopgap, matches gl2d_stack.hlsl's header): khdays_gl2d_can refuses an engine whose uploaded desc still has kept elements (desc[KD_ELEMENTS] after write_desc) -> compute path. Deployed 7ebb6bf1 (backup khdays.nro.bak-12aa4ea9). If the window is still missing it is a BG layer, not an element: bisect with hd_2d_gl = 5 (layers only). Open item: debug the fold atlas raster (blend order of over_premult with topmost-first is also suspect).
- 19:54 test (7ebb6bf1): command menu panel now shows (it was a kept element -> compute fallback worked). Talk WINDOW still missing although gl2d still composes some engines with 0 kept elements -> the window is not an element: sprites or a BG layer drawn by gl2d (its sprite shaders are the ungated model, per the Step 5 audit). Card ini set hd_2d_gl = off (backup settings.ini.bak-*) to confirm: window back => gl2d's sprites/layers; then bisect with hd_2d_gl = 5 / 6.

### 2 Dec 20:23–20:45 — the off-test verdict: the box IS gl2d's; the 5/6/7 bisect modes were no-ops (fixed, NRO 029d60d5)
- The user's `hd_2d_gl = off` run (echo `hd_2d_gl=off`, present.log line 2362; screenshot Album
  2026120220231300): **the Saïx dialogue BOX is back** behind the text — the A/B against
  2026120219543300 (on: the text floats with no frame) is direct. So the box is drawn by gl2d's
  sprite or BG-layer pass (the elements are already refused in can(), the quad pass draws the
  text), and the compute path is fully healthy.
- Before arming the bisect, the modes were audited and found BROKEN: `replay()`'s draws guard
  excluded 5/6/7 AND the stack condition listed only 0/1/4/10-13 — so `hd_2d_gl = 5/6/7` drew
  NOTHING and never ran the stack: the taken engines' out image would sit stale, a meaningless
  test. `ab` (2) also missed the stack: its raster turns stale AND its gpu2d timings short — the
  "unmeasured speed gain" the risk list wants would have measured wrong. The inner per-program
  checks (the 486/511/554 `debug` tests) already picked the parts correctly; only the two guards
  contradicted them.
- Fix (gl2d_switch.c `replay()`): the draws run for every mode but 4/9/10-13 (5/6/7 draw their own
  part, 3 everything); the stack runs for every mode but 3 (draws alone) and 9 (clears alone); a
  said-once log names the part mode (`gpu2d: hd_2d_gl = 6: the sprites' draws alone of the frame,
  then the stack (the box's bisect)`) — needed because numeric modes echo as plain `on`.
- Deployed NRO md5 029d60d5fe1134770929d54d079eabec (backup khdays.nro.bak-7ebb6bf1),
  cmp-identical, `._*` cleaned, synced, ejected. Ini `hd_2d_gl = 6` (sprites only). The off-test's
  log is preserved as `logs/present-1202-2023-offtest.log` (and present.log.prev28 — see the
  rotation mistake note in the Loop section above).
- **Next run (talk to Saïx, hd_2d_gl = 6)**: the box SHOWS -> the sprite pass draws it fine, the
  culprit is the LAYER draws or their stack read (then set 5 to confirm the layers alone miss it);
  the box MISSING -> it is a BG layer, or the sprite draw itself is broken — set `hd_2d_gl = 5`:
  box shows -> the sprite pass clobbers it in the full path; still missing -> each part broken
  alone. The command panel must keep showing either way (kept elements -> compute). Expect the
  part-mode line once in the log; `hd_2d_gl=on` in the echo is normal for 5/6/7.

### 2 Dec 20:45–21:10 — the parser had rejected "6" (fixed); the 20:46 crash pair IS the recurring death, now with reports; the perf verdict
- **The bisect did not run**: the 20:45 session's log says `settings: hd_2d_gl: "6" should be on or
  off; the default is kept` — read_switch only takes on/off/1/0, so the session was plain off.
  Fixed (profile_switch.c): the hd_2d_gl branch passes numeric 3–13 straight through (ab=2, diag=8
  unchanged); anything else stays read_switch's honest on/off.
- **The session died at 20:46 — TWO crash reports (01796244391/01796244396), and they are the
  recurring death's first captured evidence.** Identical signature to the Dec 1 18:59 report AND
  the Nov 30 02:05 one: User Break, `svcBreak(0, <a stack word>, 4)`, X3=0x202, every other
  register zeroed, PC/LR inside the small "hbl" module (hbl+0x4040 in three of them; Dec 1 a
  different hbl build, ED0945C3, at +0x3810 — two loader binaries, one signature, so the
  terminate path is a runtime routine both link). The word at the break address holds 8 in both.
  It is NOT the game's code: port/host/switch has no svcBreak/abort/assert anywhere (grepped), and
  the 24 MB khdays module never appears in these reports — the Nov 29 crash DID name
  `khdays + 0xca79a0`, so real in-game faults are listed. With hd_2d_gl=off this build's bisect
  changes are dead code, and the class predates gl2d (Nov 30) — the long-standing death, now
  with reports; the 00:25 "silent" one was likely this class too. **Next diagnostic (not done):
  disassemble `/atmosphere/hbl.nsp` (40,946 B, on the card) around +0x4040 and +0x3810, matching
  the module build IDs, to name the terminate path.** The three reports are copied to the repo's
  `crash-reports-1202/`.
- **Performance (the risk list's "unmeasured gain"), the 2 Dec on/off sessions (same Saïx route,
  hd_2d_scale 2, build 7ebb6bf1)**: raster (on) gpu2d **17.38 ms** at Nx (dots 7.36), timeline
  2D **20.9** (3D 6.2, picture 7.3) then **41.1**; compute (off) gpu2d **14.10** (dots 4.49) and
  **33.34** (dots 5.70), timeline 2D **37.0** and **33.3**. **No measurable gain** — level to
  slightly slower, exactly as the plan's caveat predicted: sprites are ~0 ms of the 2D (the probe
  split), the cost is HD tiles + elements, and the element-keeping engines refuse to the compute
  anyway, so the raster only ever takes the cheap engines. The dialogue is equal both ways
  (window: 57.9 vs 56.2 ms each) because its engines refuse via kept elements. The honest
  single-variable measurement is `hd_2d_gl = ab` — only valid NOW, because ab's raster turns
  never ran the stack before this session's fix.
- Deployed NRO md5 **55ce7596** (backup khdays.nro.bak-029d60d5), cmp-identical, synced. Ini
  `hd_2d_gl = 6` (parses now). The 20:45 session is preserved as `logs/present-1202-2045-crash.log`
  (present.log.prev35; next free N is 36).
- **Next run (Saïx, hd_2d_gl = 6 — for real this time)**: the echo still prints `hd_2d_gl=on`
  (numeric modes echo as on); the said-once `gpu2d: hd_2d_gl = 6: the sprites' draws alone of the
  frame, then the stack` line is the proof the mode took. Box shows -> the LAYER draws are the
  culprit (then 5); still missing -> set 5. If the game dies again, note the time and check
  atmosphere/crash_reports for a new pair (class B, the signature above).

### 2 Dec (later) — the mode-6 verdict read offline: the box is a text-BG layer; mode 5 is the discriminator
- User's mode-6 run: **the box still missing, everything else normal** — consistent with the box
  NOT being a sprite (mode 6 skips the layers). The field/menus look normal in every mode because
  their engines carry kept elements -> compute; the dialogue's engine (0 kept) is the only
  gl2d-taken engine the user looks at closely, so ANY gl2d layer/sprite/stack fault would show
  only there — keep that in mind before blaming scene-specific state.
- Offline analysis (dumps-1201-capture, the frame the gates proved exact): engine A (the 3D
  screen) = BG0 3D + **three TEXT layers (512x256 / 256x256 x2, HD-mapped)** + split + blend
  armed, 11 elements; engine B = four TEXT layers + windows armed, 14 elements. The dialogue
  text is elements (the quad pass draws it); **the box is one of the dialogue engine's TEXT BG
  layers**. render2d.c's emission conditions (BG_ON + kind) mirror the model's, and
  unit_extents binds desc/bg/bgext/hd correctly for program 1 — no offline suspect left; the
  model is exact, so the fault is deko3d-side only (the layer draw's bindings/state, or the
  stack's layer-target read), and only hardware can split those.
- **Plan**: one more Saïx run with `hd_2d_gl = 5` (layers only + stack). Box SHOWS -> the layer
  path works; the full path's loss is the sprite pass's interference (sprite target/prio coverage
  feeding the stack). Box MISSING -> the text-layer draw (program 1) or the stack's layer read is
  broken on hardware; the suspects then are the layer draw's deko3d bindings (it binds no vertex
  buffer — the vert is gl_VertexID-only — and only a Fragment-stage uniform+storage set) and the
  layer targets' descriptor slots (1..4) as the stack binds them.

### 2 Dec 21:55 — mode 6 twice-confirmed (the part-mode line printed, both sessions); class B struck a 5th time; mode 5 armed
- The user's two sprites-only sessions both logged `gpu2d: hd_2d_gl = 6: the sprites' draws alone
  of the frame, then the stack` — the bisect chain (parser -> mode -> part-draws -> stack) is
  proven working end to end, and the box was missing both times (expected: mode 6 skips the
  layers, and the box is a text-BG layer).
- A 5th class-B report at 20:59 (01796245141, same User Break / hbl+0x4040 signature, this one
  with a crash-dialog .jpg) — copied to crash-reports-1202/. The mode-6 sessions otherwise ran
  clean (no faults, no stall lines).
- Ini now `hd_2d_gl = 5` (layers only + stack) — the discriminator, no rebuild needed. Log rotated:
  the mode-6 sessions preserved as `logs/present-1202-mode6.log` (present.log.prev36; next free
  N is 37).
- **Next run (Saïx, hd_2d_gl = 5)**: proof line `gpu2d: hd_2d_gl = 5: the layers' draws alone of
  the frame, then the stack`. Box SHOWS -> the sprite pass interferes in the full path (then the
  fix is in the sprite targets' coverage/prio as the stack reads them). Box MISSING -> the
  text-layer draw or the stack's layer read is broken on hardware; go into program 1's deko3d
  bindings and the layer-target descriptor slots 1..4 with that certainty.

### 2 Dec 22:00 — ROOT CAUSE FOUND: deko3d's default CULL was eating every gl2d raster draw
- The user's mode-5 run: **no box, just text** — the layers' draws alone also drew nothing visible.
  Combined with mode 6 (sprites nothing visible) and the 18:14 fold atlas ("drew nothing"), the
  pattern was that NO gl2d raster draw ever landed — while compose2d's own quads pass (raster,
  same cmdbuf/queue) and the stack (compute) demonstrably work.
- The cause, verified in deko3d.h 0.5.0 (lines 808-820): **`dkRasterizerStateDefaults` sets
  cullMode = DkFace_Back, frontFace = CCW** — deko3d culls back faces BY DEFAULT (GL does not).
  gl2d's emitter never disabled it:
  - the sprites'/elements' quads (corners 0,0 / w,0 / w,h / 0,h in y-down DS pixels, indices
    0-1-2 / 0-2-3) wind CW in clip space -> **culled whole**;
  - the layer quad AND the MRT-7 clear quad share the corner order (0,0)(0,192)(256,0) /
    (256,192)(0,192)(256,0) -> **two triangles of OPPOSITE winding: one drawn, one culled** —
    half a layer, half a clear, every frame, and the targets' other halves held stale bytes for
    the stack to read.
  - compose2d's own quads pass knew this all along: compose2d_deko3d.c:1373 sets
    `raster.cullMode = DkFace_None /* the quads wound either way: cull nothing */`.
- Fix (gl2d_switch.c, both paths): `raster.cullMode = DkFace_None` in `clear_targets()` and in
  `replay()` right after their `dkRasterizerStateDefaults`. One class, one line each.
- **Every symptom of the 2 Dec campaign is this one bug**: the dialogue box (a text-BG layer,
  half-culled at best on a stale target), the fold atlas that drew nothing (the elements' quads
  culled whole — which drove the can() refusal of kept-elements engines), the sprites invisible,
  and the confusing half-cleared targets underneath the stack. The offline gates never saw it
  because the evaluators replay the DRAW MODEL, not the raster state.
- **Open after this fix**: the kept-elements refusal in can() is now likely unnecessary (the
  fold-atlas failure was probably the cull, not the blend order) — test with the box first, then
  consider relaxing can() and re-testing the fold (hd_2d_gl = 7 / the 17:40 suspects).
- Deployed NRO md5 **fa1c1166** (backup khdays.nro.bak-55ce7596), cmp-identical, synced. Ini
  `hd_2d_gl = on` — the FULL path's acceptance test (box + text + panel; sprites and folds
  should draw now too). The mode-5 session is preserved as `logs/present-1202-mode5.log`
  (present.log.prev37; next free N is 38). **Next run: talk to Saïx — the box should finally
  show; if anything is still off, `off` is the safe state and 5/6/7 the bisects.** Also watch the
  panel menu (a kept element -> compute, unchanged) and, by eye, the gl2d-taken engines' sprites.

### 2 Dec 22:20 — the cull fix did NOT restore the box; the decisive evidence dump built instead
- User's 21:23 run (NRO fa1c1166, hd_2d_gl=on, echo + `an engine composed by the raster path` in
  the log, two screenshots 2026120221232300/35): **the box is still missing**. Culling was real
  (the defaults are verified) but not the whole fault — stop guessing, get evidence.
- Built (NRO md5 **ebc33a87**, tls-check PASS, deployed, backup khdays.nro.bak-fa1c1166): the
  gl2d targets now ride the dump — when a frame's engines were composed by the raster path and
  `hd_2d_dump = capture` is on, `dump_frame` copies the four BG-layer targets out of the GPU
  first (before the writer's cap can drop them) as `dumpNNN-gl2d-t0..3.bmp`. The out BMPs of the
  same frame are the raster path's own composed result (capture does NOT suppress the gl2d block,
  only the split lever checks `nx.dump == NULL`).
- The reading, offline, is decisive: **targets all zero** -> not even the clear quad lands (the
  graphics pipeline itself: the .dksh load, the pipeline binds, the vertex-less draw) -> hunt
  there. **The box in a layer target** -> the draws are right and the STACK's image read is the
  fault -> hunt the stack's descriptor handles. **Targets garbage/half** -> the state between.
- Ini: `hd_2d_dump = capture` + `hd_2d_gl = on`. **Evidence run: go to Saïx and stay in the
  dialogue ~1-2 minutes** (the capture fires every 150 composes, ~10 s at the dialogue's rate,
  only when the writer is idle). The 21:23 session is preserved as
  `logs/present-1202-cullfix.log` (present.log.prev38; next free N is 39).
- Note for the reading: the capture's cadence + writer-idle gate mean most dumps will come from
  the standing dialogue; a dump WITHOUT `gl2d-t*.bmp` files is a compute-composed frame (fine,
  the next one is the raster's).

### 2 Dec 22:35 — THE EVIDENCE READ: the layer targets are ALL ZERO; two real state bugs fixed (NRO 11b3c71e)
- The user's evidence run (21:35 session, log preserved as `logs/present-1202-evidence.log`):
  two captures, and **all four layer targets are 100% zero in both** — not even the clear quad
  landed. The whole gl2d graphics pipeline produced no fragments, while the same queue's quads
  pass and the stack (compute) provably work. The dumps are copied to `dumps-1202-gl2d/`.
- The bind-level diff against the working quads pass then found the divergences (both real bugs,
  either could be the killer):
  1. **Half-initialized GPU state structs**: gl2d's `DkDepthStencilState depth_less/depth_off/
     depth_always` set only 4 of the struct's 12 bitfields — the rest (stencil ops/compares,
     padding) were STACK GARBAGE bound to the GPU. The quads pass deliberately zeroes its own
     ("no depth target: every test off"). Same class: `DkVtxAttribState attribs[4]/el_attribs[3]`
     left `isFixed`/`isBgra`/padding unassigned (the quads pass fully zeroes its initializer).
  2. **The attribute-less draws bound no vertex state at all** (no VtxAttribState, no
     VtxBufferState, no VtxBuffers) — while the quads pass, whose vertex is ALSO gl_VertexID-only,
     binds a dummy with the comment "a state fully bound, fetching nothing the shader looks at".
- Fix (gl2d_switch.c): `dkDepthStencilStateDefaults` + the explicit fields for all three depth
  states; `memset` on all attrib arrays; a dummy vertex state (a 0x100 extent into the scratch)
  built and bound for the clear quad and every layer draw. The cull fix stays (it was real too).
- Deployed NRO md5 **11b3c71e** (backup khdays.nro.bak-ebc33a87), cmp-identical, synced. Ini
  unchanged: `hd_2d_gl = on` + `hd_2d_dump = capture` — **the diagnostic stays armed, so the next
  run verifies itself**: if the fix works, `dumpNNN-gl2d-t*.bmp` become non-zero AND the box
  should be visible by eye. If the targets are still zero, the next suspects are the shaders'
  runtime behaviour (the .dksh are structurally sound -- control 0x100 + code matching every file
  -- but have never executed anywhere) and the layer program's own bindings.

### 2 Dec (reference) — ggdrn/KH-DAYS-VITA: how the other port of the same decomp does the 2D
- The Vita port (recompiles the same khdays-decomp for the Vita, story+Mission Mode playable,
  30 fps locked) renders the DS 2D **on the CPU, as a GBATEK-faithful scanline compositor**
  (`platform/hw/gpu2d.c`): per scanline each BG renders into a `uint16_t row[W]`, the sprites into
  a col/prio/alpha/window line struct, then one per-pixel pass composes by priority, cuts the
  windows, applies BLDCNT and master brightness. NEON where available; registers read once a
  frame (no HBlank changes, no mosaic, no mode-6 large bitmap). Engine A's 3D layer: the CPU
  row carries an alpha CODE where the 3D is frontmost, and the GPU (vitaGL) composites the 3D
  over it — the same handoff idea as our split form (kd_split); their GPU does the 3D at 1-3x
  (`render_scale`) and the presentation, NOTHING else.
- **They have no GPU-raster 2D path at all** — nothing equivalent to our gl2d campaign; no
  emitter, no deko3d-style state, no equivalent bugs. Their discipline mirrors our best
  practices though: synthetic HOST tests (`tools/gpu2d_test`) like our gates, and a
  `kh_gpu2d_dump_layers` per-layer dump — the same evidence-dump idea as our target readback.
- Against ours: our compute path is the same family but per-PIXEL (kd_pixel walks the whole
  stack a dot) where theirs is per-LAYER scanlines + a priority compose -- the classic
  structure, vectorisable, and the reason their "~5x faster" rework worked. BUT their 2D never
  upscales: no HD tiles, no HD text, no elements/HUD replacements -- the very things that
  dominate OUR 2D cost (the probe split: HD tiles -37.9, elements -22.6 of the 2D ms), so their
  cost is not comparable to ours. Their `docs/one-screen-menus.md` single-screen field mode
  uses "khdays-port's HUD layout" (hw/fieldhud.c) -- they cite our port.
- **Takeaways**: (1) a CPU/compute DS-2D compose is a proven ship-it path (their game is fully
  playable on a weaker handheld than ours); (2) nobody has GPU-rastered this 2D -- gl2d is
  genuinely new ground, and the current fault hunt has no shortcut from them; (3) IF the 2D
  cost ever needs another cut, the per-layer scanline + priority-compose structure (their
  gpu2d.c) is the classic cheaper alternative to our per-pixel walk.

### 2 Dec 23:00 — fix 3's verdict: targets STILL all-zero; the canary clear built (NRO 1c038705)
- The state-init fix build (11b3c71e) made no difference on hardware (user-tested 21:46): the
  four layer targets **still 0.00% nonzero**, and — the new evidence — **engine A's raster-composed
  out image is 100% black** (engine B, compute-composed, a normal 99% picture; the captured
  dialogue frame's e0 backdrop IS black and split-form passes the 3D to the picture pass, so a
  black out is exactly "the stack composed zeros correctly"). The stack is healthy; the raster
  draws produce nothing. Preserved: `dumps-1202-gl2d/fix3-*` + `logs/present-1202-zerotargets.log`
  (present.log.prev40; next free N is 41).
- **A blind spot in my own evidence, now closed**: the clear fragment wrote `vec4(0.0)` — a
  WORKING clear and a dead pipeline both produce all-zero targets, indistinguishable. Worse, the
  clear declared ONE output while the MRT binds seven targets — the clear only ever wrote target
  0; six targets were never cleared at all (a real bug regardless).
- The canary build: gl2d_clear.frag now writes opaque magenta to SEVEN outputs (all the MRT's
  targets). The next capture splits it cleanly: **magenta targets** -> the clear quad executes,
  the pipeline is alive, and whatever draws over the canary names the remaining fault per layer;
  **still-zero targets** -> the clear quad itself never executes -> the fault is below the
  shaders, and the next step is binding compose2d's PROVEN quads2d.vert/frag on the clear quad
  to split shader-content vs draw-setup.
- Deployed NRO md5 **1c038705** (backup khdays.nro.bak-11b3c71e), cmp-identical, synced, ejected.
  Ini unchanged (`hd_2d_gl = on` + `hd_2d_dump = capture`). **Next run: Saïx, a minute in the
  dialogue — the screen itself is diagnostic now: magenta backgrounds mean the pipeline lives.**

### 2 Dec 23:20 — the canary never landed either: the clear quad does not EXECUTE; the three-way split built (NRO 343ecb48)
- The canary build's captures (user-tested ~21:59): the layer targets **still 100% black with the
  magenta clear** — the clear quad never executes at all. Culling, state-init, vertex-state and
  now shader-content are all ruled irrelevant: a trivial constant-writing quad does not run. The
  same list's compute dispatches and the quads-pass graphics draws DO run (the dialogue text
  shows), so the list executes and graphics works — only gl2d's draws don't.
- What remains different about gl2d's draws: **the MRT-7 + depth render-target bind** — a bind no
  other graphics pass on this queue ever makes (the fold atlas is 8*H tall among H-tall screens,
  a mixed-size MRT, plus a Z24S8 depth nobody else binds here). Preserved:
  `dumps-1202-gl2d/fix4-*` + `logs/present-1202-canary-zero.log` (present.log.prev41; next free
  N is 42).
- Built (NRO md5 **343ecb48**, tls-check PASS, deployed, backup khdays.nro.bak-1c038705):
  **three canary draws** in clear_targets, one verdict per dumped target —
  - `t0`: the existing MRT-7 + depth canary (unchanged);
  - `t1`: the SAME canary into ONE target with NO depth bind (`zero_depth`, every test off) —
    lands => the MRT-7/depth bind is the killer (then the fix: clear per target);
  - `t2`: the PROVEN quads2d vertex (records from a valid scratch extent, via the new
    `khdays_compose2d_quad_shader()` accessor in compose2d_deko3d.c) + gl2d's own clear frag —
    lands where t1 does not => gl2d's own VERTEX stage is the broken piece; neither lands =>
    the setup before any shader is at fault.
- **Next run: Saïx, a minute in the dialogue.** The screen and the `dumpNNN-gl2d-t0..3.bmp` split
  the fault three ways; the decision table above names the fix for each outcome.

### 2 Dec 23:55 — THE ROOT CAUSE, FOUND OFFLINE: gl_VertexID's DRIVER CONSTBUF; THE CB1 FIX (NRO 5137fdd2)
- The three-canary run (343ecb48): **no magenta anywhere** — even the draw with the PROVEN
  quads2d vertex produced nothing. That killed every remaining setup theory and sent the hunt to
  the .dksh binaries themselves, decoded with deko3d's own `dksh.h` struct (the parse: type,
  num_gprs, **constbuf1_off/sz** per program).
- The finding, reproducible offline with uam: **gl2d's layer/clear vertices compiled to the
  DRIVER's constbuf-1 system-values table (`cb1 off=512 sz=192`) — the lowering uam chose for
  their gl_VertexID-only shaders — while the proven quads2d.vertex's gl_VertexID compiled to a
  NATIVE register (`cb1 0,0`)**. No shader had ever successfully run a cb1 on the compose's queue
  (quads = cb1 0; the computes use the control-command path; native3d.frag's cb1 runs on ITS OWN
  queue) — gl2d's draws were the first, and they produced no fragments, faultlessly, through
  four earlier real-but-insufficient fixes. t2's separate death: the canary frag's seven outputs
  against one bound target.
- The fix: **the corners now come from a vertex buffer as an attribute** — gl2d_layer.vert and
  gl2d_clear.vert take `layout(location = 0) in vec2 ds_pos` (the present/native3d pattern, all
  cb1 0,0); the emitter writes the six corners into the scratch's tail (`CORNER_AT`,
  write_corners()) and binds them as the layer/clear draws' real vertex state. Verified offline
  before the build: the new verts compile `cb1(0,0)` (512-byte dksh vs the old 1024). The magenta
  canary clear stays one more run for the by-eye verdict; the moot t1/t2 canaries were removed.
- Deployed NRO md5 **5137fdd2** (backup khdays.nro.bak-343ecb48), cmp-identical, synced — the
  card left MOUNTED (the user's word). Ini unchanged (`hd_2d_gl = on` + `hd_2d_dump = capture`).
  The no-magenta session preserved as `logs/present-1202-nomagenta.log` (present.log.prev42;
  next free N is 43); its dumps as `dumps-1202-gl2d/fix5-*`.
- **Next run: Saïx.** Expected: the dialogue's gl2d-taken engine shows the magenta canary with
  the layers drawn over it — **the brown box finally visible** — and `dumpNNN-gl2d-t*.bmp` come
  back non-zero. Then: restore the clear's zeros (the canary out), verify the field, and the
  acceptance is met.
- **The campaign's lessons, for the record**: (1) compile-clean means nothing — the .dksh were
  structurally perfect and totally dead; (2) deko3d program headers are decodable offline
  (dksh.h) — check a NEW shader's cb1/gprs against a PROVEN one before hardware; (3) the
  offline gates prove the model, never the emitter — an emitter needs its own hardware-verifiable
  evidence path (the target readback) from day one.

### 3 Dec 00:30 — lesson (2) made permanent: the dksh audit in the build (scripts/check-dksh.py)
- `scripts/check-dksh.py` decodes every .dksh module's headers with deko3d's own dksh.h struct
  (magic, section sizes, the stage from the filename, gprs, and above all the driver CONSTBUF-1)
  and FAILS the build on any cb1 the whitelist does not name as hardware-proven. Wired into
  scripts/build-switch.sh beside the tls check: the build now prints `dksh-check: PASS, 58
  modules` (both PASS and FAIL paths tested; the FAIL message names the module and the fix).
- The audit's first run refined the evidence too: the WHOLE native3d fragment family (z, early_z,
  fast, fast_z, hd, hd_early, tex, tex_z -- each cb1 16 bytes) and finish3d.comp (cb1 64) carry
  driver constbufs and are proven on the 3D's own queues -- so the whitelist defaults to them.
  The COMPOSE queue has proven only cb1-free shaders; a cb1 in anything new there is the 2 Dec
  campaign's class of silent death until a hardware run proves otherwise.
- This is the harness answer for the emitter side (the Vita port's gpu2d_test pattern applied to
  our own root cause): our model-side gates (tools/tests/) were already ahead of theirs; the gap
  was build-time shader-header sanity, now closed.

### 3 Dec 00:35 — THE CB1 VERDICT FROM THE 00:26 RUN: the pipeline LIVES (magenta!); the NEXT bug is a LOUD fault; the Vita contributions recorded in the migration plan
- The user's 00:26 run of the CB1-fix build (5137fdd2): the first gl2d frame **faulted the
  compose's GPU queue** (present.log lines 49-50: "the compose's queue failed" -> give_up -> the
  CPU composes the 2D from now on — the game kept playing ~30 s on the fallback, then closed with
  no report, likely the capture mode's card traffic: the on-card hd.bin is 11 MB of an 83 MB write,
  cut off mid-write — the known writer hazard).
- **The CB1 fix is CONFIRMED**: the fault frame's `dump000-gl2d-t0..3.bmp` are **100% magenta,
  all four targets** — the first gl2d graphics draw ever to land fragments on this hardware. The
  cb1 diagnosis was right; five builds of state fixes were necessary-but-insufficient; the
  driver-constbuf was the killer.
- The fault itself is the NEXT bug, and it is LOUD (a real method/GPU fault, not a silent
  nothing): on the fault frame the clear executed, then the TEXT-layer draws ran FOR THE FIRST
  TIME EVER (the frame's e0: 3D + three TEXT layers, 0 elements — the dialogue class). Prime
  suspect: the first-ever execution of the text layer draw's fragment (gl2d_text.frag) or its
  bindings. **Evidence preserved in the repo: `dumps-1203-fault/`** — the port's own
  `dump000-cmd.bin` (64 KB, the exact command list the channel died on), both descs, params,
  the magenta targets, the outs. **Next: decode the cmd.bin against deko3d's pushbuffer encoding
  (github/deko3d/source/maxwell/command.h in the local reference) and name the faulting method.**
- Ini: `hd_2d_dump = off` again (its job is done; the writer hazard likely killed the session),
  `hd_2d_gl = on` stays (the fault is one-per-session: give_up falls back to the CPU 2D and the
  game plays — proven by the 30 s). The fault session preserved as
  `logs/present-1203-fault.log` (present.log.prev43; next free N is 44). Card left MOUNTED.
- The user also asked for the Vita-port takeaways in the migration plan: done —
  `docs/SWITCHGL_MIGRATION.md`'s new final section ("What the KH-DAYS-VITA port contributed"),
  the four contributions in order of value, no code copied.

### 3 Dec 01:35 — the fault pinned to the TEXT DRAW's execution; the probe build deployed (NRO 6f330d5b)
- The user's 00:36 run (no capture, same build 5137fdd2): **the same fault, deterministic** —
  the raster path took an engine, the compose's queue faulted at the first raster frame (the
  title, scene 1), give_up -> CPU 2D, the game played ~30 s and closed (no report — the close is
  the recurring class; the writer-hazard theory is DEAD, capture was off this time).
- The 00:26 fault frame's command list decoded word-by-word against deko3d's pushbuffer format
  (`dumps-1203-fault/dump000-cmd.bin`, 384 commands, the walk validated): **the whole method
  stream is SANE** — both engines' MRT clears with the CB1-fixed shader binds (gprs 4 + 28,
  cb1size 0), the layer draws' program binds (gprs 4 + 23 = layer_vert + text_frag), the corner
  vertex binds, the uniform/storage binds — every value matches the code's intent. And on that
  frame the sprites were OFF (OBJ_ON 0) and elements 0: **the only draws that executed were the
  clears (proven, magenta) and ONE text-layer draw per engine. THE FAULT IS THE TEXT LAYER
  DRAW'S EXECUTION** — its fragment, the only component that had never executed anywhere.
  Both outs stale -> the stacks never ran -> the fault precedes them. The storage guards in
  gl2d_kd.glsl match compose.h's model line for line, and the compute reads the same data every
  frame without faulting — so the HD-read theory is dead too.
- **A second real bug found and fixed on the way**: the elements' fragment declares desc at
  SSBO slot 1 / bgext 2 / hd 3, but `unit_extents(4)` bound desc at 0 — an elements draw would
  have read bgext as its description. Fixed: slot 0 a valid scratch dummy, desc/bgext/hd at
  1/2/3 (gl2d_switch.c).
  **RETRACTED (3 Dec 01:50): there was NO elements bug.** The elements bind their own local
  `inputs[3]` (desc, bgext, hd) at `firstId=1` — slots 1/2/3, matching the frag exactly;
  `unit_extents(4)` is a DEAD BRANCH, never called. The claim was made without reading the call
  site's firstId — the exact class of assumption the new audit forbids. The dead branch keeps a
  correct-for-firstId=0 layout with the story in its comment.
- **The probe build (NRO 6f330d5b, tls + dksh checks PASS)**: gl2d_text.frag's body is
  `#ifdef GL2D_TEXT_PROBE`'d out — the fragment writes magenta and reads NOTHING (256 bytes of
  code, 4 registers, cb1 0,0), same declared bindings. **The next run splits it:**
  - **Magenta where the layers drew (the title screen's background) and no fault** -> the draw
    setup is PROVEN; the fault is in the text algebra's own execution (then: bisect the body in
    halves, or audit the TGSI's addressing against the evaluator);
  - **Still faults** -> the setup differs from the clear's somewhere (the one-target RT bind /
    no-depth / the uniform+storage binds), and the split moves there.
- Deployed NRO md5 **6f330d5b** (backup khdays.nro.bak-5137fdd2), cmp-identical, synced, the
  card left mounted. Ini unchanged (`hd_2d_gl = on`, dump off). The 00:36 session preserved as
  `logs/present-1203-fault2.log` (present.log.prev44; next free N is 45).
- **3 Dec 01:50 — the bindings audit (scripts/check-gl2d-bindings.py, in build-switch.sh beside
  the dksh check; the build prints `bindings-check: PASS, 7 shader stages audited`)**: every gl2d
  shader's declared `layout(binding = N)` against the emitter's actual bind CALLS, including
  their firstId offsets — the elements' firstId=1 being the fact the false claim above
  missed. Both paths tested (PASS on the tree; the doctored elements frag fails naming both
  sides). The Vita port's discipline applied to our weakest seam: never assume two files agree
  -- check the contract, mechanically, before hardware. The build's three gates now: tls-check,
  dksh-check, bindings-check.

### 3 Dec 02:15 — the probe's verdict: SETUP PROVEN (magenta, 1800+ VBlanks, NO fault); the body bisect step 1 deployed (NRO b6ec2ab8)
- The probe run (6f330d5b, user-tested 01:35, screenshots 20261203013533/37): **magenta drawn
  where the layers drew, and the log shows NO fault at all** — 1800+ VBlanks, scenes 1 -> 5 -> 2,
  the gl2d path alive the whole session (and the app outlived the usual ~30 s: the earlier
  closes were tied to the fault/give_up path, not the card or the writer). **The draw setup is
  fully proven; the killer is inside the text algebra's body.**
- The TGSI audit of the real body (uam -t): 16 of ~21 buffer loads are the HD path
  (BUFFER[3] — kd_hd's mip-walked area taps), and the compiler warns "non-constant integer
  division/modulo... floating point emulation with precision loss" (the mosaic's %). The HD
  machinery is by far the body's biggest, most complex read path.
- **Bisect step 1 (NRO b6ec2ab8, deployed, backup khdays.nro.bak-6f330d5b, card mounted)**: the
  body is back ON, kd_hd bypassed — a GREEN mark where an HD tile would be, the cheap reads
  (left_out cells, map entry, tile texels, palettes) live. **Next run:**
  - **Clean + green marks where the title's HD text should be** -> kd_hd's machinery is the
    fault -> bisect INSIDE gl2d_kd.glsl's kd_hd (the mip walk, the area taps, the info decode);
  - **Still faults** -> the cheap reads (a much smaller area to audit: the cells read, the map
    read, the texel reads, the palettes).
  - Either way the title's DS text should be visible (blurry, 1x) — the first time the gl2d path
    shows real layer content on hardware.

### 3 Dec 02:45 — step 1's verdict read: kd_hd was NEVER INVOKED (the maps are all zero); step 2 deployed (NRO 220c8cd0)
- The user's step-1 run (b6ec2ab8, 01:41 screenshots): **no fault over 2100+ VBlanks (title ->
  scene 5 -> scene 2), and NO green** — the HD map words on those frames were zero, so the
  `hd != 0u` branch never even opened. Verified offline from the fault frame's own memory
  (dump000-mem.bin, the ABG/BBG map areas decoded with compose2d's area layout):
  **engine A's map (words 0x20000-0x24000) and engine B's (0x3E000-0x3F000) are ENTIRELY ZERO**
  — kd_hd was never invoked in the runs that faulted, either. Yet compiling kd_hd out = clean,
  compiling it in = fault. **The suspect is kd_hd's COMPILED PRESENCE (~15 KB, 16 unrolled
  TGSI loads, ~700 temporaries squeezed into 23 gprs, zero scratch) — a codegen-level fault,
  not an execution fault.**
- Step 2 (NRO 220c8cd0, deployed, backup khdays.nro.bak-b6ec2ab8): kd_hd fully compiled back in
  (the dksh is 17,408 bytes, 23 gprs) but behind a guard on the RUNTIME buffer word
  (`hd == 0x7fffffffu`) that the optimizer cannot fold and no real map word equals — the
  presence without the execution. (A guard on the UNIFORM was tried first: uam folded it away —
  the dksh came out 2816 bytes, kd_hd gone; the lesson: only runtime buffer reads pin code in
  this compiler.) **Next run:**
  - **Faults** -> the mere presence of kd_hd's codegen breaks the draw -> then the SASS diff
    (uam -r, big vs small) hunts the bad sequence, or kd_hd gets restructured/shrunk (the
    movie-mip WHILE, the unrolled taps), or the pragmatic fallback: DS-only layers in the
    raster with the HD text through the elements path;
  - **Clean** -> the fault is not mere presence; the step-1/step-0 difference narrows to the
    `hd != 0u` branch's own structure, and the premise gets re-examined.
- The step-1 session preserved as `logs/present-1203-step1.log` (present.log.prev46; next free
  N is 47). Card left mounted.

### 3 Dec 08:30 — step 2 CLEAN: a UAM CODEGEN BUG, named by elimination; the working form deployed (NRO bbcb2ec2)
- The step-2 run (220c8cd0, user-tested 08:15, screenshots show **the title's DS text and menus
  drawn by the raster path** — real layer content on hardware for the first time): **2100+
  VBlanks, no fault.** kd_hd fully compiled in (17,408 bytes, 23 gprs), never executed.
- **The verdict, by elimination**: the original faults and step 2 runs the SAME runtime path
  (hd==0 -> the else chain, the same cheap reads executed) with the SAME kd_hd code compiled in
  and the same register count. The only difference is the code layout the compiler chose for
  the branch structure around kd_hd — the plain `if (hd != 0u) { kd_hd... }` form produces
  broken code (a GPU-level fault in un-executed, un-jumped-to code), the nested/shaped form
  does not. **A uam codegen bug, sensitive to the Shader's branch shape, not its behaviour.**
- The working form (NRO bbcb2ec2, deployed, backup khdays.nro.bak-220c8cd0): the clean-compiling
  structure kept, the condition widened to `hd != 0u && hd != 0x7fffffffu` — every REAL map word
  (>= 1, != the magic) passes through to kd_hd; hd==0 falls to the DS reads as always. The green
  mark stays one more run as the probe-lineage marker (it now only marks the impossible
  hd==0x7fffffff word). The text frag remains full-size (17,408 bytes, 23 gprs) — HD support
  intact.
- **Next run = the full acceptance test, the campaign's goal**: boot to the title (clean + the
  DS text as seen), then **talk to Saïx — the brown box around his text should finally show**
  (the dialogue's text-BG layer, drawn by the working raster path). The command panel should
  keep showing. If the box appears: acceptance met — then the green mark comes out, the canary
  clear goes back to zeros, and the commit offer.
- The uam codegen bug itself (findable later via `uam -r` SASS diff, big vs small form) is worth
  reporting upstream — it silently faults a whole draw from un-executed code.

### 3 Dec 08:50 — the compound gamble FAILED (lesson taken); the bug CHARACTERIZED in TGSI/SASS; the DS-fallback build deployed (NRO 810b0969)
- The compound form (`hd != 0u && hd != 0x7fffffffu`) FAULTED at boot (user run 08:15 session,
  preserved as logs/present-1203-compound-fault.log, prev48) — changing the condition was another
  shape change and I gambled a run on it instead of reading the compiler first. Card reverted to
  the proven step-2 build while the analysis ran.
- **The characterization (three forms compiled with uam -r/-t, all in /tmp + the analysis in the
  09:00 session)**: the faulting forms and the clean form differ from the shader's ENTRY
  INSTRUCTION — uam lays out the entry differently by the predicate shape around kd_hd
  (`USNE` (not-equal) guarding kd_hd = fault, proven twice; the single `USEQ` (equal-to-magic)
  nesting = clean). The TGSI shows the exact divergence at the branch: fault1 = kd_hd directly
  under `UIF(hd!=0)`; fault2 = kd_hd under `SNE&&SNE`; clean = kd_hd under a single `SEQ`. A
  weak entry-instruction oracle was built (three known signatures) but a fourth size-dependent
  encoding defeated classification — a real Maxwell disassembler (Ryujinx-class) is the tool for
  the upstream report.
- **The green-matter finding**: the 1201 dialogue capture's engine-A HD map has 592 live words —
  dialogue frames DO have HD-mapped BG tiles, so the green-else build would show a GREEN box at
  Saïx. The codegen fix matters for the acceptance, not just polish.
- **The DS-fallback build (NRO 810b0969, deployed, dksh byte-matched the analyzed compile;
  backups: bak-220c8cd0-proven AND bak-220c8cd0)**: the PROVEN predicate chain kept exactly
  (kd_hd nested behind `hd == 0x7fffffffu` — dead but harmless, the hardware-proven form);
  the else now renders the DS tile for real HD tiles (DS quality, correct, no green). Semantics:
  every layer correct at DS quality in the raster path; the HD tile sharpening waits for the uam
  bug's upstream fix (or a SASS-verified restructure).
- **Next run = the acceptance test**: title clean (as the last two runs), then **Saïx — the
  dialogue BOX should show at DS quality** (soft, not green), the text over it, the command
  panel, no crash. That meets the campaign's acceptance ("the text and its box; the panel; no
  silent close") — the HD polish of the box is follow-up work behind the uam bug.
- Card left mounted; log next free N is 49.

### 3 Dec 09:05 — the magenta box explained (the canary itself) and RETIRED; the acceptance build deployed (NRO 05f3edc2)
- The user's run of the DS-fallback build (810b0969, screenshots 08:35): **no fault in the log**
  (1462 lines, scenes 1 -> 5 -> 2 clean) — the build is good. The magenta box seen at the
  dialogue is the CANARY CLEAR still in the targets: layers that are OFF emit no draw, their
  targets keep the canary, and the stack composes that magenta as if it were layer content —
  exactly the dialogue box's region. Not a new fault; the last diagnostic artifact.
- **The canary retired**: gl2d_clear.frag back to all-zero outputs (the true "nothing drew
  here" semantics), keeping the seven-output fix. Build 05f3edc2 (three gates PASS, deployed,
  backup khdays.nro.bak-810b0969, card mounted). The DS-fallback session preserved as
  logs/present-1203-dsfallback.log (prev49; next free N is 50).
- **Next run = the acceptance test for real**: title clean, **Saïx — the dialogue BOX should
  show at DS quality (brown, soft — its HD tiles take the DS fallback)**, the text over it, the
  command panel, no crash. That is the campaign's acceptance met; the HD sharpening of replaced
  tiles is follow-up work behind the uam codegen bug (upstream report material in /tmp +
  HANDOFF).

### 2 Dec (reference, 2) — KH-DAYS-VITA's 60 FPS and 2D-perf playbook, read from their commits and resumo doc
- **Their 60 fps is GEOMETRY INTERPOLATION, not frame doubling** (docs/resumo_e_proximos_passos.md,
  0.4.6-0.4.10): present every VBlank (60 Hz) and re-draw the 3D with the models' vertices
  INTERPOLATED between the game's 30 Hz logic frames — model-by-model pairing (same type + the
  same texture coordinates, the nearest candidate), particles skipped, scrolling textures
  (water/sky) interpolated in position, the blend fraction from the hardware VBlank counter.
  Result: "~300 of 300 frames interpolated each 10 s, 98% of vertices paired, much less judder."
  The 2D is NOT interpolated yet (their own remaining-cost list: "interpolate the scrolling 2D
  backgrounds", "the 3D sent twice per game frame"). 0.6.0: **dynamic 3D resolution at 60 fps**
  (3x -> 2x in 0.5x steps while delayed, back up after).
- **Their 30 fps lock**: the swap interval set to 2 in the display queue (a thread-counter
  alternative FAILED, 20 swaps/s) — the same every-2nd-VBlank conclusion as ours.
- **Their 2D "~5x"**: per-layer scanlines + MASK-based composition ("the two frontmost layers
  found a layer at a time with masks, not a search per pixel"), then NEON on the hot loops
  (engine A 15.1 -> 13.2 ms, B 24.6 -> 22.6 ms, median fps 51.8 -> 53.5 on a 444 MHz A9), plus
  0.4.0's **2D pipelined across two frames** and 0.5.7's pause-blur drawn in bands on two cores.
  All at native 256x192 with NO HD — not directly transplantable to our HD compute path, but the
  STRUCTURE is the same one our gl2d targets+stack embody (per-layer renders + a cheap compose),
  and the pipelined-across-frames idea applies to our compute passes too.
- **3D details worth checking against ours**: opaque texels of A3I5/A5I3 textures write depth
  "as on the DS" (the Larxene/Marluxia/Xion hair-hole fix, confirmed by a polygon dump) — verify
  our native3d's alpha-tested draws do the same; opaque polygons use a no-discard shader for GPU
  headroom; dual-3D scenes keep per-screen 3D state on toggle.
- **What we take, in order**: (1) the 60fps recipe as the documented target (park it until the
  GPU budget allows — our field is 36-48 ms serial GPU per 30 Hz frame; interpolation doubles the
  3D draws, so dynamic 3D resolution comes first); (2) gl2d (once the hardware fault is dead) is
  our equivalent of their per-layer structure; (3) their measurement discipline (profile one line
  in 8, hash-identical outputs over thousands of random states) matches our gates.

### 3 Dec 08:55: THE MISSING DAY TEXT AND DIALOGUE BOX: STALE UNIFORM PAGES IN THE EMITTER (NRO e4e961fd)
- The 05f3edc2 run (no canary): no fault, ~2400 VBlanks, but the day text and the dialogue box
  disappear. The 09:05 note's "the magenta is just the canary" was WRONG. With blending off,
  any fragment overwrites the canary, so magenta meant that NO draw wrote those pixels, or that
  the stack read the targets with the wrong page. With the zero clear, those same pixels now come
  out transparent.
- **Root cause (gl2d_switch.c)**: `hook_bind_program` copied the program's page at BIND time.
  `gl2d_bind_program` fires the hook only when the program CHANGES, and render2d calls it
  BEFORE `gl2d_program_uniform`. So the first text layer drew with the PREVIOUS compose's page
  (the other engine's or last frame's), and every later same-program draw (BG1..3, the sprites'
  window pass) reused that stale page. The stack dispatch took `last_bind`, i.e. a stale
  scale/source3d. The offline gates never saw it, because they read the shadow at draw time:
  the emitter's own seam again.
- **Fix**: `snapshot_page(program)` copies `g.ctx.state.programs[p-1].uniforms` at each draw and
  at the stack dispatch; the bind_program hook is gone. Built (three gates PASS) and deployed as
  e4e961fd (backup khdays.nro.bak-05f3edc2). Log preserved as logs/present-1203-nobox.log
  (prev50; next free N is 51).
- **Next run**: the title, then a day-change screen (the "Day N" text), then Saïx: the box and its
  text should both show.

### 3 Dec 09:05: stale-page fix not enough (e4e961fd: clean, bug the same); the HD branch compiled OUT (NRO see below)
- The e4e961fd run: clean (1026 lines, scenes 1 -> 5 -> 2), day text and box still missing. Log:
  logs/present-1203-stalepage.log (prev51; next free N is 52). The stale-page fix stays (a real bug).
- The Vita port (ggdrn/KH-DAYS-VITA platform/hw/gpu2d.c) has NO GPU 2D: a CPU scanline renderer at
  256x192. Nothing GPU-side to borrow; our stack already models its windows/blend/brightness via compose.h.
- The new lead: the title (drawn fine) has only hd == 0 tiles; the day card and dialogue box are
  HD-replaced (hd != 0, 592 live words in the 1201 capture). That branch never ran on hardware
  and sits beside the proven uam miscompile. Now `hd = 0u` under GL2D_NO_HD in gl2d_text.frag, and
  unconditionally in gl2d_affine.frag (which still had the miscompiled `if (hd != 0u) { kd_hd }`
  shape). Sizes: text 17408 -> 2816, affine -> 5120. Every tile now takes the DS read.
- Next run: day card + Saïx. Box shows (DS quality) -> the HD branch was it. Still missing -> run
  `hd_2d_dump = capture` once on the dialogue and read the layer targets (dumpNNN-gl2d-t*.bmp).

### 3 Dec 09:05: HD compiled out, still missing (e7d97008); capture armed
- The e7d97008 run: clean; screenshots 20261203090041 (day card: only "11", the DAY banner
  missing) and 090052 (Saïx: text yes, box no). The HD branch is ruled out too.
- The Cline session 1796243026371_ft4t1 is the same campaign as these HANDOFF entries (nothing new there).
- The dialogue capture's descs (dumps-1201-capture2, decoded with /tmp/desc.py): engine A BG1 is
  512x256 text with elements 11-14; engine B has windows 0/1 on and four 16-colour text BGs.
- Ini: `hd_2d_dump = capture` (backup settings.ini.bak-0903). Log: logs/present-1203-nohd.log
  (prev52). Next: stand in the Saïx dialogue for ~30 s, then read dumpNNN-gl2d-t0..3.bmp. Box in a
  target -> the stack's read or its windows; no box in any target -> the layer draw (the uniform/data
  for that BG).

### 3 Dec — capture: every gl2d layer target is all zero; diag build e111b4a2
- dump000-002 (`dumps-1203-box/`): t0..t3 are zero everywhere while e0-out has content. The
  magenta probe proved fragments land, so the real text frag writes (0,0,0,0): its inputs read zero.
- NRO e111b4a2 = `GL2D_TEXT_DIAG` in gl2d_text.frag: each text-layer pixel shows
  R = uniform page arrived (mask/scale/width != 0), G = map entry non-zero, B = cell left out.
  Black = uniforms AND bg read zero; red only = bg_mem read zero; blue = left_out hides all.
  Remove the define after the screenshot. SD settings.ini still has hd_2d_dump = capture.

### 3 Dec 09:30 — ROOT CAUSE: the shadow's object tables leaked (NRO 15ef9a01)
- Diag e111b4a2 at Saïx (Album 2026120309150100): NO diag colour anywhere -> the text frag never
  ran. The old "magenta probe proves the draws land" was the magenta CANARY (same colour): never proof.
- Cause: render2d's bind_common/bind_left_out gen new textures/buffers/VAOs every draw; the shadow
  holds 64/16/8 and the Switch never deleted (the offline gates use a fresh ctx per frame). After
  ~8 layer draws gl2d_gen_vao returned 0 -> text_layer returned 0 -> no draw, silently, forever.
  Offline repro (one ctx, 12 frames): `111111110000` without release, `111111111111` with it.
- Fix: `release_frame_objects()` after `replay()` (gl2d_switch.c). Also `in.hd = NULL` in
  compose2d_deko3d.c: render2d memcpy'd the ~15 MB HD buffer into the shadow per draw; the
  replay only reads gpu.hd. Diag define removed; GL2D_NO_HD kept (box at DS quality).
- SD: hd_2d_dump = off. Log of the diag run: logs/present-1203-diag.log (prev54; next free 55).
- Next: test the day card + Saïx box. If good, try restoring the HD branch (its "uam faults"
  verdicts were taken while this leak hid every draw, so they may be wrong too).

### 3 Dec 09:52 — leak fix confirmed on hardware; HD-restore test deployed (NRO 65233234)
- User: day banner + Saïx box back with 15ef9a01 (committed locally as d049052a by Cline; not pushed).
  Log logs/present-1203-leakfix.log (prev55, clean; next free 56).
- Cline session 1796243026371_ft4t1 overflowed its context (894 msgs) and emitted garbage
  commands (harmless: bash rejected them). Do not reuse it.
- 65233234 = GL2D_NO_HD removed (text) + real HD map read (affine), uncommitted. Box should be HD.
  If it faults/closes: restore 15ef9a01 (khdays.nro.bak-15ef9a01) and `git checkout` the two shaders.

### 3 Dec 09:56 — HD-restore verdict: NO fault, but the box is gone again (reverted to 15ef9a01)
- 65233234 at Saïx (Album 2026120309555600/5800): no crash, clean log (logs/present-1203-hdrestore.log,
  prev56; next free 57), but the dialogue box is MISSING and a junk tile shows at the bottom centre.
  So the old "uam faults on kd_hd" verdict is wrong (no fault now); the real bug is that the gl2d
  HD branch reads the wrong data (transparent / garbage). The compute path draws the same HD fine.
- Reverted: SD back on 15ef9a01, shaders `git checkout` to d049052a (GL2D_NO_HD on).
- Next for HD: compare the text frag's HD read with compose.h's kd_hd/KD_HD_BG (hdoff 0x20000 words
  for engine A? map word layout id+1 in bits 20-31, tile in 0-19 per tiles2d.h) and the hd binding
  (gpu.hd at SSBO 3). A hd_2d_dump = capture run with HD on gives the data to check offline.

### 3 Dec 10:05 — the HD bug: inexact integer division in gl2d_kd.glsl (deployed, see md5 below)
- gl2d's hand-written GLSL goes straight to uam, skipping scripts/spirv-exact-idiv.py. kd_hd's
  `tile % columns` / `tile / columns` (and the bitmap's `unit / units`, the mosaic `%`) were float
  estimates, off by one on whole quotients -> wrong HD-sheet tile: the clear box, the junk tiles.
  This was also the old "uam miscompiles kd_hd" story.
- Fix: kd_udiv/kd_umod (float estimate + integer correction, verified exact for a < 2^20,
  b 1..255 with ±1 estimates) in gl2d_kd.glsl, used for all of those; GL2D_NO_HD off; affine HD read
  restored. Fallback NRO: khdays.nro.bak-15ef9a01.
- NRO md5 16e31e25.

### 3 Dec 10:25 — gl2d HD tiles confirmed on hardware (NRO 16e31e25)
- Diag builds (text frag, then affine frag) showed kd_hd returns HD colours once kd_udiv/kd_umod make the division exact.
- The "DAY missing" report on 16e31e25 was a mid-fade screenshot: the same 16e31e25 later showed DAY 11 and the box in full.
- `GL2D_HD_DIAG` (R = clear, G = HD colour, B = table word) stays in the text and affine frags, off by default.

### 3 Dec 10:47 — the gl2d speed test armed (hd_2d_gl = ab)
- The hd_2d_gl = on session with HD (logs/present-1203-hdon.log, prev61; next free 62): gpu2d 19.48 ms at Nx
  (dots 7.49), quads 0.8 + 3.5 elements kept a frame. Compare: the 2 Dec compute-only numbers 14.10 / 33.34.
- Card ini now `hd_2d_gl = ab` (backup settings.ini.bak-1047). Next run: ~3 min field + ~3 min Saïx dialogue,
  then split the log's gpu2d lines by turn (odd = gl2d, even = compute).

## 3 Dec afternoon — the port's overlay screens on deko3d: the HD menus are the Switch's own now (NRO 5f85ebf0, DEPLOYED)

User: "port everything except the prizes". Done:

- **The screens themselves** (the PC's window.c "redraw" overlay block, compiled unchanged): layout_screen.c,
  save/cine/day/room/mod/select/ds_select_pages/shop/camp/overhaul_camp/camp_look/mod_faces/movie_pause/
  modern_pause/kh2_seq -- all in port/switch/CMakeLists.txt now. Their SDL lands in the new
  **screens_deko3d.cpp**: a deko3d-backed SDL renderer whose every call records into the present's
  own frame list, between the picture's draw and the submit (khdays_present_one_gpu calls
  khdays_screens_overlay; one list and one fence cover both). One vertex/fragment pair
  (shaders/overlay.vert|frag.glsl, gen-dksh as the present's): a quad in clip space, its texture
  place and modulated colour, the mods baked into vertex colours; blend per draw (dk::BlendState,
  composed customs mapped); clip = scissor; logical presentation letterboxed CPU-side; render
  targets = the screens' composed cards (every texture made UsageRender); RenderGeometry expanded
  CPU-side; RenderClear a full-target quad (dkCmdBufClear leaks). Textures: images in growable
  blocks (khdays_nx_make_block), 96 descriptor slots, uploads through a 3x24 MB staging keyed to
  the present's fence cycle; vertices in a 3x8 MB arena the same cycle covers. PerFrameCmdSize
  0x10000 -> 0x20000. **The two readbacks take NULL** (the enemy viewer's page, the shop's takeover
  snapshot: the call sites' own fallbacks, one log line) -- a target readback is a later task.
  khdays_gfx_render_shop stays a stub (host_stubs.c): the shop draws the CPU-composed DS screens
  without the HD-tiles card.
- **The switch-off**: the SD flag `sdmc:/switch/khdays/noscreens` (the dslayout/twoscreens pattern,
  looked for once) turns the overlays off without a rebuild. The log says "screens: up" at the first
  pass, "screens: N of M passes drew, ..." every 120 passes, and each refusal once.
- **host_stubs.c**: the camp/shop Q&A stubs are gone (the real screens answer onescreen.c now);
  kept: the pad icons, movie_subtitles; added: khdays_settings_is_open (0), khdays_devices_sdl_button
  (INVALID). modern_pause.c now owns the game-pause publishers -- the KH2 pause PICTURE is still
  unproven (modern_pause gates on it; the DS pause keeps drawing if it says not ready).
- **window_switch.c**: khdays_present_one_picture() (one_screen_on, gpu_present.c's question), and
  khdays_cine_screen_buttons each window-thread pass (the PC event loop's).
- **The SDL shim** (include/SDL3/SDL.h) grew the whole renderer/surface/event surface the screens
  name; sdl3_shim.c's dormant texture stubs moved into screens_deko3d.cpp. room_screen's static
  `signal` renamed `ping_bars` (the toolchain's signal() clash). png_io.h gained extern "C" guards
  (the C++ facade mangled its names).
- **The pack's data**: stage-switch-mods.py stages the HD PACK's layouts/fonts/graphics as
  "HD PACK" (prize.pak.z left out by name); the card already held a full manual copy -- the prizes
  (days-mods/kh2-prizes.txt + graphics/mo/prize.pak.z) REMOVED from the card per the user's ask.
  fonts.cpp/models.cpp/kh2_corridors etc. were already in the NRO; the HD menus' pieces now read.
- **Build**: tls-check PASS, dksh-check PASS (60 modules), bindings-check PASS (7 stages). Card:
  khdays.nro = 5f85ebf0 (backup khdays.nro.bak-16e31e25, the last gl2d build), present.log -> prev62.
- **Next**: the user plays. Watch: "screens: up" and the 120-pass line; the title, camp (story and
  mission), save list, Moogle shop, day card, character select by eye. If a menu looks wrong:
  `touch noscreens` on the card to go back to the DS menus, and bring the log. The KH2 pause picture
  and the shop's HD-tiles card are the two known-not-drawn pieces.

## 3 Dec 14:35 — the 5f85ebf0 run's crash found and fixed: devices_switch's NULL profile (NRO c6f6d8e5, DEPLOYED)

- The user's 14:10 run of the screens build died ~3 s into the intro (present.log 42 lines, the last
  "frame 180, scene 1"). Atmosphere's report (archived as `crash-reports-1203/01796307039_*`): data
  abort, fault address 0x4, and the stack symbolizes clean on the matching ELF (the card NRO's md5
  equals the tree's build): **`khdays_movie_pause_draw+0x48` ← `khdays_screens_overlay` ←
  `khdays_present_one_gpu` ← the window thread**. The faulting pair: `bl khdays_devices_profile;
  ldr w0, [x0, #0x4]` — profile NULL, `->language` read.
- **Root cause**: `devices_switch.c` returned NULL ("no bindings to show"), written when only
  guarded icon code could reach it. The ported screens read the profile the way the PC's window.c
  does, unguarded: movie_pause/modern_pause's `->language`, modern_pause's `->video.one_screen`,
  layout_screen's input columns, room_screen's pad column. movie_pause_draw runs every present
  (the overlay's pause look), so the first run past the title hit it.
- **The fix**: `devices_switch.c` now owns a REAL static `KhdaysProfile` — every input slot
  `KHDAYS_NO_INPUT` (the prompts stay the DS's own words, as the NULL intended), `language` from
  `khdays_settings_game_language()` (the same source the game's own text reads), `video.one_screen`
  from `!two_screens`. Filled by `khdays_devices_switch_init()`, called in `khdays_host_start` right
  after the settings load, so the profile is complete before the game thread (reaction_command)
  or the window thread (the screens) first reads it — no lazy-init race.
- Swept the same class in the other stubs: `pad_icon_name`/`pad_input_name` (only called for a bound
  input, and there are none), `khdays_pad_icon_png` (layout_screen checks NULL),
  `khdays_gfx_render_shop` (the shop's own fallback), `khdays_devices_sdl_button` (INVALID →
  room_screen's is_pad false) — all safe.
- Gates before the card: tls-check PASS, dksh-check PASS (60 modules), bindings-check PASS; the six
  offline selftests PASS (frame_diff, element_diff, stack_diff, layer_diff, sprite_diff,
  band_exactness). The dumps-1203-box/fault replays REFUSE (capture-format reasons, not failures).
- Card: khdays.nro = **c6f6d8e5** (backup khdays.nro.bak-5f85ebf0, the crashed build),
  present.log.prev63 = the 14:10 crash session. **Next run = the acceptance test again**: title
  clean, the HD menus by eye (camp, save list, day card), no crash; `noscreens` still turns the
  overlays off.

## 3 Dec 15:20 — the save-load crash decoded and fixed: the overlay pair's SASS shared one code slot (NRO 3df4bb0e, DEPLOYED)

- Filippo's two runs of c6f6d8e5 (14:22 and 14:31, the SD back after both) closed the game at the
  **save load, at the day card's first frames** -- the first screen that ever drew through
  screens_deko3d.cpp ("one screen: frame 1413, day-counter"; the stderr's only screens summary:
  "2 of 120 passes drew, 20 draws (20 quads)", then the fault). Atmosphere reports
  `crash-reports-1203/01796307764_*` and `01796308283_*` (identical sizes; the 14:22 log pair
  pulled too): **User Break** (`svcBreak` reason 0), PC `svcBreak+0`, the stack
  `khdays_present_one_gpu -> dkQueueAcquireImage -> dk::detail::RaiseError -> libnx diagAbort` --
  the port refusing a queue in error state, exactly as designed. The queue's own error lines are
  the stderr tail of both sessions (workspace `logs/sd-1203/`):
  `[deko3d] Queue (0) entered error state ... GPU method error (irq 0x00200000) [b197:585] = 0x00000000`.
- **The method decoded**: `0x585` is `VertexEndGl` (`engine_3d.def:531`), and nobody in the port
  or the library writes it -- except **draw.mme:33**, the draw macro's own draw kickoff
  (`VertexEndGl'0 to addr'mem`). So the engine rejected the kickoff write of an overlay draw:
  the queue is the PRESENT queue (id 0; compose is id 1 from the 29-Nov fault), the fault is at
  the first overlay draw of the session, and what is invalid at a kickoff is the program state:
  **the engine loads a stage's program lazily at the first draw that uses it.**
- **Root cause**: screens_deko3d.cpp's `load_shader` put BOTH dksh modules' code at
  `pool_code` offset 0 and made both `dk::Shader`s with `dk::ShaderMaker{backend.pool_code, 0}`
  -- the vertex's SASS loaded first, the fragment's memcpy then **overwrote it at the same
  offset**. Both shader objects pointed at the same bytes (the fragment's). The vertex stage's
  program load at the day card's first overlay draw read fragment-typed SASS for a vertex slot,
  the engine rejected the program at the kickoff, and the method error landed on the macro's own
  VertexEndGl write. The title and the DS load menu never faulted because no facade screen had
  drawn yet (the title's pictures are the onescreen composer's own mod support; the save list is
  the DS's own menu) -- the day card was the first facade draw ever.
- The proof the rest is innocent: `logs/present-1203-affinediag.log` (this morning's gl2d build,
  hd_zcull=on) ran the day card AND the camp's 2414-poly frames clean on the same queue; zcull
  and native3d were never the variable.
- **The fix**: `load_shader` now takes `uint32_t &code_offset`, copies each module's code at its
  own offset and advances it by `code_sz` rounded up to `DK_SHADER_CODE_ALIGNMENT` (0x100) --
  verbatim the proven shape of `present_deko3d.cpp:388` (which loads three modules that way).
  The pair is 512 + 768 bytes in a 256 KB code block.
- Gates: tls-check PASS (263 sites), dksh-check PASS (60 modules), bindings-check PASS
  (7 stages); build green (`scripts/build-switch.sh`, incremental).
- Card: khdays.nro = **3df4bb0e** (md5 3df4bb0e461e97480570ab17701fe10f, verified both sides),
  present.log.prev64 = the 14:31 crash session's present.log (the 14:22/14:31 sessions and
  stderrs also live in the workspace `logs/sd-1203/`). NOTE: **c6f6d8e5 was not preserved** -- the
  deploy's backup copy raced the overwrite (the tool ran the copies concurrently), so the
  bak-c6f6d8e5 file held the new bytes and was removed; nothing of value lost, c6f6d8e5 faulted at
  every save load. The real fallbacks are md5-verified intact: `khdays.nro.bak-5f85ebf0` (the
  screens build before the NULL-profile fix) and `khdays.nro.bak-16e31e25` (the last gl2d build).
- **Next run**: load the save again. The day card should draw through the facade and the game
  should live past it; then the acceptance list as before (title, camp story and mission, save
  list, Moogle shop, day card, character select). If a menu looks wrong: `touch noscreens` on
  the card goes back to the DS menus, and bring the log. The KH2 pause picture and the shop's
  HD-tiles card remain the two known-not-drawn pieces.

## 3 Dec 15:50 — the 3df4bb0e run: the save-load crash DEAD; a silent field close instead (NRO c1e25abe, DEPLOYED)

- Filippo's 15:31 run of 3df4bb0e: **the day card drew through the facade** -- "screens: 21 of
  120 passes drew, 201 draws (201 quads)", zero `[deko3d]` lines, gpfifo health lines all
  0-retry -- and the game went ON: scene 5 -> 2 (the field), Roxas running, model pose/cloth/skin
  every frame, ~10 s of healthy play (the last logged second: 403 ms running, longest wait
  18.5 ms). **The [b197:585] killer of the 14:22/14:31 runs is dead.** Sessions preserved in
  `logs/sd-1203/` (session/stderr 153130 + present.log; the card's copy is present.log.prev65).
- Filippo's report decomposes into three things:
  - **"The days word disappeared"** -- the KNOWN morning bug, not new: the 09:05 entry's
    "day card: only '11', the DAY banner missing" (the ui-hud "defeated by version/scale"
    family). The facade's card drew (the session even logged "day card: day 11 to 11, its title
    shown"); the missing banner is the standing 2D campaign's subject, unchanged by the fix.
  - **"Everything was flashing"** -- the scene 5->2 transition, where the game thread stalled
    637/623/345/239 ms loading the field (session f1415-f1526). NOT a facade state leak: the
    picture pass rebinds its complete state every frame (present_deko3d.cpp:930-938, its
    bindColorState disables blending whatever the overlay left; the static lists only bind the
    swapchain targets). Needs a screenshot to judge beyond the stalls.
  - **"Then it closed the app"** -- a SILENT death: the logs stop mid-second (f2018, 33.8 s in),
    **no Atmosphere report** (the newest is still the 14:31 pair), **no erpt** (the three
    atmosphere/erpt_reports files at 15:30/15:31 predate the 15:31:30 session and belong to other
    apps -- sphaira et al.), no `[deko3d]` line, and every one of the port's stop paths leaves a
    flushed stderr line -- `khdays_hal_unimplemented`/`abi_gap` (fprintf+fflush), `diag.c`'s
    exit(12) pair (fprintf+fflush), `leave_when_asked` (commits first), `OS_ResetSystem`
    (fprintf+fflush), the hang_trap (logs, then a report-writing crash) -- EXCEPT ONE:
    **`khdays_context_started`'s exit(3) (context_switch.c:67) -- "an entry must never return:
    stop the process at once" -- which said nothing.** An entry coming back = the one stop with
    no report and no line; an hbmenu-process exit is also invisible to erpt, so the whole death
    matched. This is the port's long-standing intermittent class (Nov 30 02:05, Dec 1 18:59, the
  Dec 2 20:46 hbl pairs, the Dec 2 00:25 silent one; 24 Nov's note ties the field's start to
  thread churn).
- **The arming (the only code change):** `khdays_context_started` now prints
  `khdays-native: a context entry returned (entry %p, context %p): stopping` (stderr, flushed)
  before its exit(3). The entry's address names the context that came back against the ELF --
  the game's main, a DS thread's entry, or the boot after a reset. A future silent death now
  splits cleanly: **the line present = ours, and it names who returned; the line absent = the
  host's kill** (hbmenu/hbl), which is precisely the fact the class-B hunt has needed.
- Gates: tls-check PASS (263 sites), dksh-check PASS (60 modules), bindings-check PASS
  (7 stages); build green.
- Card: khdays.nro = **c1e25abe** (md5 c1e25abeedf8b6eeb8748075603065c9, verified with a single
  sequential backup->copy->md5 chain -- the 15:20 deploy's backup raced when the tool ran the
  commands concurrently; this one cannot), backup khdays.nro.bak-3df4bb0e (the working fix
  build), present.log.prev65 = the 15:32 session.
- **Next run**: play to the field again. If the app closes silently, bring the card: the stderr
  tail either names the returned entry (decode it against the matching ELF) or says the host did
  it. The day banner and the Saïx box stay the 2D campaign's open items; the KH2 pause picture
  and the shop's HD-tiles card remain the facade's two known-not-drawn pieces.

## 3 Dec 19:56 — the c1e25abe run: the same silent field close, and the armed line ABSENT

- Filippo's 19:56:19 run of c1e25abe: title, save load, the facade's day card ("day 11 to 11, its
  title shown"), scene 5 -> 2 at f1736 with the field's 621/625 ms loading stalls, then ~8 s of
  field play; the logs stop at **f2340 (39.0 s)**, mid-line in the session log. Zero `[deko3d]`
  errors (gpfifo lines all 0-retry), **no Atmosphere crash report**, and **no
  `khdays-native: a context entry returned` line** in the stderr.
- By the 15:50 arming that means **our exit(3) did not fire: the stop was not a returned context
  entry.** Every other port stop path also leaves a flushed line, so the kill came from outside the
  port's own stop paths (host/hbl or the OS) -- the class-B silent death, now reproduced twice in a
  row at the field (f2018 at 15:33, f2340 now), ~8-10 s after the scene 5 -> 2 load.
- erpt: `fbf72ef8` (19:56:52, in-session) is category **sphaira**, 2520-0000, running app
  058228c2a9037000 -- the same pair as 15:31's `9c576246`; `67a922ad` (19:56:16) predates the
  session. Not a game report; meaning of sphaira's 2520-0000 still unknown.
- The stall lines' "0 MB of memory free" reads 0 from the title on (both sessions), so it is not
  evidence of exhaustion by itself.
- Logs preserved in `logs/sd-1203/` (session/stderr 195619, stdout-195619.log, present-195619.log).
- **A/B armed (20:01)**: Filippo suspects the new menu mods (the facade). The 19:56 log shows the
  facade live in the field too ("71 of 120 passes drew"). `noscreens` touched on the card, same
  NRO c1e25abe. Next run: play to the field and stay >60 s. Still closes = the facade is cleared
  (the class-B death predates it: Nov 30, Dec 1, Dec 2); no close = the facade's field passes are
  the suspect, bisect inside screens_deko3d.cpp next. Remove `noscreens` afterwards either way.

## 3 Dec 20:43 — the noscreens A/B: the facade is cleared; the "silent" close is the OS's GPU-fault kill (documented), and the fault is a NULL read on the compose queue

Evidence: `logs/sd-1203/` — `session-20261203-204305.log`, `stderr-20261203-204305.log`, `stdout-204305.log`,
`present-204305.log` (lines 1–1393 are the 19:56 session, already saved as `present-195619.log`), the five
`erpt-*.log` files (raw, from `atmosphere/erpt_reports/`) and `erpt-reports-parsed.log` (their decode). The
card-wide table below is from every `stderr-*.log` still on the card.

- **The A/B's answer first: the flag was honoured, and the game died all the same.** stderr line 54
  `screens: the overlay menus asked off by the SD flag noscreens` (present.log:1440); nothing of the facade came
  up, nothing of it drew. Title -> save -> the day card (`scene 1 -> 5`, 26.2 s f1560) -> `scene 5 -> 2` at
  29.896 s f1786 -> the field's 625/600 ms stalls -> ~10 s of field -> the logs stop at **40.133 s (session
  f2398, cut mid-line; stderr `frame 2400`, mtime 20:43:46)**. Same shape as 15:31 (f2018, 33.8 s) and 19:56
  (f2340, 39.0 s). **The facade is not the cause**; no bisect inside screens_deko3d.cpp is due.
- **Two claims of the 15:50 and 19:56 sections are withdrawn: all three deaths DID leave a `[deko3d]` fault
  block, and DID leave an erpt report about the game.** The block is in `stderr-*.log`, not in stdout's
  gpfifo lines (those count retries, not faults -- the 19:56 read looked only there). The report is the
  3917-byte `atmosphere/erpt_reports/*` file written in the fault's second; the 3765-byte pair beside it
  is the launcher's (`nn.olsc.EventHandler`, 2123-0011, in every session ~15 s into the app's life, before the
  session log's first line; each Sphaira launch is a reboot, `ElapsedTimeSincePowerOn` 60/68/63 s), which the
  15:50 read took for the whole trio.
- **The fault, to the word, 3/3 (15:31 / 19:56 / 20:43):** `[deko3d] Queue (1) entered error state ... info32:
  31, status 65535 ... GPU page fault (info 0x00001040), Address: 0x0000000000, Access type: Read`, then
  `gpu2d: the GPU's queue is in deko3d's error state ... the CPU composes the 2D from now on`. Queue (1) is
  compose2d's own queue (the `hd_2d_gl` raster backend's). It lands 4.3-5.3 s after `scene 5 -> 2` -- 15:31:
  between f1620 and f1680 (~28 s); 19:56: f1980-f2040 (~33.5 s); 20:43: f2040-f2100, **35.0 s** (erpt's
  OccurrenceTimestamp 20:43:40 = session 35.0 s) -- always on the same lines: `hd: the GPU's replacement
  graphics now 128 MB` -> `gpu3d: hd_3d_ds_decode` -> `native3d: hd_3d_once: replacement 21 (1024x1024) /
  22` -> `gpu3d: hd_3d_cache` -> `one screen: frame N, field [hud mission-panel information-mod]` -> the
  fault. (The "now 128 MB" line is in every session since 29 Nov -- the field's normal HD heap growth, not
  the trigger by itself.)

- **The kill is the OS's, on a timer, and deko3d's own manual says so.** Primer (`~/.local/share/deko3d-ref/
  Primer.md:408`): *"Even though deko3d can recover from GPU errors, the operating system seems to be
  programmed to kill processes that have crashed the GPU a few seconds afterwards. Currently it is not known
  if this behavior of the OS can be disabled ... a few seconds of grace are available."* The card agrees,
  **11 of 11**: every queue-1 fault since 29 Nov whose run went on is followed by the last
  `khdays-native: frame` line exactly **+360 frames** later (the lines' granularity is 60, so 5-7 s at
  60 fps; wall-clock 5.2-6.5 s: fault 20:43:40, last write 20:43:46) -- 1 Dec 21:52/22:00/22:21/23:36 (method
  errors, irq 0x10), 2 Dec 00:10, 3 Dec 00:25/00:36/08:21 (page faults 0x700/0x400/0xa00 at the title), and
  the three field deaths. The 29 Nov 20:21 one stops at +189 and is recorded neither as a death nor as a
  quit. No port line, no flush (the session log cut mid-line), no Atmosphere report: a termination is not an
  exception, so `fatal` has nothing to write. The 14:22 and 14:31 deaths differ only in that the port's own
  `svcBreak` on a dead queue (0x367, queue **0**, method error irq 0x200000 -- the overlay pair's shared
  code slot, the 15:20 section) reached the process before the OS's timer did.
- **The erpt report, decoded** (a tag-length-value stream: names `0xA0|len` or `0xD9 len`; values `c2/c3`
  bool, `cc` u8, `ce/d2` u32 big-endian, `d3` u64 big-endian, `c5` array -- `erpt-reports-parsed.log`):
  the three death reports are **`ErrorCode 2520-0000`** (module 520, the GPU driver's) with
  **`GpuErrorChannelId 3, GpuErrorType 0, GpuErrorFaultInfo 4160 (= 0x1040), GpuErrorWriteAccess False,
  GpuErrorFaultAddress 0`** -- deko3d's block, from the kernel's side -- plus `RunningApplicationId
  058228c2a9037000`, `RunningApplicationTitle Kingdom Hearts 358/2 Days`, `ApplicationAliveTime 41/46/46`
  (the app's age at the *fault*: ~11 s before the session log's t=0), `AbortFlag False`, `HasSyslogFlag
  True`. So: **fault -> the OS logs it at once -> ~6 s later it kills the process.** "Category sphaira" is
  only the forwarder's nacp (`AcpApplicationErrorCodeCategory = sphaira`). The 14:31 report is the same
  2520-0000 with `GpuErrorChannelId 2, GpuErrorType 11` (the method error), the port's crash on the same
  second.
- **What this does to the class-B hunt.** The field deaths are neither a returned context entry nor an
  hbl/hbmenu kill -- the armed line was right to stay silent. They are the OS's GPU-fault kill, which no CPU
  fallback outlives: **the "the fault is survivable" claim of 29 Nov 20:21 is withdrawn** -- the port
  survives the fault, the process never survives the minute; `queue_died`'s CPU fallback is a 6-second
  reprieve, not a recovery. From now on a "silent close" reads in one step: the `[deko3d]` block in stderr
  names the fault, the +360 is the OS. The hbl-signature reports (`05e73605...`, `0544faa9...`,
  `058e96aa...`: Nov 30 02:05, Dec 1 18:59, Dec 2 20:46 -- crashes *inside hbl*, other program IDs) remain
  class B's own and are a different thing.
- **The prime suspect for the fault -- in the facade's commit, but not the facade:** 7234e4bd also changed
  `khdays_gl2d_can` (gl2d_switch.c:846) from `elements != 0 -> the compute path` to `elements > 128 -> the
  compute path`. Since 3 Dec 14:28 the **raster gl2d path draws the field's kept elements** (`cap elements
  53-84 ms` in the death second) on compose2d's queue -- the queue that faults. Before that rule it drew
  them never, and the field lived 154 s (3 Dec 10:52/11:10, f9240). A **Read at address 0x0** is a
  descriptor nobody wrote: the elements' `DkResHandle images[8]` (gl2d_switch.c:774) and the per-set
  `dkImageDescriptorInitialize` (:263/:279/:889) -- an element of the field's first mission-panel frame
  naming a set or slot whose descriptor is still zero. gl2d's title-time page faults (00:25/00:36/08:21,
  info 0x700/0x400/0xa00) were this same backend's, fixed by the CB1/stale-page/kd_udiv commits; this is
  its next.
- **Next A/B (one line, no shader work):** put `if (elements != 0u) return 0;` back -- the elements to the
  compute path again -- same save, field, > 60 s. **Lives** -> the raster element path is the faulting
  side; then `hd_2d_dump=on` on the card makes `queue_died` write the faulted compose list
  (`dumpNNN-cmd.bin`, 29 Nov 20:00) and the bound handle names the element. **Dies the same way** -> the
  fault is in the compute path's field elements after all, and the list dump is the next step either way.
  (`hd_2d_gl=off` in settings.ini is the build-free, slower form of the same test.) No dump was written by
  the three deaths: `hd_2d_dump=off` on the card.
- Card: khdays.nro unchanged (**c1e25abe**, md5 re-verified). **`noscreens` removed** with its `._`
  sidecar -- the facade is on again. Nothing committed: this file (and the 19:56 entry) are the working
  tree's; `docs/ROADMAP-30FPS-720P.md` carries a 2-line change from before this entry.

## 3 Dec 21:20 — the fix built and deployed: the field's elements back on the compute path (NRO 833d92fe, DEPLOYED; backup c1e25abe)

- **The change, one rule:** `khdays_gl2d_can` (gl2d_switch.c) refuses element-bearing frames again
  (`elements != 0` goes back to the compute path). The rule of 7234e4bd (14:28, `elements > 128`) is, by
  elimination, what killed the field: the git log names it the one GPU-side change between the last
  field-proven build (16e31e25, 10:25 -- the field 154 s at 10:52 and 11:10) and c1e25abe besides the
  overlay screens, and the 20:43 noscreens run took the screens out and died the same. Element-free
  frames (the title, the menus) stay on the raster path: two days of them without a fault. The field
  goes back to the compose of the morning builds (its elements on the compute path, `hd_2d_quads` as
  before) -- slower than the 14:28 rule meant it to be, and alive: a GPU fault costs the process ~6 s
  later whatever the port does (the 20:43 section), so the rule's speed is bought with the session.
- **What the fix does NOT do: name the address-0 read.** By inspection every storage-buffer slot the
  elements draw declares is bound (bindings-check), every bind's address is non-zero (hd's `make_block`
  makes the new block before destroying the old; `khdays_compose2d_nx_submit` refuses `hd.size == 0`;
  every area has its pages), the sprites' window pass never comes without its colour pass
  (render2d.c:339), and the corner, sprite and element vertex buffers and their index buffers all carry
  real addresses. So the NULL is value-driven inside an element-bearing frame's draws -- the layers
  reading the left-out words, the sprites under `KD_LEFT_OUT`, the elements, the stack over their fold
  -- and the faulted list is what names it: `hd_2d_dump=on` on the card, `dumpNNN-cmd.bin` at the
  fault. The 128-record test rule goes back only after that read.
- **Diagnostics, so the next fault names its draw whatever hd_2d_dump says:** gl2d counts its frame's
  draws by program in `hook_draw` (`khdays_gl2d_describe`: layer draws, sprite passes, element
  records), and `queue_died` logs, before its give-up, `gpu2d: the faulted compose: the raster path
  took e0 and e1` (or `e0`, `e1`, `no engine`)`; elements e0 N, e1 N; the last raster frame: ...`.
- Gates: tls-check PASS (263 sites), dksh-check PASS (60 modules), bindings-check PASS (7 stages); the
  build is clean (no warnings). Card: khdays.nro = **833d92fe** (md5 833d92fee65423e9f8d77b5d735d455c,
  one sequential backup -> copy -> md5 chain; backup khdays.nro.bak-c1e25abe verified), present.log ->
  .prev66 (the 19:56 and 20:43 sessions, both in `logs/sd-1203/`), the stray `._khdays.nro` removed.
- **Next run:** the save, the field, > 60 s (the morning's runs stayed 154 s there). Expected: no
  `[deko3d]` block in stderr, the field's text and HUD drawn by the compute path as on the morning
  builds, the raster path still composing the title and the menus. **Dies the same way anyway** -> the
  fault is not the raster elements': the new `the faulted compose:` line says what the raster took,
  and `hd_2d_dump=on` gives the list. Not committed: this file, the three switch sources and the
  pre-existing ROADMAP change are the working tree's.


## 3 Dec 21:50 — the facade's lost uploads: kept and drained in bands (NRO e9196f6a, DEPLOYED)

- Finishes the Cline session 1796330361794_ep2hd (stopped by its usage limit mid-edit). Its 21:27 run
  of 833d92fe confirmed the gl2d fix (no queue-1 fault, 44 s of field, ended by Filippo) and showed
  the camp's text/command buttons and the Panels grid blank: `screens: a pass's uploads went past
  the 24 MB staging` -- refused uploads were dropped and their pixels freed by the callers.
- The fix (screens_deko3d.cpp): `upload_texture` copies what fits now (`copy_rows`), keeps the rest
  (`defer_upload`, a private copy of the picture) and each pass's start drains the queue in bands
  (`drain_pending`). Added on review: any new upload or destroy of a texture first drops its kept
  picture (`forget_pending`) -- else an older kept picture drained later would copy over a newer one.
  The log's 120-pass line now says how many KB were kept.
- Gates PASS (tls 263, dksh 60, bindings 7); card NRO e9196f6a (md5 e9196f6aad706c9c859d735d60a5781e),
  backup khdays.nro.bak-833d92fe, present.log.prev67 = the 21:27 session (also logs/sd-1203/).
- **Next run**: open the camp and the Panels screen: the text, command buttons and panel icons should
  draw (maybe a frame or two late). Still open: the day card's "DAY" word (data verified correct by
  Cline; needs this run's log + a capture) and the command menu (`hud_probe: defeated by version/scale`).

## 3 Dec 22:45 — the e9196f6a run read: the Menu Overhaul's status page draws its picture but none of the overlay's own pieces (DIAG NRO 1dc23cd7, DEPLOYED)

- The 21:48 screenshot (`sd-1203-2148.jpg`, log `logs/sd-1203-2148-present.log`, session log
  `logs/sd-1203/session-2148.log`, card `present.log.prev68`): the story menu's status page. What shows is
  the PICTURE pass's work only -- the pattern, the chara/deck plates (their four coloured bars are IN the
  atlas piece, checked), Roxas's 3D model. Nothing of `draw_menu_own`: no option list, no MENU pill, no name,
  stat words, numbers, description, prompt. `screens: 120 of 120 passes drew, 128604 quads` (1072 a pass):
  the overlay RECORDS the draws, the screen never shows them. The 21:27 Panels screenshot's visible text is
  the DS upper-screen card (the picture pass's), so no screenshot has ever shown an overlay-drawn piece.
- The 21:27 verdict ("the staging refused the camp's text") was therefore incomplete: with the kept uploads
  (e9196f6a, "82071 KB kept") the camp's pieces are still absent. Not the cause (or not the only one).
- Checked by reading, not found: the overlay shaders (plain texture * colour), the vertex layout, the
  deferral/drain code (sound as read), descriptor count (no "every slot" line), no SDL_Log from the screens
  (load succeeded), no readback/rotation refusals. deko3d's bindRenderTargets has no fragment flush, the
  facade never binds a depth-stencil state -- both open.
- **Diag build 1dc23cd7** (md5 1dc23cd7e9f263566869fdfa0fd9a3ca, backup `khdays.nro.bak-e9196f6a`):
  `screens_deko3d.cpp` -- the first geometry on each texture logs its size/descriptor/rows/first vertex
  (`screens: diag geometry on ...`), and shows that texture's top-left 64x64 OPAQUE along the screen's top
  (k-th at x = 8 + 72k, up to 10): a row of squares at the top = overlay draws reach the screen and what
  the squares hold = what the GPU has of each texture (black/empty = the upload is lost). Every 120 passes:
  `screens: diag textures: N live, M incomplete, pending K`; big uploads: `screens: diag upload WxH rows
  a..b of H`. `overhaul_camp_screen.c`: `camp menu: diag ok/story/font/atlas/glyphs` and the frame's
  scale/offset (SDL_Log -> the card's `logs/stderr-*.log`).
- **Next run**: open the camp's status page, photograph it. (1) No squares at the top: the overlay's draws
  do not reach the framebuffer at all -- suspect the facade's state (depth-stencil / a flush) vs the
  picture's. (2) Squares, black: the textures' pictures never land -- the upload/deferral path. (3) Squares
  with glyphs and pieces: the textures are fine, the pieces are drawn somewhere else (positions/target:
  read the `diag geometry` positions and the frame line).

## 4 Dec 00:05 — the 1dc23cd7 run's verdict: NO overlay draw reaches the screen (DIAG NRO cdb81000, DEPLOYED)

- The 23:29 screenshot (`sd-1203-2329-diag.jpg`, logs in `logs/sd-1203-diag/`, card `present.log.prev69`)
  is the camp's MAIN menu, and pixel-for-pixel the backdrop PICTURE (diffed against camp_backdrop.png:
  only JPEG noise, the MENU pill's edges and the model box differ). The MENU pill, the frame, "munny" are
  all IN camp_backdrop.png -- not overlay draws. So nothing the overlay draws has ever been seen.
- What the diag lines cleared: every texture's picture lands (the deferral drains: `2048x1800 rows
  0..1047` then `1047..1800`; `0 incomplete`, the two "incomplete" 1280x720 / 512x384 are render targets,
  no upload by design); the layout loads (`camp menu: diag ok 1 story 1 ... font 768x102 atlas 2048x1800,
  81 glyphs, 170 pieces, 24 texts`, frame scale 0.667); the font's glyph quads are emitted at sane places
  (`diag geometry on 768x102 ... at 143,177 uv .250,.333 rgba 0 0 0 .70` = the shadow pass); the ROM
  strings were read (no "not read" line). My corner squares showed once per texture only (a flaw in that
  probe: `geom_said` made them a single transient frame) -- hence not in the screenshot.
- Checked and NOT it: the samplers (4 made: nearest/linear x clamp/repeat; `texture_handle` picks
  linear*2+wrap, so linear-clamp gets the repeat sampler -- a wrong wrap mode, harmless here), the
  vertex layout (20-byte vertex, 3 attribs, as the present's own), the shaders (same declarations as
  present.frag), no GPU error lines in the session log, deko3d does no L2 invalidation at submit but the
  present's vertices use the same CpuUncached|GpuCached flags and draw.
- **Diag build cdb81000** (md5 cdb81000f908b060c75ac2e66ddb2b0d, backup `khdays.nro.bak-1dc23cd7`; the
  pre-diag NRO is still `khdays.nro.bak-e9196f6a`): EVERY pass, after the screens, on the framebuffer:
  an opaque WHITE 64x64 square at the top right (the overlay's own white pixel through its own pipeline),
  and up to 8 texture corners (64x64, opaque, the font's among them) along the bottom left.
- **Next run**: any menu screenshot. (1) No white square: the overlay's draws never execute on the GPU --
  the pipeline/state the facade binds (vs the picture's), the vertex buffer's address/slot, or the
  shaders' dksh; then bind the PRESENT's shaders+state for the white quad to split it. (2) White square,
  black corners: the texture path (descriptor set / handles). (3) White square and corners with content:
  the screens' own draws are wrong (places, targets, clip) -- then log every quad's rect for one pass.

## 4 Dec 00:15 — the cdb81000 verdict stands; the CANARY LADDER is deployed (DIAG NRO 7a5b7502)

- The 23:39-23:41 run (screenshots 202612032340xx/2341xxxx, logs `logs/sd-1203-diag3/`, card
  `present.log.prev70`): "there was nothing" -- no white square, again. And now stronger: intervals
  of `screens: 63 of 120 passes drew, 57904 draws (57904 quads)` -- the camp menu screens' own
  draws WERE recorded (load-menu → title → camp-menu in stderr), thousands of quads, plus the
  every-pass white square, and not one pixel of it is on screen. The overlay's whole command
  stream lands in the list and the GPU executes the list (the picture on the same list shows), so
  something about the overlay's draws themselves is inert.
- Static checks this round, all clean: overlay.vert's TGSI is sane (DCL IN[0..2], OUT
  POSITION/GENERIC[0..1], simple MOVs; raw SASS in `build-diag/uam/`), the built dksh is
  byte-identical to a fresh uam run (vert and frag), and deko3d's BindProgram/CodeSegMgr put every
  shader in one device-wide code segment with per-block offsets -- no per-memblock code addressing
  bug. The pre-entry region of overlay.vert's code (the driver's register header at code offset
  0..0x30) differs from present.vert's only in ways its TGSI explains. Eye-diffing 128 bytes of
  Maxwell SASS is a dead end: on-hardware bisection instead.
- **Diag build 7a5b7502** (md5 7a5b7502604326d3bd5e6d8f3e00d522, backup `khdays.nro.bak-7a5b7502`;
  the ladder's arena now stops 4 KB short of each 8 MB slot, that tail is the fixed canary region):
  every pass, at pass end, ALL on the framebuffer:
  - **A** white 64x64 at top right, y 8..72 (the overlay pipeline, the cycling arena) -- as before.
  - **B** same, y 80..144, after rebinding EVERYTHING the pass binds (shaders, rasterizer, color
    write, attribs, buffers, descriptor sets, target) from scratch.
  - **C** same, y 160..224, after `barrier(None, Image|L2Cache)` -- L2 staleness of the arena.
  - **D** same, y 240..304, vertices from a FIXED never-cycled region (last slot's tail).
  - **E** (drawn by present_deko3d after the overlay pass, same list) a copy of the picture's quad,
    top LEFT, y ~0.98..0.62 in clip, on the PRESENT's own shaders/state/vertex buffer.
  - **F** just under E, y ~0.58..0.22, same present state but vertices in the OVERLAY's pool_data
    (the fixed region +2048, no barrier).
- Read any menu screenshot: B but not A → B's fresh rebind fixes it (state clobbered mid-pass);
  C but not A → L2 staleness of the arena; A-D not but E shows → the list after the overlay is fine, overlay
  state; E not → the overlay's recording breaks the whole rest of the list; E shows but F not →
  the overlay's vertex MEMORY path (memblock/address/visibility); D+F vs A/C splits shaders
  (D,F from the same fixed memory: D overlay-shaders, F present-shaders). NOTHING at all, not
  even E, with the picture visible → the framebuffer/swapchain image itself.
- present.log rotation: next free N is 71.

## 4 Dec 00:40 — THE LADDER'S VERDICT: E and F VISIBLE, A-D DEAD → shaders vs vertex format (DIAG NRO d83465d8)

- The 23:58 run (screenshot `sd-1204-0005-ladder.jpg`, `logs/sd-1204-diag4/`, card prev71): the top-LEFT
  of the status page now shows TWO identical stacked miniature panels (pixel-art character + status
  bars) = **E and F both drew**. E = the present's own shaders/state/vertex buffer, drawn AFTER the
  overlay's pass on the same list; F = the same present shaders but vertices in the OVERLAY's own
  pool_data arena, fixed region, NO barrier. So: the list after the overlay is FINE, the framebuffer
  is FINE, the overlay's vertex MEMORY (pool, address, CPU→GPU visibility, no-L2-invalidate) is FINE,
  state-after-overlay is FINE.
- The top-RIGHT (A/B/C/D, the overlay's own shaders + 3-attrib 20-byte vertex format, four variants
  including full rebind, L2 invalidate, fixed memory): all absent -- and their regions still show the
  backdrop pattern's icons (max RGB 36-44), so not even a black/degenerate square landed. A dead
  texture would have painted a black square; the texture path is not it either.
- **Remaining suspects, exactly two:** the overlay's .dksh shaders (the 2 Dec 23:55 "silent
  no-fragment SASS" class) vs the overlay's vertex FORMAT binding (3 attribs, the 4x8-Unorm colour
  attrib, 20-byte stride -- F worked with 2 attribs/16 bytes). Everything else is cleared by
  hardware evidence.
- **Diag build d83465d8** (md5 d83465d80b2535917bb4709bacd505dc, backup `khdays.nro.bak-d83465d8`;
  B/C/D/corners removed, A kept for continuity, fixed region now: G at +512, H's vertices at +1280,
  F at +2048):
  - **A** white square top right, y 8..72 (overlay shaders + overlay format) -- as before.
  - **G** white square top right, y 80..144: the overlay's SHADERS + pool + white texture, but the
    PRESENT's vertex format (2 attribs, 16-byte stride), vertices at the fixed region.
  - **E** (as before) picture copy top left, y ~7..137.
  - **F** (as before) picture copy top left, y ~151..281, overlay arena.
  - **H** picture copy top left, y ~296..426 (clip 0.18..-0.18): the PRESENT's proven shaders, but
    the OVERLAY's vertex format (3 attribs, 20-byte stride, colour 255s), vertices at fixed +1280.
- **Read the next menu screenshot:** G visible + A dead → the 3-attrib/20-byte vertex format binding
  is the killer (fix: rework the overlay's vertex format). G dead + H visible → the overlay's
  shaders are the killer (then diff their control/entry words against present's and fix uam output).
  Both G and H dead → the shaders AND something in the overlay's own bindings both (unlikely).
  G and H both visible → the difference is per-draw state inside the real pass (blend/clip/target
  sequencing), not format or shaders.
- present.log rotation: next free N is 72.

## 4 Dec 01:00 — G dead, H visible: the OVERLAY SHADERS are the killer (DIAG NRO 068f32a1)

- The 00:09 run (screenshot `sd-1204-0009-gh.jpg`, `logs/sd-1204-diag5/`, card prev72): the left column
  shows THREE identical stacked miniature panels = E, F and **H all drew** (row profile repeats with
  period 144 px). So the overlay's 3-attrib/20-byte vertex format binding is INNOCENT — the present's
  shaders draw fine over it. Right column: **G dead** (overlay shaders + present's clean 16-byte
  format), A dead as always, regions still showing the backdrop's icons.
- Static round on the shaders: dksh layout decoded exactly (control 0x100, code at 0x100, entry 0x30,
  the "uam" name string at code+0, real SASS from code+0x80); program headers of all four shaders are
  structurally identical (cb1 0/0, scratch 0, same frag union words) EXCEPT num_gprs: overlay.vert 8,
  overlay.frag 6 vs present.vert/frag 4/4. TGSI of all four is sane and overlay.vert's POSITION path
  is instruction-identical to present.vert's. The shader-pair difference vs present: a 3rd attribute
  (vec4 colour), a 2nd vec4 varying, one MUL in the frag, and the gprs counts. bind_blend checked
  correct (NONE disables blending properly) — the blend state was never the killer.
- Remaining suspects: the overlay shaders' SASS (uam lowering) — OR the overlay's sampler descriptors
  (E/F/H used the present's samplers; A/G/B and all the screens' draws sample through the overlay's).
- **Diag build 068f32a1** (md5 068f32a1a74083c6ae8b30240bac241c, backup `khdays.nro.bak-068f32a1`;
  fixed region map: G +512, M1 +640, M2 +1024, K +1144, H +1280, N +1440, F +2048):
  - **A** white square top right y 8..72 (overlay pair) — dead baseline.
  - **G** white square y 80..144 (overlay pair, present format) — dead baseline.
  - **M1** y 160..224: present.vert + overlay.frag (present format) — dead = overlay.frag guilty.
  - **M2** y 240..304: overlay.vert + present.frag (overlay format) — dead = overlay.vert guilty.
  - **K** y 320..384: the overlay pair with num_gprs patched 8/6→16/16 (loaded as separate dk::Shader
    objects at load time, header word at dksh+0x20) — alive = uam under-declared the register file,
    and the FIX is to patch the headers.
  - **E/F/H** left column picture copies (controls, alive).
  - **N** left column below H (clip y -0.22..-0.58): the present's whole pipeline but the OVERLAY's
    sampler descriptor set bound — dead/garbage = the overlay's samplers are the killer; identical to
    E = samplers innocent, shaders convicted.
- Read: M1/M2 split which shader; K is a direct fix candidate; N clears or convicts the samplers. If
  M1+M2 are BOTH visible, the pair only fails together (linkage/interface) — restructure the
  interface (single varying) next.
- present.log rotation: next free N is 73.

### 4 Dec — ROOT CAUSE of the invisible overlay: a ZEROED colour-write mask (NRO 1af82f4b)
- The 068f32a1 run (logs/sd-1204-diag6): E, F, H, N visible; A, G, M1, M2, K dead (not even a black
  square). N alive = the overlay's samplers innocent. M1/M2/K were invalid anyway (degenerate
  triangles: vertex 2 = 0, 4 = 3; x used `1 - 2*72*c2x`). Overlay dksh decoded: SASS/SPH correct, no cb1.
- **The cause**: the overlay pass bound `cmdbuf.bindColorWriteState({})`. The parameter is the C
  `DkColorWriteState`, so `{}` is `masks = 0`: every colour channel write-disabled. Every draw after
  it (the menus AND the A/G/M/K canaries) ran faultlessly and wrote nothing. E/F/H/N lived because
  the present rebinds its own `color_write`. The "shaders convicted" verdict was wrong: shaders and
  the mask were always bound together.
- Fix: `cmdbuf.bindColorWriteState(dk::ColorWriteState{})` (the C++ wrapper's ctor sets 0xFFFFFFFF).
  Lesson: with deko3d never pass `{}` for a state struct; use the `dk::` C++ type.
- Deployed **1af82f4b** (backup khdays.nro.bak-068f32a1), cmp OK, synced, mods staged; present.log ->
  prev73 (next N 74). Diags still in: expect the white square A (and G) at top right, E/F/H/N top
  left, and the menus drawn. After confirmation: strip the diags and commit.

### 4 Dec 00:45 — colour-write fix CONFIRMED on hardware; diags stripped (NRO 8c4807f0); panel-icons test armed
- 1af82f4b run (logs/sd-1204-fixed): the day card, camp, status and Panels pages all draw. The fix holds.
- All diag code removed: A/G/M1/M2/K, texture/upload logs and corner probes (screens_deko3d.cpp);
  E/F/H/N plus the diag accessors (present_deko3d.cpp, screens_deko3d.h, both reverted to HEAD);
  the "camp menu: diag" lines (overhaul_camp_screen.c, reverted). Deferred uploads and the fix kept.
- Still open: the Panels page's grid shows empty squares, with no placed-panel icons. This is the OLD
  bug (1 Dec 17:10–19:10): the icons are DS 3D quads (Ov025_DrawMenuQuad), not the overlay.
  Its step 1 was never run, so it is armed now: `native3d = off` appended to settings.ini (marked TEST).
  Icons back -> native3d's handling of the grid quads; still missing -> step 2 `gpu3d = off`.
- Deployed **8c4807f0** (backup khdays.nro.bak-1af82f4b), cmp OK, synced; present.log -> prev74.
  REMOVE the `native3d = off` line after the run.

### 4 Dec — the panel-grid icons: ROOT CAUSE by reading (the gpu3d = off test would have lied); fix built (NRO see below)
- Built and DEPLOYED **7d61e786** (backup khdays.nro.bak-8c4807f0; cmp OK, synced; settings.ini untouched,
  `gpu3d = on`). Test: camp menu -> Panels page with placed panels. Look for the log line "gpu2d: engine A
  composed whole with its 3D from layer3d" (once) and the icons in the grid. Rollback = the backup.
- The game DOES emit the icon quads: decomp `Ov025_DrawGridMenu` draws one quad per *active* cell (cursor, 9
  column headers, 8 row headers, 40 cells), so the log's "2 polys" is exactly Potion + Fire. raster3d draws them.
- Why they never reach the card: `onescreen.c camp_cards` sets `lower_whole` + `hide3d_all` -- the 3D must come
  INSIDE engine A's compose. The PC composes engine A non-split and reads the raster targets (`source3d = 2`,
  gfx_render.c `whole_a`). The Switch's compose reads `p->layer3d` (compose2d_deko3d.c `source3d = 1`), and
  display.c `draw_3d_for_next` memsets layer3d whenever WANT_3D is set ("the window draws the 3D itself").
  `gpu3d = off` does NOT clear WANT_3D on the Switch (window_switch.c `khdays_host_frame_wants`), so that run
  would still have shown empty squares and blamed the capture side. Not run; settings.ini untouched.
- Fix (Switch only, mirrors the PC): new want `KHDAYS_WANT_LAYER3D` -- onescreen_switch.c sets it from the
  frame's `composition.lower_whole` (sticky, via `khdays_onescreen_switch_lower_whole`), display.c then runs the
  software 3D into layer3d as without WANT_3D (a 2-poly list: cheap); compose2d_deko3d.c composes engine A
  WHOLE (`KDF_SPLIT` cleared, `KD_MASTER` 0, as gfx_render.c's whole_a) for those frames, `once`/quads/gl2d kept
  off for it; the CPU `compose_engine` the same form. Log once: "gpu2d: engine A composed whole with its 3D from
  layer3d". Expected: the Panels card shows the icons (DS-resolution, 1x inside a 2x compose). First frame of
  the page may lack them (the want reaches the game's thread a VBlank later). Exiting the page: one frame where
  the split compose sees a filled layer3d = the PC's normal path.
- The status page's "Panels" preview is NOT this: `overhaul_camp_screen.c story_panels` draws the overhaul's own
  icons from the game's grid (`v->panel`, `place panels 1436 352 240 384`, 5x8 of 48) while the plate art
  (status_plate.png) has squares only in its lower rows; the icons sit at grid row 0 (cells 0/3/4). Same code on
  the PC: compare there before calling it a bug.

### 4 Dec 00:50 — MESSAGE FOR THE NEXT AGENT: panel-grid icons still missing; native3d cleared; gpu3d = off armed
- Run 00:46 (8c4807f0, `native3d=off` confirmed in the log's settings line; evidence in
  logs/sd-1204-native3doff/): the four screen clones and the test squares are GONE (the strip worked).
  The Panels page's grid (the DS lower screen inside the overhaul's frame) still shows EMPTY squares
  while the list says Potion 1/3 and Fire 1/2 are placed. So **native3d is NOT the cause.**
- Hint: the status page's small "Panels" preview DOES show 3 icons, but in a row ABOVE its grid
  (screenshot s-2026120400484200.jpg). Check whether the overhaul draws that preview itself
  (overhaul_camp_screen.c story_panels / panels_*) and whether its icon y offset is wrong. It may be a
  second, separate bug.
- gpu3d logs: the menu's 3D list is only **2 polys** ("a menu's 3D (2 polys...)"), and raster3d drew
  "2 polys" in one window. A grid with placed icons should be more quads. Check whether the game
  even emits the icon quads (g3d capture / display.c) before blaming the renderer.
- **Armed now: step 2, `gpu3d = off`** — REVERTED at the user's request (00:51): settings.ini is back
  to its original (`gpu3d = on`, no native3d line). The step-2 test is NOT armed; arm it only if Filippo agrees.
  (present.log was rotated to prev75.)
  Icons back -> the Switch GPU 3D path (raster3d / one-screen placement placed_list, a_upper, x3d_at).
  Still missing -> the shared side (capture/list, display.c, g3d) or the overhaul's lower-screen
  framing. Reproduce on the PC build before touching Switch code.
- (If armed later: `gpu3d = off` also turns off hd_graphics.)
- Uncommitted, all green on hardware: the colour-write fix, deferred uploads, Cline's gl2d crash fix,
  the diag strip. Not committed: ask Filippo. Leave docs/ROADMAP typo and the decomp submodule alone.

## 4 Dec — Panels slots: unlocked vs locked squares look the same (OPEN)
- After the layer3d/whole_a fix the icons show. Measured cell brightness (09:45 shot): unlocked rows 0-2 = 16, locked rows 3-7 = 21 (barely different, maybe inverted). Before the fix: all 16.
- Evidence: logs/sd-1204-panels/ (shot, video frames, crops, present.log).
- ARMED on the card (settings.ini backup: settings.ini.bak-0412): hd_2d_dump = capture, hd_2d_quads = off, hd_2d_once = off (new line at the end). present.log rotated to prev76.
- Next: copy the new dumps from the card's logs/, run tools/tests/frame_diff.c on the Panels frame, and inspect engine A's desc (BLDCNT/BLDALPHA, windows, 3D alpha). Suspects: Switch whole_a always sets KDF_FINE (the PC only sets it when the 3D is fine); source3d 1 vs the PC's 2.
- Minor bug: compose2d_deko3d.c submit computes quads_any with the previous submit's whole_a.
- RESTORE after the run: cp settings.ini.bak-0412 settings.ini.

## 4 Dec 10:30 — Panels slots: ROOT CAUSE + fix deployed (fa454dc4, backup .bak-7d61e786)
- Capture (logs/sd-1204-capture, dump008): the game draws the LOCKED slots as 3D grey quads (layer3d 0x1f171515); unlocked slots have no 3D (black BG).
- layer3d is the software 3D's 6-bit DS colour, but whole_a always set KDF_FINE, so the compose read it as 8-bit RGB: ~4x too dark (grey 82 -> 21, near the black 16).
- Fix: whole_a clears KDF_FINE when KDF_BG0_IS_3D (compose2d_deko3d.c write_desc + onescreen_switch.c compose_engine), as gfx_render.c does. Also quads_any now uses this submit's whole_a.
- Card restored: settings.ini from .bak-0412 (capture off). present.log -> prev77.
- To test: Panels page; locked rows should be clearly grey, the icons' colours brighter. Rollback = .bak-7d61e786.

## 4 Dec — the element path root-caused and fixed offline (build 45c1d59f, commit 9bc89cf0)
- **The Saix box's missing draw was an off-by-one, NOT the address-0 fault.** `replay()` indexed
  the shadow's object tables by raw GL2D name (`buffers[vao->vertex_buffer]`) while `gl2d_state.c`
  keeps name N at slot N-1. A sprite/element draw whose VAO was the last used read the NEXT,
  unused (zeroed) slot, resolved its vertex/index buffers to nothing, and drew nothing (the box).
  Layers were immune (they bind the corner buffer directly, never `d->vao`) -- which is exactly why
  element-free frames (title, menus) ran clean while element-bearing frames looked wrong.
- **Defence in depth: no draw may bind a zero address.** New `vao_named`/`buffer_named` convert a
  1-based name to its slot (NULL = none/unused/out of range, never a wild read). Each sprite/
  element draw now skips-and-logs rather than bind zero -- including the window pass whose
  `spr_index` is still 0 (no colour pass before it), which would have made `dkCmdBufBindIdxBuffer`
  bind address 0 and the index fetch READ it. That matches the fault's shape (Read, addr 0).
- **`khdays_gl2d_can` restored to the plan's test rule `elements > 128u`** (render2d.c's stream
  cap): kept elements back on the raster path now the draws are guarded.
- Offline gates PASS (tls-check, dksh-check, bindings-check). Commits 9bc89cf0 (code) + 66eaa6d9
  (SWITCHGL_MIGRATION.md progress). **Offline gate green -> the hardware session is unblocked.**
- **Honest caveat:** the field's address-0 READ was never in the binds, so a residual fault would be
  a NEW signature. That is why the first run arms `hd_2d_dump = on`: clean = the fix holds; a fault
  = `dumpNNN-cmd.bin` names the draw to chase.
- **Deployed to the card:** backup `khdays.nro.bak-fa454dc4`, khdays.nro = 45c1d59f (cmp+md5 OK),
  present.log -> prev78. settings.ini armed: `hd_2d_gl = on`, `hd_2d_dump = on` (diagnostic).
- **NEXT (Filippo, field run >60 s, play to the mission panel / Saïx box):**
  1. If clean -> the box draws and no fault: fix proven. Then arm `hd_2d_gl = ab`, `hd_2d_dump = off`
     and run again for the overdue A/B (raster vs compute, the single measurement Gate 5 is judged on).
  2. If it faults -> the log's `queue_died` summary + `dumpNNN-cmd.bin` name the draw; that is the
     new signature to chase (not this one). Report the fault text + the dump.
  - Safe state if anything is off: `hd_2d_gl = off` (the compute emulation). Rollback NRO = .bak-fa454dc4.
- Left alone (HANDOFF rule): docs/ROADMAP-30FPS-720P.md's stray "did " typo and the
  external/khdays-decomp submodule.

## 4 Dec 12:20 — CORRECTION: the raster elements draw renders UI panels WHITE; elements back on compute
- The 12:09 field run of build 45c1d59f (the element path restored) did NOT crash -- the address-0
  guard + off-by-one fix held, the field mission panel rendered for the first time. BUT the UI
  panels/fills were solid WHITE boxes (the mission panel, the portrait frame, the map panel, the
  item fills) -- see the Switch album shots 20261204120937 / 121000. The title card (120928) is
  CLEAN, and the 3D + all text render fine.
- Diagnosis: the white boxes are the ELEMENTS on the RASTER path (element-bearing frame). It is a
  SEPARATE raster-elements rendering defect (a compositing/palette/blend issue in the fold-atlas
  draw), NOT the off-by-one. The off-by-one is now confirmed CORRECT (gl2d_state.c names are
  1-based: buffer_of/vao_of do `buffers[name - 1]`; hook_draw stores the raw name) and it fixes
  sprites -- which is why the title card is clean and the UI text/sprites all draw.
- The COMPUTE emulation renders the panels correctly. So (commit c6828ebd) `khdays_gl2d_can` keeps
  elements on compute (`elements != 0`) again: correct UI, field renders, no crash. The off-by-one
  fix + the never-bind-zero guard are RETAINED (they fix sprites and killed the address-0 fault).
- Build 3ba88595, deployed (backup .bak-45c1d59f). settings.ini: hd_2d_gl = on, hd_2d_dump = on
  (safety net for the validation run). Left alone: ROADMAP typo + decomp submodule.
- **The perf win is NOT yet claimed.** Re-enabling `elements > 128u` (kept elements on the fast
  raster path) is blocked on fixing the raster-elements WHITE-PANEL bug. That is the next piece of
  real work for Gate 5's second half (heavy-field 2D <=10 ms).
- **NEXT:** run build 3ba88595 to confirm the UI is correct (panels no longer white) and the field
  does not crash. Then hunt the raster-elements white-panels bug (the fold-atlas draw's blend /
  palette / composite) before re-enabling the elements perf rule.

## 4 Dec 13:01 — the white-panels bug is a SPRITE-PALETTE read, and the pause's black box is a logical-fill bug (both fixed offline, NRO 77705747)
- **White panels = the sprite palette read as the BG palette.** `gl2d_elements.frag.glsl`'s indexed path always read
  `pal16(texel & 0xff)` (the BG palette at 0) and pushed sprite-slot texels through `kd_ext_color` with a *layer's*
  kind. But `kd_element_sprites` (compose.h:1205) reads `KD_PAL16(256u + (t & 0xff))` — the sprite/OBJ palette at
  0x200 — and never walks the extended palette. Sprite-slot elements (portrait frame, map panel) got a wrong, often
  white, colour. **Fix:** a sprite-slot early branch (`slot & 0x4u`) reads `pal16(256u + (texel & 0xff))`, skips ext.
  The layer path was already a faithful port (checked every flag against compose.h). A correctness fix matching the
  reference exactly.
- **The pause's black box = `SDL_RenderFillRect(renderer, NULL)` under a 1920x1080 LETTERBOX logical presentation.**
  `NULL` fills only the output's pixel size (1280x720) in *logical* units, so `draw_kh2`'s 50% KH2 shade stopped at
  logical (0,0,1280,720) = window (853,480): the dark top-left went black under the dim while the bright wall stayed
  lit (the 4 Dec pause shot). The panels' black tops were it overlapping them. **Fix:** `fill_logical()` fills the
  logical bounds, dimming the whole scene. Confirmed by pixel scan: pure (0,0,0) box, sharp edge at x=852/y=479, the
  scene behind undimmed — the exact 1280x720-in-1920x1080 signature.
- Two INDEPENDENT bugs (different subsystems), committed separately for clean reverts. Offline gates PASS
  (tls/dksh/bindings, NRO 77705747711ce9870a9c541666051b96). Both correctness, no perf claim yet.
- **NEXT:** deploy and hardware-test both — the mission panel no longer white (needs elements on raster), the pause
  scene uniformly dimmed. Then re-enable `elements > 128u` for the heavy-field <=10 ms win and run `hd_2d_gl = ab`.
- Left alone (HANDOFF rule): ROADMAP's `did ` typo + the external/khdays-decomp submodule.
- **Test build = 81fd76b9** (commits 60fa254d shader + 825108b0 pause + c99009b8 gate `elements > 128u`);
  offline gates PASS. This is the build to hardware-test: mission panel no longer white (elements on raster),
  pause scene uniformly dimmed (logical fill). If the panel is still white, revert c99009b8 (back to compute).

## 4 Dec 14:0x — CORRECTION: the white-panels root cause is a BLEND-vs-ORDER inversion, not the palette (NRO a7517b39, commit 4cf81ad8)
- My earlier sprite-palette fix (60fa254d) did NOT change the bug -- the panels are **direct layer-slot
  elements**, not sprite-slot, so they never took that branch. The real cause, proved algebraically:
  the element records draw **topmost-first** (render2d.c:372) but the fold used `over_premult`
  (One, InvSrcAlpha = src OVER fold) for direct records, so the BOTTOM record rose to the top -- a
  panel's fill swallowed its art. That one inversion yields all three looks: opaque fill -> solid box;
  white fill -> washed-to-white faint map; dark fill -> crystal sunk under black.
- **Fix (gl2d_switch.c:788):** the layer-slot fold now binds `over_cover` (InvDstAlpha, One =
  `fold + (1-a)*src`) for BOTH forms. That is exactly `kd_element_layer_walk`'s `r += through*a*C;
  through *= 1-a`, term-for-term (e0 + (1-a0)e1 + (1-a0)(1-a1)e2 ...), topmost on top. The index
  whole-cover case falls out too (dst.a->1 after an indexed record hides all below = walk's
  `under = c; break`). Removed the now-dead `over_premult`. The frag output, the stack's
  un-premultiply, and the atlas mapping were all checked and are CORRECT (not the bug).
- Compute was already right because it REVERSES its quad order (compose2d_deko3d.c:943-946).
- Offline gates PASS (build a7517b39). elements on raster (`elements > 128u`). DEPLOYED.
- **NEXT:** hardware-validate the mission/map/item panels (real art, no white/black). Then the perf
  win (heavy-field 2D <=10 ms) is claimable and `hd_2d_gl = ab` runs with `hd_2d_dump = off`.

## 4 Dec 15:20 -- THE CAPTURE EXISTS AND IT MOVES THE BUG OUT OF gl2d (no source change, evidence only)
- The capture landed: SD logs/dump000..002 (14:52:18 / 14:52:32 / 14:53:14, build a7517b39, hd_2d_gl = on),
  copied to logs/sd-1204-1452/ with the shots in logs/sd-1204-1453/. dump002 is the broken field frame.
- **The GPU's engine-A picture == the reference compose of the same captured desc+mem** (tools/tests/frame_diff
  on dump002-e0, PASS_EACH forced because hd_2d_once was on; logs/sd-1204-1452/cmp-dump002-e0.png: GPU | host | diff).
  The INFORMATION banner, AREA/WORLD, mission pic, map panel, "Magic / MISSION GAUGE / Items" are all in the
  host's picture too. So the raster composite is NOT mis-blending anything: the panels are IN THE FRAME.
- **Which records (ablation, rows optimisation off):** dropping the three `DIRECT|FINE` records el1/el3/el5
  (slot BG1: a 264x200 "extra" image at 0,0 and two 64x192 command strips) removes every panel; dropping the
  `PICTURE` records (el0, el7-10) changes 93 pixels (the split's picture skip works). These are port/ui/text.c's
  HD-font images of the game's own BG1 text canvas: the game's top-screen BG1 (text, priority 0, map 0xe000)
  still references the Holo-Missions page's cells in its visible window while in the field.
- **Engine B's raster output carries engine A's element art as well** (the host compose of e1's desc has only the
  page's native frames on the wallpaper; the GPU's e1-out adds INFORMATION, Magic/Items, 0/3, X). That is a
  real raster-path defect (cross-engine leak in the fold/stack, to find) -- but it is not what puts the panels
  in the field. Note the e1 GPU output also shows engine A's PICTURE banner, which the split's
  picture skip should drop (the host drops it): the raster frag's KDF_SPLIT+KES_PICTURE early-out is suspect too.
- **layer3d is all zero in every dump** by design (display.c draw_3d_for_next memsets it when the GPU draws the 3D).
  With source3d = 1 the compose treats the 3D as covering nothing, so nothing behind it is hidden. Not the cause
  here (BG1 is priority 0, in FRONT of the 3D) but it means: anything the game leaves on BG2/BG3 shows.
- **History (logs/sheet-02-03.png):** 3 Dec 08:36 the field HUD was RIGHT on the compute path -- INFORMATION
  banner top-left, command list, HP + portrait, minimap top-right. The INFORMATION banner is LEGITIMATE field HUD.
  Every session since 4 Dec 10:41 ran hd_2d_gl = on, so there is NO compute-path field shot from today: the claim
  "compute is correct" is unverified for this state. 13:46 (NRO 3ba88595, gl on) shows the pause menu's help text
  ("Select from the menu.", "Customize panel arrangements...") in the field; 14:53 shows the Holo-Missions page.
  Pattern: whatever menu page was last displayed stays in the field = stale BG1 canvas, after visiting a menu.
- The desc is built by write_desc BEFORE either path (compose2d_deko3d.c:716-760) from p->elements/p->desc2d:
  the same records reach the compute compose (with hd_2d_quads they become over-picture quads). So compute is
  expected to show the same panels in this state. **One boot tells: hd_2d_gl = off, visit the pause menu, close
  it, screenshot the field.** Panels still there -> the bug is in the capture (text.c canvases / describe),
  not in gl2d, and the gl2d work should be judged on the cross-engine leak alone.
- Scratch tools (untracked, logs/): sd-1204-1452/analyze.py (desc flags + element records), cmp.py (GPU vs host
  side by side), raw.py (desc words), logs/sheet.py (album contact sheet). frame_diff refuses this capture for
  two mechanical reasons (hd_2d_once on -> part word PASS_READ; the writer keeps ONE hd.bin a session, so
  dump001/002 have none -- dump000's was lent to them, which is why the HD picture interiors read white).
- NOT DONE: no source edit, no build, no deploy; the SD is untouched (settings still hd_2d_gl = on,
  hd_2d_dump = capture). The pause fill_logical fix (825108b0) is still unverified on hardware: the 14:52:54
  Continue/Skip shot is all black behind the overlay, so it says nothing about the shade.

## 4 Dec 15:35 -- DIAGNOSTIC build b16a0c58 deployed (text_diag, port/ui/text.c); no fix yet
- Native layers composed alone from dump002 (no port elements) show ONLY the real field HUD: the game's BG1 is
  clean. The stale menu page exists only in text.c's HD canvases (engine A canvas `300c4ee4`, 64x192, 74 glyph
  ops, still placed in the field). Ruled out: paged-VRAM NULL reads (pages are static mappings).
- `text_diag()` (one present.log line per placed canvas each time its state moves, looked at once in 20 emits):
  glyph ops live/dead/partial vs the canvas's own pixels, owned characters, visible cells referencing it, VRAM
  bytes unlike its snapshot. Dead/partial ops on a placed canvas = invalidate_draws missed the game's overwrite.
- Also checked: 7234e4bd's real khdays_game_pause_kh2_ready only gates the scene/mission pause (pause.cpp), not
  the field's Holo-Mission menu -- not the regression.
- SD: khdays.nro = b16a0c58 (backup khdays.nro.bak-a7517b39, settings.ini.bak-1531), present.log rotated to
  present.log.prev81, `hd_2d_gl = ab` (raster/compute alternate every 300 frames), `hd_2d_dump = off`.
- **NEXT (one boot):** field -> pause menu (Holo-Missions) -> close -> wait ~20 s in the field (both ab turns)
  -> screenshot. Then read `ui text: text_diag:` lines in present.log: they name the stale canvas and why it is
  placed; the fix goes in text.c's ownership/invalidate path, not gl2d.

### 4 Dec 15:55 -- stale menu panels: cause found, fix d31f36c1 (NRO a69fbe70) deployed, untested
- 15:40 run (logs/sd-1204-1540, local only): the leftovers showed on both the raster turn and the compute turn,
  so gl2d is not the cause. text_diag: dead = 0 everywhere, and the text canvases match VRAM.
- Cause: the Switch passed source3d 1 in the one-screen split form. The GPU 3D leaves layer3d zero (display.c
  draw_3d_for_next), so kd_split read a3 = 0, counted the 3D transparent and showed the menu's leftover BG
  content behind it. The DS's opaque 3D hides that content. The PC passes 0 there (gfx_render.c:1744).
- Fix: source3d 0 for split (compute, gl2d raster, CPU pass with layer3d NULL). Only engine A whole keeps 1.
- To test: open and close the menu in the field, and also the pause menu (shade fix 825108b0 still unverified).

### 4 Dec 16:00 -- d31f36c1 was WRONG (reverted 3ef4204f); gl2d A/B verdict: raster slower; hd_2d_gl = off
- 15:50 run (NRO a69fbe70, logs/sd-1204-1550 local): the leftover panels came back as orange/black
  checkerboards. With the 3D counted opaque the junk still drew, so those pixels are IN FRONT of the 3D:
  the behind-the-3D theory is disproved. SD back on b16a0c58 (the diagnostic build).
- A/B (Gate 5's measurement), GPU's own 2D time: compute 23.6 ms vs raster 36.3 ms (present.log 518/1098);
  15:40 run: 16.2 vs 29.1 ms. The 2D cutscene ran on the raster turn at ~5-12 frames a second (window
  lines: 59-210 ms per compose). SD settings now hd_2d_gl = off (settings.ini.bak-1600 kept).
- Cutscene pause (shot 15:51:17): it is the movie pause (draw_plain), shade 150 over a fully black picture.
  825108b0 changed only the shade's extent; the black behind is a separate, still unexplained issue.
- Stale menu panels: still open. Cause not found.

### 4 Dec: hdcheck diagnostic (29d11038, NRO md5 74b1b48e on SD)
- The overlay after closing Roxas's menu: dump002 shows BG1's map clean (blank or deck cells only), yet el1's
  528x400 HD image holds the panels. `hd_deko3d.c` `check_elements` (KHDAYS_PROFILE, every 150th sync, 24 reports)
  logs `hdcheck` lines: CPU vs GPU texels of each element image >= 64x64.
- Read: `differ` > 0 -> the GPU copy is stale (upload/version bug in hd_deko3d.c); `differ 0` with high cpu ink ->
  the CPU texels are wrong (text.c build_extra / elements.c image recycling).
- 16:06 run (logs/sd-1204-1608): overlay not reproduced; every hdcheck line `differ 0` (GPU copy = CPU texels), so
  the upload path is not the suspect while working. Cutscene pause still: black background (DS pause shown alone,
  KH2 pause picture not ported, host_stubs.c:46), five orange blocks for the title, black box behind "Continue".

### 4 Dec: plan step 4, the wrap cascade (hd_3d_ds_wrap)
- Step 3 skipped: "no second draws" saves only 1.7-1.9 ms (< the DS slim ALU's 5.4 ms), so step 4 first.
- Commit 5d689478: four variants of the lean DS shader (`native3d_ds_lean_{rr,cc}[_early]`) for polygons that
  repeat both ways with no flip (`& (size-1)`) or clamp both ways; keys `KEY_WRAP_REPEAT` 1<<19, `KEY_WRAP_CLAMP` 1<<20.
  SPIR-V ~18% smaller than the generic lean shader. Expected -1 to -1.5 ms.
- Deployed NRO fc93120a (previous: `khdays.nro.bak-hdcheck-74b1b48e`); SD `hd_3d_ds_wrap = ab`, `hd_2d_dump = off`.
- To read: `gpu3d: the GPU's own time ... (hd_3d_ds_wrap ab: on|off)` lines, standing still in a field.
- 4 Dec result (present.log.prev86, field, steady turns): 3D draws on 6.82-6.88 ms vs off 7.92-8.06 ms, i.e. -1.1 ms
  (-14%), no visual faults reported. `hd_3d_ds_wrap` now defaults on; SD set to `on`. Next: plan step 5 (`hd_3d_keep` latch).

### 4 Dec: plan step 5, the hd_3d_keep latch climbs back (c5536787)
- Before: with `hd_3d_keep = off` one heavy frame (>100 ms, or 3 over 60 ms) put the 3D at 1x for the whole session.
- Now at 1x, `1x GPU time x N^2` predicts the cost at N (overestimates: polygon work does not grow); under 40 ms for
  60 frames running puts it back at N. Each trip doubles the frames needed (up to 16x) so an edge scene can't flap.
- Deployed NRO d5d8cac6 (previous `khdays.nro.bak-dswrap-fc93120a`); SD `hd_3d_keep = off`.
- To read: `gpu3d: the 3D at 3x took ..: the 3D at 1x until N quiet frames` in a dialog close-up, then
  `gpu3d: the 3D back at 3x (..)` after returning to the field. Expected numbers: dialog 1x ~23 ms -> 207 predicted
  (stays 1x); field ~1-2 ms -> <20 predicted (climbs back).

### 4 Dec: step 5 seen on hardware; hd_3d_clip_tiles (568a6b36)
- Step 5 log (present.log.prev87): the cutscene tripped at 3x (224 ms, native 1.9, compute 222.1, 1847 polys, all compute
  because of the KH2 clip volumes), went 1x, climbed back later (1x 1.70 ms, 15.3 predicted). User: still stutters at 1x.
  Why: GPU ~47 ms a frame there: 2D compose 31.5 ms at 2x + 3D compute ~20 ms at 1x + picture 7 ms.
- New idea for the clip volumes (item 14's stencil attempt stays closed): per tile, not per pixel. The native renderer
  draws the whole list (volumes left out); raster3d.comp (resume 2) redraws from the rear plane only the tiles a clip
  volume's box touches, with every polygon binned there; a tile is fresh when its first entry is a clip volume
  (`clip_tiles_fit`: volumes first in the list, no non-late sequences or shadow receivers). Each tile is one renderer's
  alone, so the draw order holds. Log: `gpu3d: hd_3d_clip_tiles: N of 300 frames ..., redrawing X% of their tiles`.
- Deployed NRO 704678be (previous `khdays.nro.bak-keep-d5d8cac6`); SD `hd_3d_clip_tiles = ab`, `hd_3d_keep = on` for
  the A/B only (put it back `off` after). Next: the 2D on heavy frames (plan step 6, dynamic scale).

### 4 Dec: hd_3d_clip_tiles A/B result; hd_2d_drop (c7a049a9)
- A/B (present.log.prev88): cutscene composes 196-276 ms each with clip tiles off (3x, keep on) vs 20-47 ms on;
  1.9% of the tiles redrawn; the on turn's compute averaged 16.6 ms over 300 frames (122 clip frames). User: "slightly
  better", no visual faults reported. SD now `hd_3d_clip_tiles = on` (code default still off until visuals confirmed).
- User idea "reuse loaded textures": already done (VRAM pages uploaded only when their version changes, HD pictures
  0.2 ms/0.36 MB a frame, hd_3d_ds_cache keeps decoded DS textures). Loading is ~1 ms of a frame; drawing is the cost.
- hd_2d_drop (plan step 6, 2D side): compose over 20 ms at N 3 frames running (or 50 once) -> 1x; back when
  1x time x the scene's own N/1x ratio (first 1x frame after the drop, capped at N^2) < 16 ms for 60 frames (x2 per
  drop). Logs `gpu2d: the 2D at 2x took ..` / `gpu2d: the 2D back at 2x (..)`; clip frames' own compute time now in the
  `hd_3d_clip_tiles:` line. Deployed NRO 08b496a8 (previous `khdays.nro.bak-cliptiles-704678be`); SD hd_3d_keep off,
  hd_3d_clip_tiles on, hd_2d_drop on.

### 4 Dec 18:30: hd_2d_drop off again (user: unreadable text, flashes)
- Log (logs/sd-1204-1830, present.log.prev89): dialogs' 2D is 26-27 ms at 2x, so hd_2d_drop held them at 1x: the text
  and the box went DS-sized (screenshots there). 3 switches in the log (lines 377, 1143, 1147); the user saw flashes
  (black 4:3 centre, blue side bands): suspected the 2D scale switching under `hd_2d = all`, unproven.
- Clip tiles in play: 9.5-23 ms of compute per clip frame (1.9-3.7% of tiles).
- SD `hd_2d_drop = off`. Text at 3x (`hd_2d_scale = 3`) would cost ~2.25x the 2D (~60 ms in dialogs): not affordable
  with compose2d. The real fix for sharp text: draw the text separately at full resolution over the picture.

### 4 Dec 19:05: hd_2d_scale = 3 test (logs/sd-1204-1904, SD present.log.prev90)
- User: the text is finally sharp ("the real text"), but the speed is a disaster.
- Log: the 2D's own GPU time is 44.8-67.0 ms a frame at 3x (29.8 average over 300 frames; dots pass 5.24), against
  26-31 ms at 2x; whole frame 38-44 ms on the window thread. SD back to `hd_2d_scale = 2`.
- Next candidate: the text overlay. Compose the 2D at 2x without the text elements, then draw the text elements
  (HD font canvases) as quads over the final picture at 3x (see the hd_2d_quads "elements as quads" work).

### 4 Dec 19:24 -- hd_2d_text = on (743afbe8) on hardware: sharp text, cost unchanged
- SD: hd_2d_scale = 2, hd_2d_text = on; log copied to logs/sd-1204-1924/. The log shows
  `gpu2d: the text drawn apart ... 2 x 3072 KB`. Filippo: the 2D cutscene ran fine with sharp text.
- The 2D's own GPU time is 31-32 ms, 19 in a light scene (2x level: 26-31; the 3x 2D was 45-67).
  Pictures a second from the `window: N waits, M presents` lines: 8.7 on average, 13-16 stretches
  (prev89, 2x without the text: 8.6). He felt it slower; the log says it is equal.
- Fix before the deploy: the cover draw in text mode stores A (blend One), not A/255 (8 bits round it away).
- Plan status: steps 4-6 done, 3 skipped (1.7-1.9 ms), and 7 (loading hitches) and 8 (log
  print) are not FPS work. The biggest remaining cost is the 2D compose (~31 ms GPU); hd_2d_gl
  (raster) measured slower (16:00 note).

### 4 Dec 19:36 -- 80affca3 (hd_2d_scale = 1 + hd_2d_text, kh2_pause = off): log logs/sd-1204-1936/ (prev92)
- 1x 2D: 6.5-9.7 ms GPU; the text sharp (shot 193447), the boxes/portraits too soft: back to hd_2d_scale = 2.
- Old DS pause (kh2_pause = off) shown in shot 193508; Filippo calls it broken too (what exactly: open).
- Day card shot 193330: a vertical line under the centre of "DAY 11" (maybe the card's own animation; unconfirmed).
- NEW LEAD, slow until a pause: `window: N frames composed` swings between ~5 ms each (150 a beat) and
  35-66 ms each (90-120 a beat) while the GPU's own work is similar (2D 8.7, 3D 9-23 with clip-tile compute
  10-20 ms); the slow beats show `2D and 3D settle wait 17.3 (3D 15.7)`: the window waits for the GPU, as if
  the pipeline serialized. Pausing brings back the fast state. Not yet explained.
- 19:45 Filippo: keep the old DS pause (kh2_pause = off, the KH2 one kept in code), fix its overlay; the day card's
  HD art should REPLACE the DS card, not lie over it (a button press brings the DS card back; its line not straight).
  Shot 193508 zoomed: the mod's thin continue.png pill sits INSIDE the game's bigger silver-rimmed strip -- the
  game's cells under the picture still show, though pause.cpp emit_pictures leaves out every cell of p.x..p.w,
  p.y..p.h on pv.layer and compose2d passes left_out_cells (compose2d_deko3d.c:1049). So the rim is drawn by
  something else (another layer or sprites): needs an hd_2d_dump = capture frame of the pause to see which.
- 19:50 DEBUG boot set on the SD (settings.ini.bak-1950 = the play settings): hd_2d_quads = off, hd_2d_once = off,
  hd_2d_dump = capture. Ask: a cutscene pause held ~60 s, a day card. Reads: is the rim gone with quads off
  (quads/left-out bug) or not (compose left-out bug); the capture's left-out bits and layers say which.
  The HD PACK and the Overhaul ship the same layouts/pause/*.png (same md5); no HD tiles for etcicon.

### 4 Dec 20:09: the flashes found (597fbeb7) -- logs/sd-1204-2009
- Shots 200459-200502 (opening credits, mv/802.mods): the movie at 2/3 on the right (171x128 at 171,32 = side
  by side), then 4:3 with blue bands. Cause: composition.c's common rule picks upper / lower / side by side
  from `situation.content`, which onescreen.c re-measured every frame (16x12 grid "not all alike") and took
  without a log; fades flipped it. Fix: `steady_content` holds a new value for 30 packages; a scene change takes it at once.
  Not hd_3d_clip_tiles (no clip volumes in a movie). The debug boot's dumps did not catch the pause (taken every 900).
- SD back to the play settings (settings.ini.bak-1950), present.log.prev93; NRO 597fbeb7 (previous khdays.nro.bak-80affca3).

### 4 Dec 20:35: the slow stretches' bottleneck (0a7f8077, NOT yet deployed: SD unplugged)
- logs/sd-1204-1936: slow stretches = window 35-56 ms a picture, its 3D settle wait 15-20 ms, the GPU idle the rest;
  gpu3d `compute 10-17 ms` on top of native ~9 = hd_3d_clip_tiles' raster3d.comp redraw of 2.3-2.7% of the tiles
  (784-2544 entries) at 4x, whenever Roxas's KH2 coat (clip volumes) is on screen. Fast stretches: compute 0.
- New `hd_3d_clip_tiles = skip`: volumes left out, the list all native (log `gpu3d: hd_3d_clip_tiles skip: N of 300`).
  Risk: the world shows through the coat's hem. To deploy: NRO (backup khdays.nro.bak-597fbeb7), settings
  `hd_3d_clip_tiles = skip`.

### 4 Dec 20:50 — the field's real window-thread hog: the KH2 HUD's CPU drawing (3a73a913, deployed)
- Deployed ede8024d earlier (day card SEEN_FRAMES 15, hd_3d_clip_tiles = skip, credits steady_content) — now 3a73a913 on the SD (backup khdays.nro.bak-ede8024d).
- logs/sd-1204-2026: field 24-51 ms a picture, split "sequences" 8.4-18.2 ms. The `seq:` line said 0.01 ms, but
  `seq_now()` is in SECONDS and the log printed it as ms: the HUD's CPU pass was ~10 ms a frame, 30-50 ms per redraw
  (worst 210 ms, output 25 1119x129). Log fixed to real ms.
- Fix: draw_rows() — rows alternate between the window thread and a helper pinned to core 2; each row samples only the
  quads whose box holds it (same texels). Lever `seq_split = on|off` (added to the SD's settings.ini).
- Check next boot: `seq: ... the whole pass X ms each frame` (now real ms) and the hd split "sequences" should halve or better.
- The 0 MB in `stall:` lines is the Switch shim's GlobalMemoryStatusEx returning 0, not real memory pressure.
- Black in-engine cutscene: this boot's logs show no cutscene scene; need his screenshot/time on a boot with it.

## 4 Dec: KH2 HUD on the GPU (7764e291, deployed)
- Bottleneck found (logs/sd-1204-2039): the KH2 HUD's CPU drawing (sequence_switch.c), 85-168 redraws per 300
  frames, window thread 46-62 ms a frame; after a pause the HUD stops redrawing, hence "FPS better after pause".
- `seq_gpu = on` runs kh2_sequence.comp (generated, hd buffer remapped to binding 1) into the HD buffer's places
  after `khdays_hd_nx_sync`; `khdays_hd_nx_fills(id)` tells when a CPU refill wiped a GPU-drawn picture.
  Images whose pictures are not all in the HD buffer stay on the CPU. Log: `seq: the GPU drew ...` every 300 frames.
- Check next boot: that log line, the "sequences" split, and the HUD (portrait, HP bar, command deck, radar) looks right.
  If broken: `seq_gpu = off`.

## 4 Dec: GPU/CPU audit (22332a9b, deployed with 7764e291)
- 20:37 boot: compose always on the GPU ("0 by the CPU instead"); text 3x over 2D at 2x active (hd_2d_text).
- Cores (Horizon gives apps 0-2; 3 is the OS's): game thread alone on 0, waiting 84-97% of each second;
  window + log + SDL on 1; sound + helpers + model imports on 2. Window thread was the limit (HUD 9-24 ms),
  now on the GPU. Next limit: the GPU itself in heavy scenes (2D 22 + 3D 9 + picture 8 ms ~ 30 FPS).
- New `cpu:` line every 5 s: each pinned thread's % of its core. `probe_log = off` stops ~1300 stderr writes a boot.

## 4 Dec 22:50: GPU HUD worked + faster; speckles fixed (24d07c53, deployed, untested)
- logs/sd-1204-2247: `seq: the GPU drew 61-129 pictures / 300 frames, 0 left to the CPU, 0.5-1.2 ms a frame`;
  window split "sequences" 0-1 ms (was 9-24). Screenshots: speckles on the INFORMATION banner, minimap, Attack.
- Cause: kh2_sequence.comp started with only an L2 invalidate; its readonly words come through the texture
  cache (stale last-frame lines). Now Shader|Descriptors|Image|L2 like every pass, plus a barrier between pictures.
- Frame now GPU-bound in the field: 2D 23-29, 3D 9-17 (partly overlapped), picture 6-9 ms; 2D start to picture
  end 42-46 ms. Game thread runs ~40%, waits ~60% (`wait:`). No clock raising (user's rule).
- `cpu:` lines miss the game, window, log and sound threads (pinned first at boot; cause unknown) -- use `wait:` for the game thread.

## 4 Dec (23:10): gpu2d census (51fb07a8), deployed, untested

Measure-first for the 2D (the GPU's biggest cost, 23-29 ms in the field). Compression/shrinking the HD 2D
sheets was ruled out: only 6 sheets (~28 MB) are used and kd_hd_colour already reads a pre-shrunk mip.
The idea on the table is a per-dot temporal reuse (compose at 2x only the DS dots that changed). Two log
lines per engine every 300 composes, no shader change, no lever (cost: one image copy on 2 composes in 300):
- `gpu2d census: engine X's composes, why not reused`: engine_same's first failed test per compose
  (engine A from the 3D-less test). Shows if a page version or a desc region bumps every frame for nothing.
- `gpu2d census: engine X's DS dots`: the `pre` verdict mix (kept / once / nothing / at each place) and,
  of the at-each-place dots, the share whose verdict and first-place colour equal the compose before.
  High (>70%) = per-dot reuse pays; low = the per-pixel cost itself must shrink.
Next: read those lines from the next field boot, then decide.

### 5 Dec (00:50): seqcheck (b0de47f6)
- HUD speckles (Roxas portrait, HUD bar, INFORMATION banner) survived 24d07c53.
- At GPU frame 150 (up to 8 logs) each GPU-drawn HUD picture is redrawn on the CPU and compared:
  `seqcheck: output ... differ N, lost M` + first differing texel (cpu / gpu / undrawn).
  - differ 0: the GPU HUD is right; junk comes from compose2d (once/kept verdicts or HD reads).
  - lost high: GPU writes lost/overwritten (refill or race).
  - other differences: shader/input mismatch (atlas, stale CPU copy of a GPU-drawn face).
- Barrier between HUD dispatches now also invalidates Shader (global data cache).
- Fallback: `seq_gpu = off` in settings.ini gives the CPU HUD (slower) to confirm the source.
- 00:45 boot (logs/sd-1205-0045): every GPU HUD picture differs from the CPU drawing (bar 25: 3322 texels,
  minimap 42: 1488 with cpu bf000000 vs gpu grey, portrait 43: 1294 faint-alpha texels). Drawing code matches,
  so 661eb899 also logs each input (atlas/face/radar) CPU vs HD-buffer copy, flagging GPU-drawn inputs.
- 00:51 boot: all HUD inputs identical CPU vs GPU, yet outputs still differ (portrait 43: same 1275 texels
  both checks, deterministic). d9b2c94a: cache key now includes atlas/radar mask/icons versions (minimap
  atlas 41 refilled 2->3 without a redraw); seqcheck dumps cpu/gpu/words to logs/seqcheck-*.bin.
- 00:57 boot dumps (logs/sd-1205-0057, cmp-*.png): the wrong texels are whole 8x4 warps (the
  8x8 group's two warps) showing another frame's / another picture's drawing. Cause: deko3d sets
  sm_global_caching_enable but no QMD invalidate bits, and dkCmdBufBarrier only sends 3D-engine
  invalidates, so warps read stale L1 copies of the CPU-rewritten program words. 0d87ffb3: deko3d
  patch (PATCHES.md item 4, code mark `khdays patch 5`) sets all six QMD invalidate bits, as
  nouveau does. Affects compose2d/raster3d too: watch gpu2d/gpu3d ms for a cost, and whether the
  INFORMATION banner's DS-dot speckles go as well. Next: seqcheck should say 0 differ everywhere.

### 5 Dec 01:10 — GPU HUD speckles: cache theory disproven, GPU HUD turned off
- Build 0d87ffb3 (deko3d QMD invalidate bits) did NOT fix it: portrait 1077, minimap 1664, bar 497 wrong texels.
- Wrong texels form whole 8x4 warp tiles even where rows are not 32B-aligned -> not L1/L2 staleness; whole warps compute wrong (likely uam CRS-stack/divergence miscompile) or their stores drop.
- All inputs match the CPU copy. CPU HUD is exact and cheap (~0.01 ms/frame).
- SD settings.ini: `seq_gpu = off`, `seq_split = off` (seq_split gave 7-85 ms spikes in prev95). Keep the deko3d patch (harmless).
- To revisit the GPU HUD: try a bigger CRS (dksh crs_sz / per-warp scratch) or flatten the shader's nested break/do-while.
- 01:15 boot (seq_gpu off): speckles gone. Cost = CPU HUD redraws: INFORMATION bar (out 25, 1119x129) 35-80 ms, minimap (out 42, 288x288) 43 ms, each time they redraw -> 40-200 ms hitches.
- Build 0647c2cc: prepare() hoists each quad's words + atlas pic() (2 atomics per quad per texel) out of the texel loop; same maths. seq_split back on (25 vs 43 ms a picture in prev95: it halves, not hurts).
- 01:17 boot (0647c2cc + seq_split): drawing 43 -> 19-30 ms a picture, but the pass still 5-11 ms/frame average, worst 50-125 ms: the minimap redraws ~every 3 frames.
- Build 14b5c95f `seq_async = on`: a core 2 worker draws changed HUD pictures into its own pixels (faces copied under their locks); the window thread copies finished ones in at the next frame's start. The frame never waits; HUD changes show 1-2 frames late. Expect `seq:` "whole pass" ~0.1-1 ms.
- 01:26 boot (seq_async): HUD pass 0.04-0.17 ms/frame (was 5-11), worst ~5 ms (was 50-125); gameplay seconds mostly 29-31 fps. Worker draws take 40-70 ms (HUD 2-3 frames late). Dips left: GPU 2D 37.9 ms/frame in heavy spots; census: "HD pictures" invalidates BOTH engines equally (global hd.changes).
- Build (hd_2d_precise): reuse test = hd.layout (place/move only) + FNV of (image, fills) of the engine's own element records. Assumes refilled (version != 0) pictures are only read via elements. If a 2D picture stops updating, `hd_2d_precise = off`.
- 01:34 boot (hd_2d_precise): engine A "HD pictures" fails 5-64 (was 61-260); engine B (HUD) still 43-150. Busy scene 22-27 fps: GPU-bound, 2D 20-27 + 3D 10-14 + picture 8-10 ms (~40-46 ms/frame).
- Build (seq_every = 3): HUD pictures published at most every 3rd frame -> fewer engine B recomposes.
- NEXT big win: dirty-rectangle compose2d (dispatch only the changed element's box; needs an offset in the generated compose2d GLSL and care with once/quads/fix/text passes). Then the 8-10 ms "picture" pass.

### 6bada494: mod lookups cached (slow motion)
- Game logic dips (25-29 steps/s = slow motion) traced with `scripts/decode-stall.py`: ~60 hitch samples were
  `khdays_models_draw_begin` -> `khdays_mods_find` -> `find_in_mods` -> SD `stat` per mod (9 mods x 4 extensions)
  inside the game's frame. `khdays_mods_find` now caches answers on the Switch (mods are set once at boot).
- Real frame skipping is not possible: the DS game advances one logic step per game frame and the clock already
  runs in real time; slow motion only comes from game-thread frames longer than 33 ms. Remaining hitches: ROM
  reads on the game thread (`read_rom`, the card task), the game's own 3D (`khdays_io_write`, `dma_run`).

### 01869f94: textures_shown memo
- `cap soft3d` (~4.4 ms per game frame on the game thread) is not the software 3D: it is `show_list` ->
  `khdays_textures_shown`, which probed every polygon. Now each (texture, palette) is checked once per list and
  `hd_on()` is read once. Expect `cap soft3d` well under 1 ms in the next log.

### 4e3f3dee: mod lookups from folder listings (log sd-1205-0202 checked)
- 01869f94 worked: `cap soft3d` 4.4 -> 0.05 ms. Logic still 24-29 steps/s in ~40 of ~200 s; game thread ~50%
  busy but single frames of 40-90 ms. Remaining stalls: the game's own 3D (`NNS_G3dDraw` -> `khdays_io_write` ->
  `dma_run`/`g3d_words`), first-time mod lookups (20), ROM file open/read (~33), `ConfigWatch::changed` (4).
- `khdays_mods_find` (Switch) now lists each mod folder once (names lowercased, FAT ignores case) and keeps answers;
  `ConfigWatch::changed` returns false on the Switch. Check mods still load (`models: ... drawn from`).

### mods index thread (log sd-1205-0209 checked)
- 4e3f3dee: logic dips fewer (seconds <=28 steps: 24% -> 18%), mods all load, but first-time `opendir` of up to 9
  mod folders still landed in the game's frame (~30 stall samples).
- Now a thread (core 2, "the mods' index") lists every mod folder at start (~520 folders, `mods: N folders, M names
  indexed` in the session log); after it, an unlisted folder means "missing" with no SD call.

### d36a7c44: mods index thread boot crash fixed
- ab762d16 closed at boot: Atmosphère crash report, Data Abort at 0x88 in newlib `__dirnext` <- `readdir` <- `list_folder` <- `walk_mods` (the index thread).
- Fix: `khdays_switch_sys_list` (switch_sys.c) lists a folder with `fsdevTranslatePath` + `fsFsOpenDirectory`/`fsDirRead`; rom.cpp no longer uses `<dirent.h>`. Folders are known from the entry type, no DT_UNKNOWN guessing.
- Test: boots, mods show, session log has `mods: N folders, M names indexed`.
- Still crashed: the real cause was `std::thread::detach()` throwing `std::system_error` on libnx -> terminate at the first mod lookup. The readdir fault was exit tearing down the SD under the walking thread. Fix 0da91036: `new std::thread(walk_mods)`, never detached or freed. Never call `std::thread::detach()` on the Switch.

### b9ba80b6: hd2d maps changed 1 KB windows only
- Log sd-1205-1226 (0da91036, no crash, index 523 folders/3958 names in 2.6 s): 84 of 120 s at 30 logic steps/s, 22 at 25-29.
- Slow seconds: capture ~8.4 ms per VBlank on the game thread; `c2 hd2d` (khdays_tiles2d_map) 9.4 ms a frame, `cap collect` 4.2, `cap elements` 4.4; model pose 3.0 + skin 3.3 ms.
- Fix: origin.c `khdays_origin_window_changes` (per 1 KB window of a bank); tiles2d.c keeps page bytes and remaps only changed windows (+1 unit back for 64-byte tiles). Profile line `hd2d: N pages mapped whole, M windows alone`.
- Check: c2 hd2d per frame drops; HD 2D tiles still right (no wrong/missing HD sprites).

### c34ff647: game files preloaded into RAM
- Log sd-1205-1249 (b9ba80b6): 84 s at 30 steps, 16 at 25-29. hd2d now maps windows (`hd2d: 0 pages whole, 87 windows`) but a window still costs ~0.75 ms (~23 us a unit): map_units' per-unit lookups are slow; worth profiling.
- Stall samples (381, decode-stall.py): game 3D (NNS_G3dDraw -> khdays_io_write -> dma_run/g3d_words) the most; KH2 model draw (model_parts::draw, play_kh2, Retarget::apply); ROM SD reads (CARDi_ReadRomSyncCore -> fsFileRead) 40; khdays_vram_control_written memmove 11 (copies all banks on any VRAMCNT change).
- Fix: rom.cpp `start_preload` at the end of khdays_rom_init; thread "the ROM's preload" (core 2) mallocs+freads every game file (cap 768 MB), publishes an atomic pointer; read_region serves from it. Session log: `rom: N files, X MB kept in memory in Y s`.

## f406b6fd: sound mods without SD I/O in the frame (log sd-1205-1257, c34ff647)
- ROM preload worked: 1877 files, 249.3 MB in RAM in 14.1 s; SD-read stall samples 40 -> 2.
  Steps/s histogram: 89 s at 30, 22 at 25-29, 4 at 20-24.
- Stalls (352 samples): KH2 models 73, game GX emulation 66, DMA 43, capture 29, svcSendSyncRequest 20.
  svc = SD I/O in the frame: sound mods any_mod_has stat (8), switch_of fopen switches.txt (5),
  hd_fonts load_pair (3), kh2 load_sequence_asset (2).
- Fix: any_mod_has asks the mods index on the Switch; switch_of caches each switches.txt (16 slots).
- GPU: gpu2d 24.6-27.1 ms, native3d 10-11 ms, compute ~3 ms; busy scenes ~38 ms GPU = fluidity
  loss only. BCn would need sampled textures (HD texels are SSBO reads): measure gpu2d with
  hd_graphics off vs on first; only worth it if the gap is large.
- Next: KH2 model cost (Retarget::pose mul, split lambda, clipping, imports in-frame),
  tiles2d per-unit cost (names_of lookup), vram_control_written full copy.

## d265f843 / df6df9b5: real free memory, clip fast path (log sd-1205-1305)
- Memory (fixed metric): 3189 MB total, 2092 free at boot, 1412 after the ROM preload, lowest 1079.
  ~700 MB spare usable, but RAM is not the lever: models already stay loaded (first load ~150 ms,
  once per model per session), hd2d tile work is ~3 ms/s.
- Game-thread phases per second: skin 75 ms, model pose 61, capture 20, cloth 10, model load 3.
- df6df9b5: finish_mod_polygon skips the 5 clip passes for triangles inside every plane (identical
  output, checked on 98k random triangles).

## Plan: GPU skinning (long-term, multi-session)
Today each skinned vertex is placed on the CPU (khdays_split), then every triangle goes through
khdays_g3d_mod_polygon -> record_pre (pre list: shadows, occurrence/ordinal frame matching) +
finish_mod_polygon (clip, viewport) into the list native3d/raster3d draw.
Steps:
1. Upload each mod model's static mesh (positions, normals, weights, joints, uv, colour) once to a
   GPU buffer at load (fits in the ~700 MB spare).
2. Per draw, send only the bone matrices + proj + material light, and a "skinned draw" record into
   the list in place of its triangles (keeps its place in the DS order: draw/occurrence/ordinal).
3. native3d: a vertex shader does skin + proj + light; hardware clipping replaces finish_mod_polygon.
4. Keep the CPU path for gpu3d off, shadows (character_shadow needs positions: keep a coarse CPU
   pass or move shadows too) and the coat clip volumes (clip_owner).
Risks: frame matching for interpolation, translucent sorting, clip volumes, HUD/sky flags.

## df6df9b5 result (log sd-1205-1315)
- Busy seconds (skin > 60 ms): skin 104 -> 95 ms/s; the game logic averages 30 steps/s there (30.0
  3D captures/s); seconds at 30: 74 of 98 (was 70 of 104). Slow motion mostly gone.
- Below 30 fps is now GPU-bound: "the 2D's start to the picture's end" avg 43.9 ms (28.6..51.6):
  2D 16-30 ms, 3D 6-16, picture 8-10, overlap 2-4. ~23 fps shown.
- Next: why compose2d (port/shaders/compose2d.hlsl, shares gfx/compose.h with the CPU) costs
  16-30 ms: per-pixel element loops, HD texels from an SSBO with 4x4 filter taps. Then the picture
  pass (8-10 ms) runs after the 3D with no overlap.
- Game-thread capture work (capture 157 ms/s: cap elements 68, cap collect 63, cap 2d 45) is now
  bigger than skin.

## GPU 2D analysis without a run (logs sd-1205-1257/1305/1315)
- compose2d is 579 KB of code (compose.h inlined); pixels pass ~20 ms, dots pass ~5 ms, at 2x.
- Census in play: engine B's dots ~70% PRE_EACH (full composition per output pixel: HD texels
  need the finer place), engine A often 100%. "kept" (bit 27, the unchanged-2D skip) is always 0%.
  Of the PRE_EACH dots ~50% match the compose before (verdict + first-place colour).
- Options, each needs a hardware run to validate (not done: no test runs requested):
  1. Per-dot reuse: skip PRE_EACH dots whose inputs match the last compose (up to ~50% of the
     pixels pass). Needs a proof that verdict + first colour equal => every place equal (scroll
     fractions, HD tile changes) or a stronger key.
  2. A PRE_HD verdict: the dots pass keeps the winning layer + HD tile; the pixels pass only fetches
     the HD texel instead of rerunning compose.h (changes compose.h, shared with the CPU path).
  3. Split the pixels pass: a tiny shader handles SAME/NOTHING, the big one is dispatched
     indirectly over 8x8 tiles that hold PRE_EACH (its register pressure stops slowing cheap pixels).

## 083a0ca8: hd_2d_reuse (option 1), off by default, on the SD, not run yet
- settings.ini `hd_2d_reuse = on` to test. The dots pass sets bit 2 on a PRE_EACH dot whose verdict,
  3D bits and first colour equal the compose before's; the pixels pass then skips it. Only while the
  engine's out holds the compose alone (hd_2d_text on or no quads, no gl2d, no dump); every 8th compose
  recomposes all dots (REUSE_FULL_EVERY), so a wrongly kept dot is stale 8 frames at most.
- Shader change: `scripts/gen-switch-compute.py --reuse-patch <glsl>` patches the committed GLSL in place
  (regenerating compose2d.comp.glsl from its header gives different code: not done). Params gains
  `nx_flags` after `part` (C struct too).
- What to read in the log: census "kept %" (dots kept), the `hd_2d_reuse:` line, `gpu2d: the GPU's own
  time ... at Nx` (was 25-29 ms in play), the timeline total (was 43.9 ms). Look for: HUD or background
  details lagging/flickering for a moment (then the key is too weak: compare more places).
- Option 3 (split pixels pass) not written: 70-100% of dots are PRE_EACH, so nearly every 8x8 tile still
  goes to the big shader, and warps whose pixels all keep already exit early. Revisit only if reuse makes
  "kept" large and clustered.
- Option 2 (PRE_HD) not written: it changes compose.h (shared with the CPU) and needs dxc (not on the Mac)
  plus hardware runs to prove the winning layer is the same at every place.
- Run sd-1205-1332 (083a0ca8, hd_2d_reuse still off): same as before. GPU timeline 2D 24.8, 3D 13.6,
  picture 9.9, overlap 3.7, total 44.8 ms (~22 fps); logic 30 steps/s in 71 of 101 s (no slow motion).
  hd_2d_reuse now set on on the SD (backup settings.ini.bak-1205-reuseoff); present.log -> prev116.

## Run 1340 (hd_2d_reuse on) and the "examine" slowdowns (commit 6c3e4b60)
- hd_2d_reuse works: GPU 2D 24.8 -> ~11 ms, total ~32-34 ms; normal play 145-150 frames per 5 s (29-30 fps).
- Slow windows (~13-15 fps) are scene/event loads (examine -> dialog, overlays swap, music change,
  `save world reads`). Game-thread hitch stacks there: VRAMCNT remaps (`khdays_vram_control_written`
  copying every bank), `khdays_log` -> fflush -> fsFileWrite (35-61 ms), first font PNG decode,
  UI json / sequence / image file opens (56-86 ms), model load.
- Fixed in 6c3e4b60: remaps move only changed banks (+ banks their windows touch; equal to the old
  way over 4000 random remaps, Mac differential test); on the Switch the session log queues lines in
  RAM and a writer thread writes every 200 ms.
- Next if still slow: preload/cache the UI json, sequence and image files opened during events;
  move model load() off the game thread.
- SD: NRO 6c3e4b60, backup khdays.nro.bak-083a0ca8, present.log -> prev117 (= run 1340).

## Run 1959 (logs/sd-1205-1959): examine slowdowns
- Normal play ~30 fps. Drops at examine points have two causes:
  1. One-time loads on the game thread: UI sequence PNGs (31-99 ms), HD fonts (33-53 ms), model_parts::load (33-63 ms),
     HD buffer growth 64->128->256 MB (~230 ms refill each), first dialog text collect (330 ms).
  2. GPU-bound busy/close-up scenes: 2D 11 + 3D 13-18 + picture 9 = 32-36 ms (~28 fps).
  Also DISPCAPCNT captures force a ~50 ms CPU render (software_3d_off).
- 64aedd7e (deployed): HD buffer starts at 256 MB (64 MB fallback), HD fonts preloaded on the ROM preload thread.
- Still open: preload UI sequence assets, model loads off the game thread, GPU capture path, GPU 3D/picture cost.
- Camp menu (Menu Overhaul), run 1249: Start -> menu took ~1 s; the window thread froze 1.4 s decoding ~100 MB of
  layouts/camp|campstory|campsave|files PNGs, then 82 MB of uploads drained over passes (24 MB staging each).
  60b5d3e2 (deployed): the ROM preload thread pre-decodes them (khdays_camp_preload -> khdays_png_preload, a
  take-once cache in png_io.c; backdrops and kh2_camp.png kept twice since they are read twice). Log line:
  "rom: the camp menu's pictures decoded ahead in N s". The menu's HD Roxas runs cloth physics (~5.9 ms/update,
  p99 51 ms) on the game thread: the menu's remaining steady cost.

### 5 Dec (21:00): the examine prompt's HUD worker below core 2 (389afd96)
- Run 20:25 (`logs/sd-1205-2026/`): the examine prompt is the KH2 INFORMATION/reaction bar, a CPU
  sequence picture (output 25/26/236, 1119x129, 11-18 quads) drawn again 19-88 times per 5 s at
  40-130 ms each on "the HUD's worker" (core 2, 34-54% of it). The game's rate stayed 1.0000 and
  ~28 frames/s were composed, but frame times rose (worst 60-109 ms against 15) and the GPU's 3D
  rose to 11-17 ms there (397 DS polys + shadows through the compute path, `compute 5.8-6.5`).
- The worker shared priority 0x3b with the game's tasks (the cloth ticks `finish_ticks` waits for)
  and the compose helper; Horizon does not time-slice equal priorities. Now it drops to 0x3f and
  yields between rows. `khdays_switch_sys_raise` clamps to 0x3f: the model import's -8 (0x43) had
  always failed with 0xe001, so imports were never lowered.
- Check next run: `priority: the HUD's worker from 0x3b to 0x3f: 0x0`, and `priority: a model's
  import ... 0x0`. If the prompt still drops frames, the next costs are the 3D compute fallback
  (shadows/DS polys) and the 98 ms HUD-panel setup hitches (`Ov002_OpenPanelScreen`, which also
  `stat`s the SD in `kh2_enemies::shell::mod()` on the game thread).
- 1e9f1cbd (deployed with it): the camp menu's window `prepare` (38.6 ms a frame, ~20 fps in the menu;
  the overlay itself is drawn on the GPU by screens_deko3d.cpp, not here) is split into `p decide`,
  `p compose`, `p model`, `p images` in the `phases:` lines. Read them after the next menu visit.

### 6c145285 — core 2 priorities, shop thread off core 1 (deployed)
- Run 20:43: lowering the HUD worker to 0x3f failed (0xe001): 0x3b is the lowest an app may use. Instead
  "the game's tasks" (split.c) and "the compose helper" are raised by 1 above it; the worker keeps its per-row yield.
- Camp menu: prepare was only 0.4 ms; the cost was "an SDL thread" at 29-56% of core 1 = the "shop screens"
  thread (shop/story Panels card CPU compose), next to the window thread. The SDL shim now pins it to core 2.
- Still open: menu overlay uploads past the 24 MB staging (82 MB kept), soft3d runs, scene-6 two-screen CPU compose.

### 4dd420d2 — HUD partial redraws (the examine "?" stutter)
- Run 20:43: output 26 (INFORMATION bar, 1119x129, 11 quads) redrew ~90 times / 300 frames at 40-130 ms each:
  the blinking "?" changes a few quads, the CPU redrew all 144k texels.
- `draw_job` keeps each output's last drawing (Memo); if header words (bar anchors/clear), count and input
  versions match, it redraws only the old+new boxes of changed quads. Self-check: first 16 partial redraws per
  output, then every 64th, are compared to a whole drawing; a difference logs and turns it off for good.
- Watch `seq: partial redraws: X% of the redrawn pictures' texels drawn again` and the `drawing ... ms each` figure.
  If X stays ~100%, header words change too (e.g. text alpha / view): extend the box logic for them.

## Text clears merged per tile row (7c055b51, deployed)
- `khdays_ui_text_memory_clear` and the VRAM write path in `port/ui/text.c` cleared HD text one 8x1 slice at a time;
  each `clear_hd_rect` rescans and splits every glyph op (O(n^2)), costing tens of ms on the game thread during the
  INFORMATION/examine bar. Whole-tile runs in one tile row now clear as one 8-high rectangle. Mac hd_text_test output unchanged.
- SD: NRO = 7c055b51, backup `khdays.nro.bak-4dd420d2`; next present.log rotation = prev123.
- Next run: check `seq: partial redraws`, frames composed per 5 s during the bar, and decode `stall:` lines.

## Examine bar: half-res HUD + GPU findings (fbc9c3b4, deployed; run 21:13 in logs/sd-1205-2114)
- Run 21:13 (7c055b51): during the bar the game thread waits 92% and the window waits on the GPU: per frame
  2D 17-19 ms (9.6 without), 3D ~20 ms, picture ~11.6 ms; 2D start to picture end 42-45 ms (24 without) -> <30 fps.
  2D elements per frame 33 vs 11 ("layer above" 21); 3D compute fallback 1.5 -> 10 ms in some windows.
- The KH2 HUD's native 3D sequences (reaction mark/examine triangle, reticles) are drawn only by raster3d.comp
  (seq_late), per pixel looping every quad of the program (plot_sequence in shaders/raster3d.hlsl).
- `seq_half` (settings.ini, default on): HUD pictures over 100K texels (the 1119x129 bars) drawn one texel per 2x2.
- New log line `gpu3d: raster3d.comp with the HUD's 3D sequences ... in N of 300 frames: X ms each` tells if the
  sequences are the 3D spikes. If yes: pre-render 3D sequence programs on the CPU (sequence_switch.c) and draw them
  natively as textured polygons, or evaluate plot_sequence once per DS dot.

## 5 Dec late: seq_3d, the examine mark drawn once on the CPU (890e6420, deployed)
- raster3d.comp ran only for the HUD's 3D sequences, 18-26 ms GPU a frame while the reaction mark showed.
- Now the worker (sequence_switch.c `draw_3d_job`) draws each changed 3D program at half size (when > 16384
  texels); raster3d_deko3d.c appends the pictures after the programs and sets header words 37-39
  (word offset, width, height). `raster3d.comp.glsl` has a **hand edit** (search `seq_3d`) that samples one
  texel and skips the quad loop: rerunning `gen-switch-compute.py raster3d` drops it, so re-add it.
- `settings.ini` `seq_3d = on|off` (default on). Logs: `seq: 3D sequence program N (WxH, Q quads) ...` once,
  and `seq: the 3D sequences (seq_3d): ...` every 300 frames. Check gpu3d's sequence line drops under ~3 ms.
- d05ce112 (deployed): first seq_3d run (logs/sd-1205-2345) was locked 30 fps but the mark (program 2,
  188x168, 6 quads) looked blocky at 94x84 nearest. Now whole size (SEQ3D_HALF_TEXELS 65536) and the shader
  filters bilinearly on premultiplied colours. CPU draw was ~1-2 ms on the worker at half size (expect ~4x).
- 7a33c67b (deployed): the d05ce112 run (logs/sd-1205-2350) dipped to 122-134 frames/5 s. GPU timeline
  2D 11 + 3D 15-20 + picture 10 = 35-39 ms. The compute ran for ONE polygon (the mark's), which covers nearly
  the whole screen (~1200 tile entries, 3.5-9 ms). `seq_tiles` (default on): build_tiles keeps a sequence
  polygon only on tiles whose corners' projective uv box (s/w, t/w, 1/w linear in x, y) meets the CPU
  picture's visible box (+1 texel). Mac test: a full-screen quad with a 20% box kept 30 of 768 tiles.
  Next check: tile entries and `gpu3d: raster3d.comp with the HUD's 3D sequences` (expect < 1 ms).

## 6 Dec 10:00: seq_tiles worked; dispatch box (22d55676, deployed)
- Run logs/sd-1206-1003 (7a33c67b): in play 148-150 frames/5 s. GPU per frame (avg of 26 timelines): 2D 8.8,
  3D 11.4 (native 9.8 + compute 2.0), picture 8.9, span 28.6 ms. Dips (43-136) are loads (scene 1/5, stall
  samples with ROM reads), not GPU. The ~1040 "tile entries" are just the tile headers: culling works.
- The 2 ms compute left was the launch: one thread per 3x pixel, nearly all returning at once. 22d55676
  dispatches only the box of tiles with work (resumed frames), none if empty; raster3d.comp.glsl's second
  **hand edit**: `_gid = gl_GlobalInvocationID + (Params.unused0, unused1)`. Log: "% of its groups dispatched".
- Next costs: native draws ~8.5, compose2d 7-10 (dots 3.7-5.8), onescreen.comp picture 6-10 (already culled
  with a lean path; no quick win seen). Expect span ~26-27 ms now.

## 7063363a: loading hitches (deployed; previous NRO khdays.nro.bak-22d55676, present.log -> prev128)
- sd-1206-1003 stalls decoded against a rebuilt 7a33c67b ELF (decode-stall.py needs the run's exact ELF).
  Dips: KH2 model loads on the game thread (roxas_b_h, e_rox_hb ~135-190 ms each: meshes 49, pose 20,
  motions 45), hd_fonts::load per glyph metric (string/lock/map; save slots, Ov002 panel menu), one-off SD
  reads of the KH2 HUD assets (portraits, reticles: once a session, left as is), save init at the title.
- Fix: model_parts::load_ahead (models.cpp graphics branch): read_game_model on the game thread, the rest
  (import, cook, finish_load) on the "a model's import" worker; the game's model is drawn meanwhile.
  textures.c add() now takes a writer lock. hd_fonts::load(const char*) memoizes 4 names per thread.
- Check next run: "models: ... built on a worker in N ms (no hitch)" and no "loaded in" lines for them.

### Upstream picks trimmed (0a70ae4a)
- Filippo wanted only the room-heights fix and the stopped-effect fix. Branch reset to 9e4eb632 (the full set is kept on
  local branch `backup-all-upstream-picks`), then cherry-picked upstream ada5b175 (rooms heights) only.
- The stopped-effect fix (0b65fa4f) was skipped: it patches `matrix_step`/`held`, code added by the Hostile Program boss
  commit, so without the bosses there is nothing to fix. No npc/prizes in CMakeLists; gen-nx regenerated.
- Deployed 0a70ae4a; present.log -> prev130, old NRO -> khdays.nro.bak-41d74359.

## Picture split (hd_pic_split), 56007044 -- untested on hardware
- onescreen.comp (the HD picture, 6-10 ms GPU) uses 56 registers for every tile, even the plain ones. Plain
  tiles (no shape, or one shape with no effects/keys/shrink, over2d 0, no animated backdrop) now go to the
  hand-written `port/switch/shaders/onescreen_lean.comp.glsl` (29 registers -> about twice the warps at once);
  the rest to onescreen.comp dispatched (N, N, tiles) over a CPU list (`split_tiles` in onescreen_deko3d.c).
- onescreen.comp.glsl's `_gid` edit is `split_patch` in gen-switch-compute.py (kept on regeneration; or
  `--split-patch <file>` in place).
- `settings.ini` `hd_pic_split = on|off|ab` (default on). The SD has `ab`: the 300-picture log line
  "hd: the GPU's own time for the picture X ms each (hd_pic_split ab: on/off, N% plain tiles)" compares both.
  Watch for wrong text, 3D edges, fog or backdrop on plain tiles; `off` restores the old path.
- SD: NRO backup `khdays.nro.bak-0a70ae4a`.

## HD cutscenes merged (13b6b3a3, 68f858bd) -- untested together with the split
- Cherry-picked from the `hd-cutscenes` worktree (`../khdays-port-hd`); settings conflicts resolved by keeping
  both lists (hd_pic_split's block first, then movies/hd_movie_*). Build PASS.
- SD: 140 videos in `data/cutscenes/` (5.4 GB, never committed); NRO backup `khdays.nro.bak-56007044`.
- FFmpeg is devkitPro's GPL build: see THIRD_PARTY_NOTICES.md before publishing an NRO.
- 6 Dec hardware (present.log.prev128): hd_pic_split works, no faults. Picture off/on: 8.79/7.67 (91% plain),
  9.66/7.44 (63%), ~10.0/9.2-9.7 (52%): 0.3-2 ms saved. The SD now `hd_pic_split = on`, and runs the video build
  (68f858bd); `movies` left at its default (hd).
- 6 Dec: the videos did not play (session log: 'cannot be opened (Protocol not found)'): FFmpeg read 'sdmc:' as a
  protocol. Fixed in 0f7b1c6e (keep_path gives /switch/khdays/...); on the SD, log of the failed run prev129.

## 6 Dec: HD video fixes (6884ce43)
- Stale START: `movie_taps` kept presses from gameplay, so a video opened its pause at once (invisible). Now drained outside videos.
- Pause menu drawn over a video even with `kh2_pause = off`.
- Sound: `follow_sound_end` treated paused time as a stall and moved to the counter clock for good. Now ignored while paused.
- Subtitles drew as a black bar: `screens_deko3d.cpp` cached `blend_known` across passes, but the video draw binds no-blend first. Reset per pass.
- Old log: `present.log.prev130`; NRO backup `khdays.nro.bak-0f7b1c6e`.
- 547d7587: sound stopped after ~0.7 s: `track_room` compared the running `put` total with the wrapped `read` index. Now uses masked write-read. Run log prev131.
- 6 Dec 14:55: video sound and pause confirmed working by Filippo. SD `kh2_pause = on` again (he wants the KH2-look pause in game); backup settings.ini.bak-kh2pause. The video pause has no cursor sounds on the PC either (the game is held, its sound muted).
- 0d281e66: KH2 pause in game showed only the Esc/gear hint: khdays_present_one (CPU present) drew no overlays; now it does. Day card line step: shim flip ignored H|V together (right end unflipped). Run log prev132.

### 6 Dec 15:20: new NRO icon (local only) and the black screen with blue bands (open)
- port/switch/resources/icon.jpg (gitignored, official art): the 358/2 Days logo centred on white; old one kept as
  icon.prev-*.jpg. Deployed (backup khdays.nro.bak-0d281e66, log present.log.prev133).
- User: in 2D "brown box" cutscenes the screen sometimes goes all black with blue side bands, also before the
  pause work. No screenshot in the Album yet; present backdrop is black, so the blue comes from the game picture
  (the DS backdrop colour?). Needs a screenshot + its time to match the session log.
- 15:35 likely cause found (5f785a1e, deployed; backup khdays.nro.bak-26c069dc, log present.log.prev134): the
  bands beside the 4:3 picture are the frame screen's backdrop colour (palette 0, pure blue in those scenes,
  hidden by the layers on the DS). A fade to black with the brightness effect (BLDY) darkened the picture but not
  that colour. `frame_colour()` in onescreen_switch.c now applies BLDY to it (GPU op.backdrop and CPU frame_colour).
  Unverified on hardware: re-check at Twilight Town's Vexen scene. The credits (Album 2026120420050100) keep blue
  bands while not fading: if those should go too, the next step is black bands when the backdrop is hidden.
- 15:35 user: the black + blue bands last ~1 s at every camera cut in real-time cutscenes (not videos). b2fef349
  (deployed, backup khdays.nro.bak-icon-5f785a1e): frame_colour() takes the 3D's clear colour (io3d 0x50,
  alpha bits 16-20) when the frame screen's BG0 is the 3D, shown, cleared opaque; the backdrop only otherwise.
  Unverified: check a camera cut; watch for menus whose sides changed colour (hide3d_all screens with BG0 3D on).

## skin_vertices extracted (1276d78e) -- offline, gates PASS, behavior unchanged
- draw()'s per-vertex skin/place/light loop moved into `skin_vertices(mesh, skin, unskinned, proj, clip, clip_past,
  cull, side_x, side_y, material, lit, unlit_rgb, offset, tex_w, tex_h, from, to)` (models.cpp): the contract the
  GPU skinning kernel matches (neutral vertex + skin matrices in, clip-space `KhdaysG3dClipVertex` + the view sides
  it is past out). The lambda delegates. Extract-function, so a clean revert point.
- GPU skinning (roadmap job 2) is coupled to the DS 3D CPU pipeline: the skinned clip verts feed sort, `g3d_interp`,
  shadows and clip volumes on the CPU, so skinning alone can't pay off until those move (job 3). This function is
  the differential-test reference + the CPU fallback. Measure `skin` (`KHDAYS_PROFILE`, `present.log`) before/after.
- Reviewer's corrections verified in code: the loop blends up to 4 glTF weights and already skips zeros (no CPU
  micro-opt left); "3.5 ms" was an estimate. Branch `wip-gpu-3d`; no SD deploy while videos are tested.

## skin baseline measured (6 Dec hardware, present.log) -- the "before" number for job 2
- Run clean (no faults/crashes); the behavior-neutral extraction held (models render fine). Build gpuskin-2de907bf
  (my 2 commits rebased onto bc232778, the video/bands work), deployed + md5-verified (dcd5ecb1).
- `skin` (KHDAYS_PROFILE): **2.19 ms avg per skinned model** (1.19-4.13 ms, 111 samples); ~106-116 ms CPU/second.
  Game thread runs ~450 ms/sec (waits ~550 ms hitting the 30 fps cap) -> skin is ~22-25% of the active CPU time.
  GPU whole-frame only 6-15 ms: the bottleneck is CPU skinning, which is what job 2 moves to the GPU.
- model pose 1.41 ms each, cloth 0.41 ms each (for comparison). This `skin` number is the A/B baseline: the GPU
  kernel is only worth it if it cuts it. Per-call = per skinned model (2-3 models on screen => 2-3x per frame).

### 6 Dec — Job 6 (read-only): the Vita's in-between-frame vertex pairing, vs our list3d
Extra job 6 of the GPU-3D roadmap: how does the KH-DAYS-VITA port pair 3D vertices between two game
frames, and what does it do when they don't pair? Read only, no code changed. Sources: the 2 Dec
reference (KH-DAYS-VITA docs/resumo_e_proximos_passos.md 0.4.6-0.4.10, already read into HANDOFF
~3254), and our own g3d_interp.c / g3d_interp.h / gpu_present.c.

**The Vita pairs model-by-model** -- each model's drawing matched to the older drawing of the SAME TYPE
with the SAME TEXTURE COORDINATES, the NEAREST candidate. So NOT by draw order and NOT by a model ID.
Particles are skipped (not interpolated); scrolling textures (water/sky) interpolate in position; the
blend fraction comes from the hardware VBlank counter. Their result: "~300 of 300 frames interpolated
each 10 s, 98% of vertices paired." Our references do NOT record their camera-cut/mismatch rule.

**Our list3d pairs in g3d_interp.c:** each newer MODEL DRAWING (a draw + its occurrence) is matched to
the older drawing of the SAME MODEL nearest to it on the view (within a FAR distance) -- "not its place
in the list" (g3d_interp.h). Within a pair, polygons match by `same_key` (texture + palette +
attributes); matched vertices blend at t, and texcoords (7, 8) take the NEWER's.

| How they pair | KH-DAYS-VITA | Ours (list3d / g3d_interp) |
|---|---|---|
| Pairing unit | model drawing, by type | model drawing (draw + occurrence) |
| Match key | same type + same texture coordinates | same model + polygon `same_key` (tex + palette + attr) |
| Tie-break | nearest candidate | nearest drawing on the view (within FAR), nearest pairs first |
| Particles / effects | skipped | skipped (`work->effects` counted out, not interpolated) |
| Scrolling textures | interpolated in position (water/sky) | texcoords snapped to the newer's (not position-interpolated) |
| Blend fraction | hardware VBlank counter | picture clock (`*alpha`, picture_delay from khdays_clock_cycles) |
| Pairs that don't match (camera cut, a model appearing) | not recorded in our references; the requirement is SNAP, not blend | snap: `camera_cut` (rot > 14 deg, or move > 1 not a follow) or `logic_cut` (game cut, screen switch, time backwards) lets the older lists go |
| Pairable-ness metric | 98% of vertices paired | `interp.matched` / `interp.polygons` (polygons placed between, of all), `interp.jumped`, `interp.effects` |

**What this means for jobs 7-8 (the interpolation spike):** our pairing + snap-on-cut machinery ALREADY
exists (g3d_interp + gpu_present's logic_list/logic_cut/camera_cut); job 7 is to expose it on the
Switch window thread behind `frame_interp` and report `interp: X% pairable` from `interp.matched /
interp.polygons`. Two rows to settle before building: (a) confirm the Vita's snap-on-mismatch from their
source (our refs omit it) -- ours already snaps; (b) decide whether scrolling textures should interpolate
in position like the Vita (ours currently snaps texcoords to the newer).

### 6 Dec — the extra jobs 5–8, done (one line each; all behind flags, gates PASS, not deployed)
- **Job 5 `reuse2d` (`257ee07a`, default on):** gated the existing `engine_same` 2D reuse + a `reuse2d: N of M frames
  reused` log. `off` = force the compose (the "if in doubt, compose" A/B). Look for `reuse2d: N of M` (`off` → `0 of M`).
- **Job 6 (`1dd246e3`, read-only):** the Vita's model-by-model pairing vs ours — table above. Two rows open (Vita's
  snap-on-mismatch; scrolling textures in position).
- **Job 7 `frame_interp` (`32dbb735`, data only):** the Switch window thread keeps prev+current `list3d`, pairs with
  `g3d_interp`'s rule, logs `interp: X% pairable`. Discards the blend; draws nothing new. Look for `interp: X% pairable`.
- **Job 8 `present60` (`8299f07f`):** frame doubling — `khdays_present_again()` re-shows the last finished picture on
  each VBlank no new frame came for. Look for the `present:` pacing log reaching 60 with unchanged visuals.
- Session report with the full baseline, the bottleneck pivot and the 16.7 ms budget table: `docs/GPU_ROADMAP_SESSION_REPORT.md` (`e8b2d903`).

### 6 Dec — GPU skinning for mod models: kernel + data layer (increments 1-2 of 3), not run yet
Job card: move the mod models' per-frame CPU skin+clip (`skin_vertices`, `khdays_g3d_clip_polygon`) to a
GPU compute kernel so world swaps become possible. Before number (KHDAYS_PROFILE, :4654): **2.19 ms avg
per skinned model** (1.19-4.13, 111 samples), ~106-116 ms CPU/s, ~22-25% active CPU.
- **Increment 1 (`15943fa6`):** `port/shaders/skin.comp.hlsl` rewritten on ByteAddressBuffer raw reads
  (math untouched, line-by-line vs `skin_vertices`), `cs_main` entry, `[[vk::binding(N,set)]]` pins;
  `skin_cs.h` via glslang (no dxc here; DXIL omitted, documented in the header); uam GLSL via
  `gen-switch-compute.py skin`; `skin.comp` in KHDAYS_GPU_SHADERS. Nothing dispatched it yet.
- **Increment 2 (`f6bc7a46`):** `skin_deko3d.c/.h` — meshes registered at model load (neutral verts +
  indices uploaded once, keyed by the `Mesh*` models keep for the session), each draw's palette + the
  kernel's 528-byte Params blob (offsets = skin.comp.hlsl's header, single source of truth) dispatched in
  the frame's own command buffer. Requests travel game→window thread by list3d serial (sealed at
  `show_list` via `khdays_host_models_shown`; `KhdaysG3dList`/frame package wire formats untouched).
  `[graphics] gpu_skinning` (settings.ini): 0 off (default, byte-for-byte old behaviour), 1 on, 2
  validate. The kernel's own GPU span = the stamps block's 7th/8th timestamps. Every 300 collected
  frames logs `gpu_skinning: N meshes, V vertices, GPU X ms, CPU saved Y ms` (saved is honestly 0.00
  until the skinned draws land). validate diffs the kernel's clip rows (10 floats, 1e-3 + 1e-4 x
  tolerance) and past_sides bytes against the CPU's, logging counts + worst delta.
- Kernel fix in 2: the shininess table reads 32 aligned dwords (Load() reads whole dwords; 128 byte
  loads would have been unaligned). Regenerated skin_cs.h + GLSL after.
- Build: tls-check PASS (301 sites), dksh-check PASS (64 modules), bindings-check PASS, NRO built.
- **Increment 3 (skinned draws) parked until the kernel is hardware-validated** (agreed): the CPU's
  skin+clip output doubles as `pre_verts`, which `g3d_interp` (window thread, fi path) lerps between
  captures and re-clips via `khdays_g3d_finish` per shown frame — so "the CPU skip/clip loop unneeded"
  needs a skinned-draw record (KHDAYS_G3D_SKINNED, keeps draw/occurrence/ordinal for frame matching)
  feeding BOTH native3d (kernel's clip-space rows straight to SV_Position, hardware clipping; a slot
  pair + frame alpha lerped in the vs = the CPU's position lerp exactly) and interpolation. Conservative
  scope agreed: opaque non-shadow non-sky non-clip-owner meshes first; translucent (per-polygon Y-sort),
  shadows (need CPU positions), coat clip volumes and sky depth tricks keep the CPU path.
- **What needs hardware test:** (1) `gpu_skinning = validate` in play: the `gpu_skinning: validate:` line
  must show 0 differing vertices (worst delta under 1.0 x tolerance) — the kernel's skin+light+proj math
  vs the CPU's; (2) `gpu_skinning = on`: no visual change (the CPU still draws), the GPU ms number in
  the `gpu_skinning:` line, no dispatch drops; (3) mod-model-heavy scenes (HD Keyblades installed) for
  the arena sizes (96 MB neutral / 24 MB out) and the `no room` logs.

## 8 Dec: `room_cache` (branch wip-room-cache) — a replaced room read from one file
- The 3-5 s room builds (tt_06_1 file 2613 + meshes 2318 ms) are the card's per-picture work: ~1000 stats/opens
  (import_gltf's find_texture/kbc_beside/png_header_size, add_meshes' .kbc reads) plus the PNGs decoded where
  the .kbc is refused (a BC3 for an opaque or soft cut-out material).
- `settings.ini room_cache = on` (default off): `port/runtime/mods/import_cache.{h,cpp}` keeps the import as
  `<model>.gltf.kmc`: the ImportedModel, every picture's .kbc bytes, the texels of the PNGs add_meshes would decode.
  A hit = one stat + one read, no picture opened. Valid while the model file's name+size+mtime match (or its
  bytes' checksum, the mtime then re-stamped: a staged or Mac-made .kmc). Pictures re-staged beside an unchanged
  .gltf are NOT noticed: rerun the prebuild or delete the .kmc. A blend material's PNG is no longer decoded.
- Prebuild on the Mac: build `tools/room_cache_build.cpp` (header has the command), then
  `scripts/stage-switch-mods.py --room-cache build/room_cache_build [--sd ...]`. Proof: `tools/tests/room_cache_test.cpp`.
- Log lines: `models: <path> read from its .kmc in X ms (room_cache; N pictures' blocks, M pictures' texels)`,
  `... built on a worker in X ms: file ... meshes ... (kbc X, N png Y, mips Z)`, `waited for (room_wait)`, sound `starved`.

## 8 Dec: `gpu_overlap` (branch wip-overlap) — the next frame's GPU work queued behind the picture
- Read of the TT log (sd-1208-2253): the passes are NOT serialized by barriers or CPU waits inside a frame (2D,
  3D, picture and sequence each have their own DkQueue; the picture waits the 2D/3D fences on the GPU). Maxwell
  time-slices the queues, so more 2D/3D overlap gives no time back (hd_serial ab: identical). The serial part is
  ACROSS frames: hd_frame waited the last picture on the CPU (`khdays_onescreen_nx_idle`) before the sequences,
  the HD sync (~0.5 ms), the 2D submit (~0.6) and the 3D submit (~2.8): the GPU idled ~1.5-2 ms before every
  frame's 2D, ~4-5 ms on reuse2d frames (3D first). The game thread does NOT wait on the window (3-slot
  mailbox; its ~520 ms/s waiting is the DS VBlank cadence). The old "GPU idle before the 2D 38.4" compared
  non-consecutive samples: now back-to-back frames only.
- `settings.ini gpu_overlap = on` (default off): hd_frame no longer waits the picture first. compose2d's and
  raster3d's queues `dkQueueWaitFence` the picture's fence (`khdays_overlap_fence`), the HD sync waits it on the
  CPU only before writing an entry/texels of an id the picture's KOF_IMAGE shapes name, or the whole block
  (forget_all, make_block; seq_gpu's pass too) — `port/host/switch/overlap_switch.{h,c}`. The CPU waits the
  picture just before the next picture's own buffers. Same pixels: every write the picture could read waits it.
- Proof: `tools/tests/overlap_test.c` (header has the commands): PASS 0 races over 20000 frames; each
  `-DKHDAYS_OVERLAP_SABOTAGE=1..4` (id guard off, whole-block guard off, shapes after the first not read, no
  queue fence) FAILS with races.
- Expected: ~1.5-2 ms per frame (2D frames), up to ~4-5 ms on reuse2d frames; the ~33-34 ms GPU path back
  under the 33.4 ms package period (fewer dropped packages, toward a steady 30).
- Log lines (every 300 pictures): `overlap: gpu_overlap on|off: the GPU idle from a picture's end to the next
  frame's first pass mean/med/p95 ms (N back-to-back frames); the CPU waited the picture: in the HD sync K, before
  the picture M (X ms each)` — compare on vs off; K high = an image the picture reads is refilled each frame (the
  gain lost there). Also `hd: the GPU's own timeline ... the GPU idle before the 2D` and `window: N frames composed`.

## 9 Dec: `dyn_res` (branch wip-dynres) — the 3D's hardware draws at 2.75x/2.5x while the GPU frame runs long
- Why: busy Twilight Town spots (sd-1209-0832) are GPU fill bound (span ~38 ms over the 33.3 budget, native draws
  16-21 ms); fewer 3D pixels is the lever. The 2D stays at full hd_scale (crisp HUD/text).
- `settings.ini dyn_res = on` (default off), `dyn_res_target = 31` (ms of GPU span aimed under, 16-60),
  `dyn_res_fsr = on|off` (default off; FSR EASU instead of bilinear for the grown-back colour, 3D only).
- How: only native3d's draws shrink (smaller viewport/scissor, same clip space) to hd_scale x 11/12 or 10/12 of
  each side, never under 2.5x the DS (hard floor). A separate pack, `native3d_pack_dyn(_easu).comp.glsl`, grows
  them back into raster3d's full-size targets: alpha/flags/depth/IDs/fog from the nearest drawn pixel, colour
  bilinear (or EASU) where all four neighbours were drawn. raster3d's resume, finish3d, compose2d and the
  picture pass are unchanged. Pictures with edge marking, the clear image or a wireframe polygon draw full
  (their shaders read gl_FragCoord at N): counted as `full-only`.
- Controller (`port/host/switch/dynres.c`): step down after 4 frames over the target when the step is predicted
  to save >= 1 ms; step up after 30 frames whose next-level-up prediction is >= 2 ms under; at most one change per
  15 frames; a step up undone within 90 frames doubles the wait (up to 450).
- Proof: `tools/tests/dynres_test.c` (sizes, the 2.5x floor, mapping, controller vs a GPU model):
  `cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/dynres_test tools/tests/dynres_test.c port/host/switch/dynres.c -lm && build/dynres_test`
  PASS; with `-DKHDAYS_DYNRES_SABOTAGE` (a 2.25x level, no floor) it FAILS.
- With dyn_res off: the old pack and every old shader are untouched (same .dksh), the frame's dyn fields zero.
- Log every 5 s: `dyn_res: scale mean/min/max (now), N changes; 3D GPU ms mean p95, draws, pack (fsr); span mean
  p95 (target); shrunk K of F frames, full-only M`. Look for 150 frames/5 s in TT, few changes, crisp 2D.

## 9 Dec: `gpu2d_empty` (branch wip-2dpass) — a DS dot reading only clear HD texels composed once, not per place
- Why: in busy Twilight Town compose2d's pixels pass is most of the 2D's 16-19 ms at hd_2d_scale 2. Offline
  stats on captured frames (dumps-1201/1203) showed engine A's dots 100% PRE_EACH (composed at each of their
  4/9 places), yet ~95% of them come out the same at every place: `kd_hd` and `kd_element_texel` mark the dot
  "place used" even when every texel they read is clear (full-screen, mostly clear HUD-frame elements; the empty
  tiles of big HD tile sheets).
- `settings.ini gpu2d_empty = on|off|ab` (default off; needs gpu2d_split = on; used only without hd_2d_texcache,
  gpu2d_hoists and gpu2d_screen_rows). ab: on/off every 300 frames; the `gpu2d: the GPU's own time` line ends
  with `gpu2d_empty on|off` — compare its `pixels pass` between windows.
- How: `port/host/switch/hd_empty.h` builds, at each RGBA8, still, not-on-demand picture's fill
  (hd_deko3d.c), a summary after its texels: a tile sheet gets a bit per tile (set when any texel of that tile at
  any size the shader can read shows), other pictures two 8x8-block bitmaps (alpha≠0 / indexed bit 0x100). A
  word per id after the entries' table (`TABLE*4+1+id`) points to it (0: none). The new variant
  `compose2d_split_empty` (compose.h under `KD_EMPTY_MAP`) skips the place mark when the tile/blocks under the
  dot (with a one-texel margin) are all clear — the result is then 0 at every place, so the output is identical.
  With the flag off the HD layout and every old shader are unchanged (compose.h preprocesses identically).
- Proof: `tools/tests/gpu2d_empty_proof.sh <dump dirs>` (real captures plus moved/scaled/sprinkled trials,
  engines A and B, scales 2 and 3): `map: 240 frames, 0 differ`; sabotages (no margin; mips left out of the
  summaries) differ in 126 / 76 frames -> PASS. On the real captures engine A's PRE_EACH dots drop 61% (~91% in
  field frames), engine B's 5%.
- Costs/risks: a new uam binary (not yet run on hardware); HD buffer +128 KB (the id table) plus under 1/1000 of each
  picture's bytes; a CPU scan of each picture at fill. A picture whose texels change later (version ≠ 0) gets no
  summary.

## 9 Dec: lock-on reticle cut at a tile row (seq_tiles' dispatch box)
- Hardware: with `seq_tiles = off` the KH2 reticle drew whole; on, it stopped at DS row 48. Cause: 886b1feb
  regenerated raster3d.comp.glsl and dropped 22d55676's/de9dc3dc's `_gid` hand edit, so the shader draws each
  thread at gl_GlobalInvocationID while the CPU still dispatched the work box from its first group: only a
  box-sized area from pixel (0, 0) was redrawn, cutting late polygons (the reticle) below/right of it.
- Fix (no shader change, test-tex's .dksh kept): `raster3d_work.h` dispatches from group 0 up to the last tile
  with work. The examine mark (high on screen) keeps most of the gain. Test: tools/tests/raster3d_work_test.c
  (+ `-DKHDAYS_WORK_SABOTAGE`, the old origin, fails). Restoring the full box needs a separate shader variant.

## 9 Dec: `hd_hw_tex` (branch wip-hwtex2) — the native 3D's HD pictures read by the texture unit
- Why: a flat-white probe cut the native draws ~14 -> 9.3 ms, and more BC changed nothing, so the cost is
  native3d_hd.frag's per-pixel software fetch chain (table, mip walk, address, BC decode by hand), not bandwidth.
- `settings.ini` `hd_hw_tex = off|on|ab` (default off; off records nothing new). Needs the HD draws on the
  native path: `hd_3d_slim = on` plus `hd_texcache = on` (or `hd_3d_cache = on`); never with `gpu3d_probe`.
  `ab` alternates every 300 frames (cache_turn) and labels `gpu3d: the GPU's own time (hd_hw_tex ab: on|off)`.
- hd_deko3d.c (end of file): each picture a native HD polygon draws becomes a tiled DkImage (RGBA8, BC1, BC3, all
  its mips) in one 256 MB image block (falls back to 192/128/64), copied by `dkCmdBufCopyBufferToImage` from
  the HD buffer (which stays as is for the 2D and the software shaders). Its own descriptor set: raster3d's 12
  descriptors copied to slots 0-15, the pictures' from 16. Re-copied in place when the picture's fills/entry
  change; a full block restarts empty (at most every 60 frames). API for the 2D: `khdays_hd_nx_image(id, &h)`,
  `khdays_hd_nx_images_record(cmd, descs, n)`. Log: `hd_hw_tex: N images, X of 256 MB, copies, HD polys by the
  texture unit / by the software shader`.
- native3d: `KEY_HW` (bit 23) on a KEY_HD polygon with an image -> native3d_hd_hw.vert (handle from an SSBO at
  binding 5, indexed by replacement id, in TEXCOORD2.x) + native3d_hd_hw(_early).frag:
  `texelFetch(sampler2D(uvec2(handle, 0)), xy, lod)` (GL_ARB_bindless_texture; uam uses the low 32 bits =
  dkMakeTextureHandle). Same lod and DS wrap/clamp maths as the software shader. A polygon without an image
  (hd_rgb16 565 pictures, no room) keeps KEY_HD = the software shader. raster3d rebinds its own sets after.
- Look differences: BC1/BC3 colours interpolated by the hardware's rounding, not the shader's exact /3 /7 /5
  (±1 level). Everything else (texel choice, wrap, mips, filtering done after the fetch) is the same.
  texelFetch ignores the sampler, so one default sampler is enough (not one per wrap combination).
- Proof: tools/tests/hd_hw_tex_test.c (the plan vs native3d_hd.frag's walk, texel by texel; sabotage fails).
  Not yet run on hardware: bindless handles, copy-engine source alignment (BC1 levels are 4-byte aligned).

### Design note (not implemented): the same in compose2d (2D)
- compose2d.hlsl reads `KD_EL_TEXEL` from the HD buffer per pixel. Give each element desc a handle word filled
  from `khdays_hd_nx_image(id, &h)` (0 = keep the buffer read), call `khdays_hd_nx_images_record` in
  compose2d_deko3d.c's command buffer before the dispatch (with its own descriptors copied to slots 0-15),
  rebind its sets after. In a new compose2d_hw.comp (never edit the proven one), `texelFetch(sampler2D(
  uvec2(h, 0)), xy, 0)` for RGBA8/BC elements; mips only if the 2D uses them. Same images as the 3D, so the
  copies are shared; it must run while the image block is not being reset (same window thread).

## 9 Dec (hwtex2d branch): hd_hw_tex2d -- the 2D's HD tiles sampled from hd_hw_tex's own images

The 2D's compose (`gpu2d_split` + `gpu2d_empty`, the card's play settings) spends its 15-18 ms GPU (614
MHz, busy Twilight Town: dots 5.7-7.2, the pixels pass the rest) mostly on kd_hd_colour's own SSBO walk:
per call the level walk and 4-16 dependent texel reads out of the HD block, per DS dot and again at each
of a dot's places. `hd_hw_tex2d = off|on|ab` (default off; off byte-identical) replaces that walk with
ONE `textureLod` of the picture's deko3d image -- **hd_hw_tex's own images, one set for the 3D and the
2D** (the 3D's module landed on test-tex as 8b9ee23d..edd20228 while this branch worked; its
`khdays_hd_nx_image/_record/_handles` API is the 2D's plumbing too, exactly its header's "Usable by the
2D as well").

- **The variant** `compose2d_split_empty_hw` (a NEW file, the empty variant + `KD_HD_HW`): compose.h's
  `kd_hd_colour` gained a guard that calls `nx_hd_sample` first; a picture with no image answers the
  miss and the ORIGINAL walk runs (never garbage; `kd_hd_index`, `kd_hd_bitmap` and the elements' fold
  keep the SSBO path unconditionally -- the exact reads, byte for byte). The guard preprocesses away
  for every other variant: compose2d_split_empty's GLSL regenerated **byte-identical** through it.
- **How a bindless call got into uam's GLSL**: dxc inlines everything, so the variant's marker function
  `nx_hd_sample` makes six loads of the handles table whose addresses name the parameters (`id*4 +
  uint(u*65536)*16 + 4u` etc.); after spirv-cross, `gen-switch-compute.py`'s new `hw_patch` decodes every
  cluster and rewrites it into one `nx_hw_sample(...)` call (the sample function + the exact `kd_udiv`/
  `kd_umod` inserted after the buffers). 30 clusters, all decoded, and the script REFUSES to write the
  shader unless every cluster matches. uam builds it: dksh-check clean, cb1 0/0 (the class that killed
  the gl2d campaign), 104 gprs -- the same 104 as the empty variant it replaces.
- **The compose's wiring** (`compose2d_hwtex.c`, its own file for the merge): when the empty pick's
  frame would run, ask for every table entry (so the handles' table is current for all of them),
  `khdays_hd_nx_images_record` into the compose's own command list (its 7 descriptors copied into the
  images' set, the frame's copies at the list's head, this queue -- the compose submits before the 3D
  in a wall-frame), then the variant's own sampler (linear, clamp, no mip blend) from the compose's
  second sampler slot. The handles' table is the variant's ninth storage buffer.
- **hd_deko3d.c (three tiny, strictly-corrective edits)**: `khdays_hd_nx_image` now zeroes the handles'
  word on its no-image answers (NONE, the block full) -- a table reader (this shader) would otherwise
  see a stale word naming a reused slot; plus two log exports (`khdays_hd_nx_images_used/_room`).
- **What to read in present.log**: the `settings:` line's `hd_hw_tex2d=...`; the gpu2d timeline line
  now ends `hd_hw_tex2d on|off` (the ab windows pair up); a new 300-compose line
  `gpu2d: hd_hw_tex2d: the variant took N composes; its last ask had M of the card's pictures as
  images, X of Y MB image block`. Expect the pixels pass (and the dots pass) to drop on the on-windows.
  Set `gpu2d_split = on`, `gpu2d_empty = on`, `hd_hw_tex2d = ab` (the card already has the first two).
- **Look differences (on only)**: the box area average over the walk's taps becomes a bilinear tap at
  the same mip (the mips themselves are the block's own alpha-weighted ones), ±1 channel at edges; at a
  tile's edge the hardware blends the sheet's NEXT tile for one texel (the walk clamped to the tile --
  a faint 1-texel seam at tile boundaries, zoomed-in only); a texel's RGB under alpha 0 could bleed
  where the walk premultiplied (the alpha-weighted mips mostly hide it). The exact reads, the clear
  tiles and every fallback are bit-identical. `off`: byte-identical.
- **Proof**: `tools/tests/hwtex2d_test.c` (the walk vs the sample's C twin: the level pick for 600
  scale/size/mip cases, the place inside the walk's own tap box, the plan's level coverage, uniform and
  clear tiles, the sampler's fields) -- PASS; `-DKHDAYS_HWTEX2D_SABOTAGE` (the level one too deep) FAILs
  with exit 1. Build line in the test's header.
- **If the uam marker ever breaks** (a dxc release changes the inlined shape): hw_patch fails loudly at
  generation ("not decoded") and the build does not ship a wrong shader; regenerate the header with
  `PATH=...dxc... build_shaders.py compose2d_split_empty_hw`, adapt the decode forms, and re-verify
  the sibling's GLSL still regenerates byte-identical.
