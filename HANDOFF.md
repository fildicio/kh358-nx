# Handoff — Switch port (next agent, start here)

Read this first, then `PORTING_PLAN.md` (phases, targets, conventions).

## Loop

1. Build: `scripts/build-switch.sh` (Docker `devkitpro/devkita64`, Release `-O3`).
   It must print `tls-check: PASS`; a FAIL means the composer will crash at boot.
2. Deploy (SD mounted at `/Volumes/SWITCH SD`):
   ```sh
   cd "/Volumes/SWITCH SD/switch/khdays/"
   mv present.log present.log.prevN   # next free N (prev13 is taken)
   cp <repo>/build-switch/khdays.nro . && cmp khdays.nro <repo>/build-switch/khdays.nro && sync
   ```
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

## 2026-11-27 late: the four performance fixes (read first)

User asked for: 1 lean DS shader, 2 decode only changed DS textures, 3 HD polygons drawn once, 4 2D as GPU quads.
**1–3 done** (`75cfe28e`), **4 waiting on data** (user chose: bench first, then build).

- **Card now**: build after the scene-robust bench (`hd_bench`, this commit) + the cut-out note fix, md5 checked.
  `settings.ini`: `hd_3d_ds_decode = on`, `hd_3d_ds_lean = on`, `hd_3d_ds_cache = on`, `hd_bench = on`
  (`hd_3d_cutout = off`, the bench toggles it).
- **Next for the user**: stand ~5 min in a field (one bench cycle is ~2 min), then "check sd". Read the `bench:`
  lines: every test now runs as 6 pairs of 30-frame slices, its own setting beside its base's (old, or
  lean+cache+cutout for the 3D-part and 2D tests), 5 untimed frames at each switch; each line has the test's frame/GPU
  times, its scene (polys, native, rest, tile entries, sequences, 2D elements, sprites), its savings vs **its own**
  base slices, and how many pairs were kept + which scene count dropped the rest (>10 % apart = another scene).
  Trust a number only with most pairs kept and a field-like scene; the `cycle N done` table averages all cycles.
  Then set `hd_bench = off`, keep the winners on.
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
| `hd_bench` scene-robust (this commit; pending on hardware) | each test = 6 pairs × (30 frames base, 30 frames test), 5 untimed at each switch; markers polys/native/rest/tile entries/sequences/2D elements/sprites; pairs >10 % apart dropped and named | the fix for the row above: cache, cutout and the later rows get real numbers standing still; also the cut-out-note bug (`opaque_known = 3` only when the setting was already on) |
| `hd_3d_ds_probe` ab, decode on (pending) | kinds: real, one texel (same read, always a cache hit), no texel read (white opaque), opaque (real read, alpha 31); plus the decode pass's own time | splits the remaining ~6.6 ms into read locality / the read itself / alpha test + second draw |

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
   half ran. Deployed to the card (md5 checked). **To do: stand still ~3 min in a field, then read
   `present.log`** — the settle split answers what the 33 ms waits for, the overlap numbers answer
   queue serialisation and picture-N vs 3D-(N+1), the seq line answers the 12–20 ms "sequences".
2. [ ] **Window-thread "sequences" (12–20 ms)**: find what it spends the time on; try moving it to core 2
   (the old `seq-core` idea).
2b. [ ] **A slim shader for the non-HD polygons** (like `native3d_hd.hlsl` for the HD ones): the common
   case only (a DS texture's nearest texel, modulation, alpha test), the rare features (edges, toon, decal,
   shadow, smoothing, effects) kept on `ps_fast`. Expected: 3D draws 24 -> ~5-8 ms, frame ~44 -> ~30 ms.
3. [-] **HD textures as real GPU textures**: dropped, `hd_3d_texprobe` measured the whole texel cost at
   ~0.15 ms. SD `hd_3d_texprobe` back to off.
4. [ ] **Cheaper knobs to offer the user**: GPU clock 768 MHz docked (the log shows 384); lower 3D
   resolution with FSR upscale.
5. [ ] **Visual checks on hardware** of `hd_zcull`, `hd_3d_early`, `hd_3d_slim` (missing edges, holes,
   flicker). None reported so far.
6. [ ] **Loading hitches**: frames of 200–900 ms when entering areas (HD block regrow, texture fills).
7. [ ] Mods still to bring (see the list below): HD cutscenes, HD menus/HUD layouts, KH2 Roxas models,
   theater BGM, HD PACK menu sounds/fonts, Twilight Town.
8. [ ] User-side: delete the old public fork `fildicio/khdays-port-switch`.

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
