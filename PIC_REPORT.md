# pic_fast / pic_probe — work report (the picture pass)

Working copy: `/Users/filippo/Desktop/khdays-port-pic`, branch **`wip-pic`**.
Feature commit: **`85c682a3`**. Nothing is deployed to the SD; both flags default **off**, so a
plain deploy changes no picture. The uncommitted "picpass" work was reviewed and completed, not
rewritten (its structure, names and comments stand; additions are listed in "Files touched").

---

## 1. What the change does

The picture pass costs **~11 ms of GPU time at 460 MHz where 1–3 ms is normal**. Its costliest
tiles are `hd_pic_split`'s **rest** class (see-through map and panels, KH2 HUD images, 3D, round,
repeated shapes) — the tiles the generated `onescreen.comp` draws with ~10 KB of shared memory a
group, barriers and spills.

- **`pic_fast = off|on|ab`** (settings.ini): the rest tiles are drawn by a new hand-written lean
  shader `port/switch/shaders/onescreen_rest.comp.glsl` — no shared memory, no barriers, no
  spills. It is `port/gfx/onescreen.h`'s `ko_pixel_at` (the `ko_pixel_fast` walk) line for line.
  The lean and walk tiles keep their proven shaders. **Target: picture 11 → ~2–3 ms.**
- **`pic_probe = off|on`**: a full barrier and a GPU timestamp after each of the picture's three
  dispatches (lean / walk / rest), so the picture's GPU time splits into four parts (lean, walk,
  rest, the end's barrier) in the log. Diagnostic: the barriers make the picture slightly slower
  while on.
- **`ab`**: on and off in turns of `KHDAYS_PIC_TURN` = 300 pictures, so A/B `pic:` lines can be
  compared in `present.log` (the same pattern as `hd_pic_split`/`hd_pic_fast`).
- Safety: if the rest shader would not load, `onescreen.comp` draws the full tiles as before and
  the `pic:` line says `(its shader would not load)`. `pic_fast` never runs without the shader.

## 2. Files touched

| File | What |
|---|---|
| `port/host/switch/pic_fast.h` **(new)** | The flag logic and the probe's stamp splitting, plain C so the host test compiles it (`KHDAYS_PIC_TURN`, `khdays_pic_fast_active`, `khdays_pic_next_turn`, `khdays_pic_probe_parts`, the stamps' byte offsets). Self-documented `PIC_FAST_SABOTAGE` build lines. |
| `port/switch/shaders/onescreen_rest.comp.glsl` **(new)** | The lean rest shader (hand-written like `onescreen_lean`/`onescreen_walk`). Its part between `BEGIN pic_rest_host` / `END pic_rest_host` is the code the host test runs. |
| `tools/tests/pic_fast_test.c` **(new)** | Host test: the shader choice (off/on/ab, never without the shader), the turn cadence, the probe's parts. |
| `tools/tests/pic_rest_test.cpp` **(new)** | Host test: the shader's texel walk against `gfx/onescreen.h`, 200 000 fuzzed texels, every effect. |
| `port/host/switch/onescreen_deko3d.c` | `rest_ready` load + code-block size, the rest dispatch's shader choice (`khdays_pic_fast_active`), the probe's barriers/timestamps, the `pic:` log line, probe stamp flushing. **Completed:** `_Static_assert(KHDAYS_PIC_TURN == 300)` pinning the turn to idle's 300-picture counter. |
| `port/host/switch/include/switch_sys.h` | `pic_fast`, `pic_probe` in `KhdaysSwitchSettings` (picpass). |
| `port/host/switch/profile_switch.c` | Parse (`ab` → 2, else on/off), defaults **0/off**, default `settings.ini` text, `settings: pic_fast=... pic_probe=...` log (picpass). |
| `port/switch/CMakeLists.txt` | `onescreen_rest.comp` added to `KHDAYS_GPU_SHADERS` (the same `gen-dksh.py` → uam → `_comp_dksh.h` path every sibling takes). |

**Untouched and byte-identical:** `onescreen.comp.glsl`, `onescreen_lean.comp.glsl`,
`onescreen_walk.comp.glsl` and every other shader; `scripts/gen-switch-compute.py`; no `.dksh` is
committed (they are build artefacts). `git status` after the commits shows only this report.

## 3. Flag wiring (verified end to end)

- **Parse** (`profile_switch.c` `read_setting`): `pic_fast = ab` → 2; anything else through
  `read_switch` (on/yes/true/1, off/no/false/0; a bad value is logged and the default kept).
  `pic_probe` through `read_switch`. Same pattern as `hd_pic_split`/`hd_pic_fast`.
- **Default OFF**: the static settings init is `0, 0` and the generated default `settings.ini`
  writes `pic_fast = off` / `pic_probe = off` with their meanings.
- **Log**: `settings: pic_fast=%s pic_probe=%s` at load (`ab` printed as `ab`).
- **Turns**: `nx.pic_turn` flips only where idle counts 300 pictures
  (`khdays_pic_next_turn`); the `_Static_assert` makes a `KHDAYS_PIC_TURN` change a build error
  instead of a silent broken `ab`. The turn flips after the `pic:` line, so each line names the
  turn it timed.
