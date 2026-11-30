# Handoff — Switch port (next agent, start here)

Read this first, then `PORTING_PLAN.md` (phases, targets, conventions).

## Loop

1. Build: `scripts/build-switch.sh` (Docker `devkitpro/devkita64`, Release `-O3`).
   It must print `tls-check: PASS`; a FAIL means the composer will crash at boot.
2. Deploy (SD mounted at `/Volumes/SWITCH SD`):
   ```sh
   cd "/Volumes/SWITCH SD/switch/khdays/"
   mv present.log present.log.prevN   # next free N is 28 — prev27 is the last rotated (the 20:21:44 crash run; its logs + dumps and the 20:46 run's are on the card as logs/prev-2022-* / logs/prev-2046-*, copied off into the repo's dumps-1129-2022/ + dumps-1129-2046/)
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