- **Stamps** (16-byte `{value, timestamp}` reports): start byte 0, end byte 16 (unchanged —
  `khdays_onescreen_nx_stamp`'s timeline reads are untouched), probe at bytes 32/48/64. Only the
  drawn picture's own `drawn_probe` size is flushed/cleared, so a probe picture's stamps can
  never leak into a non-probe read; `khdays_pic_probe_parts` refuses missing (0) or out-of-order
  stamps, parts untouched.
- **Rest-tile share**: `pic_rest_tiles` counts `split_words_n - split_lean - split_walk` per
  picture, printed as `N% rest tiles`.

## 4. Host tests (worktree root, host cc/c++, no game data, no GPU)

Both commands are documented in the test headers.

- `tools/tests/pic_fast_test.c` — **PASS: pic_fast's way and pic_probe's parts** (exit 0).
  - Sabotage `-DPIC_FAST_SABOTAGE` (ab ignores its turn; the probe's rest part measured from the
    start): **FAIL: 605 checks**, exit 1.
- `tools/tests/pic_rest_test.cpp` — **PASS: 200000 texels the same as onescreen.h's ko_pixel_fast
  and ko_pixel** (exit 0). Fuzz coverage: images 65081 (native-fade 21741), see-through 33062,
  round 32950, repeat 103057, taps 98367, keyed 87370, 3D 16360.
  - Sabotage `-DPIC_REST_SABOTAGE` (the image group's flush dropped): **FAIL: 121 texels differ
    from ko_pixel_fast's, 78 from ko_pixel's**, exit 1.

## 5. Switch build (under the build lock)

`tls-check: PASS, 301 thread-pointer call sites, the probe's pair present` ·
`dksh-check: PASS, 78 modules, all headers sane, no unproven driver constbufs` ·
`bindings-check: PASS` · `diag-hooks-check: PASS` · `Built .../build-switch/khdays.nro`.
uam compiles the shader, `#ifndef PIC_REST_SABOTAGE` guard and all (proven shaders use the same
preprocessor conditionals).

## 6. Expected present.log lines

```
settings: pic_fast=ab pic_probe=on
hd: pic_fast's shader (onescreen_rest.comp, 69376 bytes) ready
pic: the GPU's own time for the picture 2.10 ms each (pic_fast ab: off, 42% rest tiles)
pic: the GPU's own time for the picture 1.35 ms each (pic_fast ab: on, 42% rest tiles)
pic: the GPU's own time for the picture 1.55 ms each (pic_fast ab: on, 42% rest tiles); probe (300 pictures): lean 0.55, walk 0.20, rest 0.65, end 0.15 ms
```

One `pic:` line every 300 pictures (only when `pic_fast` or `pic_probe` is on; the old `hd:` line
always). In `ab` the lines alternate `ab: off` / `ab: on`, so each pair is the A/B. The `probe (...)`
suffix appears when `pic_probe` is on and stamps parsed; its four numbers sum to the picture's own
time.

## 7. Risks

- **Tile corruption if the rest shader diverges from `onescreen.comp`.** Verified **byte-exact**
  against `port/gfx/onescreen.h`: the test runs the shader's own region (sed-extracted from the
  `.glsl`, so what runs on the host is what uam compiles) and requires 200 000 fuzzed texels —
  every effect, both the `ko_pixel_fast` walk and the eager `ko_pixel` (onescreen.comp's) — to be
  **bit-identical**, not approximately equal. Residual risk: the reference is `gfx/onescreen.h`,
  not the generated `onescreen.comp` itself; but that is the same reference `onescreen_lean`/
  `onescreen_walk` were ported from and proven with on hardware, and `hd_pic_fast` already
  depended on the two agreeing. The `ab` mode is the hardware check (a wrong tile shows instantly
  in the HUD/map; the log cannot see rendering).
- **`pic_probe` costs time** (two extra full barriers a picture): it is a diagnostic, default off.
- **uam float maths**: integer divisions in the shader are shifts only (the repo's uam rule);
  float literals carry `f` so the C++ host build computes them in `float` as the GPU does.

## 8. For the architect at merge/deploy time

- Nothing special: both flags default off — behaviour is unchanged until
  `settings.ini` gains `pic_fast = ab` (measure first) and optionally `pic_probe = on`.
- Do not regenerate shaders (`gen-switch-compute.py` untouched; this shader is hand-written like
  `onescreen_lean`/`onescreen_walk`). The existing `.dksh` files must stay byte-identical.
- On hardware: read the first pairs of `pic:` lines (same scene, 300 pictures each) —
  `ab: on` should beat `ab: off` by several ms on rest-heavy scenes (target 11 → ~2–3 ms) — and
  eyeball the HUD/menus/map once by eye for tile corruption before turning `pic_fast = on`.
- No game data is committed; nothing was deployed to the SD card.
