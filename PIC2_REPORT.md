# PIC2_REPORT — the picture pass's GPU time (lever `pic_fast`, branch lever-pic2)

## Measured cost before (the number this lever attacks)

- Picture pass GPU time: **10.80 ms/frame median, 23.35 max** (`pic: the GPU's own time for the
  picture`, recorded in `docs/ai-tasks/3d-profile.md` from `evidence/run-1211-baseline-460mhz.log`,
  543 windows x 300 frames at the stock 460 MHz). The raw `logs/sd-1213-run*.log` are **not** in
  this worktree; every quoted number is a recorded median (said so in the profile too).
- What it buys per configuration (the 10 Dec hardware bisect, `PIC_REPORT.md` fix 3): the same
  picture is **4.8 ms** when the slim `onescreen_rest.comp` draws the piece-free rest tiles vs
  **9–11 ms** when they are routed back to the generated `onescreen.comp` (its ~10 KB shared
  memory a group, barriers and spills). So the cut behind `pic_fast` is worth **~4–6 ms per
  picture** in scenes with rest tiles — i.e. it halves the pass.
- The full step-0 profile (resolution, samples per texel, dispatches, barriers, readbacks, ranked
  causes): `docs/ai-tasks/picture-pass-profile.md` (committed alone as the "before").

## What this branch changed (all host-side; no shader rebuilt or edited)

The cut itself (`pic_fast`: the slim rest shader draws the piece-free unflagged rest tiles) was
already in the tree from the lever-pic campaign. What was missing — and what this branch adds —
is the **ab measurement vehicle the ab lesson demands**, without which the next hardware run would
compare unlabelled windows (the mistake that already cost one hardware run):

1. `compose2d_deko3d.c`: `pic_fast == 2` in the `++lever_turn` gate list, `khdays_switch_pic_fast_on()`
   (lever_turn's bit 0, gpu3d_trim's pattern), and the `pic_fast <label>:` line printed **after the
   flip** with the inverted label — the window that JUST ran (the file_cache/gpu3d_trim idiom).
2. `pic_fast.h`: the inversion as tested truth (`khdays_pic_fast_ab_says`), the ab comment.
3. `onescreen_deko3d.c`: the picture's routing decision now reads the lever turn (was its own
   300-picture counter, which could drift from every other lever's windows); the new window line
   reports **that window's own** GPU ms per picture and how many rest tiles the slim drew; the
   `pic:` line's `= ab` label no longer names a mode (its 300-picture window is not the ab window).
4. `switch_sys.h` / `profile_switch.c`: the setting's comment/help text for the new cadence.

`pic_fast = off` (default) and `= on` draw **byte-for-byte as before** (off never reached the slim;
on ignores the turn). Only `= ab` behaves differently — and only in cadence/labels, never in pixels.

## What each cut should save (with the log lines to read)

| Cut | Expected saving | Where to read it |
|---|---|---|
| `pic_fast = on` — the slim rest shader (the cut this lever exists for) | **~4–6 ms/picture** (4.8 vs 9–11 measured in the 10 Dec bisect); more where `pic:` says the rest bucket is big | `pic_fast on: the picture X ms each (N pictures), the slim drew Y of the rest tiles a picture` and `pic: the GPU's own time for the picture` |
| `pic_fast = ab` — the same, measured pair by pair | 0 itself; it is the proof of the line above | `pic_fast on: ...` / `pic_fast off: ...` windows alternating every 300 frames; compare the two labels' ms |
| (already merged elsewhere) `gpu3d_trim` keeps unchanged frames; `frame_skip` drops ~32% | the pass runs on changed frames only | `gpu3d_trim:` line |

The new window line (one per 300 frames, right after the flip):

```
pic_fast off: the picture 9.83 ms each (298 pictures), the slim drew 0 of the rest tiles a picture
pic_fast on: the picture 5.11 ms each (301 pictures), the slim drew 287 of the rest tiles a picture
```

(numbers illustrative; the `off` window is today's pass, the `on` window is the cut.)

## Tests (host, no game data, no GPU; all run this session)

- `tools/tests/pic_fast_test.c`: plain **PASS** (routing rules, swap both ways, turn cadence, and the
  new ab label truth over 64 windows); `-DPIC_FAST_SABOTAGE` **FAIL**, exit 1 (202 checks, the label
  lie among them).
- `tools/tests/pic_rest_test.cpp`: plain **PASS** — 200 000 fuzzed texels, the slim walk
  bit-for-bit `onescreen.h`'s `ko_pixel_fast`/`ko_pixel` (the pass rendered both ways, the pure
  part); `-DPIC_REST_SABOTAGE` **FAIL**, exit 1.
- `tools/tests/pic_buckets_test.c`: plain **PASS** (the bucket rules untouched).
- `tools/tests/pic_ab_check.sh`: **PASS** — greps the `++lever_turn` gate entry, that the label call
  sits after the flip and inverts the post-flip turn, that the routing reads `khdays_switch_pic_fast_on()`,
  and that `pic_fast = ab` parses.
- No new .c/.cpp files (so no CMakeLists.txt entry needed — grep-checked by inspection: the only new
  file is the shell check). No Switch build was run (the rules forbid it here).

## Refused cuts, with reasons (the profile's ranking)

- **Dirty-tile keeps (partial picture)**: refused — every texel reads its ground (the 3D's finished
  texel when the 3D drew this frame) before the walk, so a redrawn 3D dirties every tile; the keep
  would only pay where `gpu3d_trim`'s whole-picture keep already pays. Kept pixels also carry the
  GHOST LESSON's price for no measurable gain.
- **Hidden-shape culling of the tile lists**: refused — a shape's opacity is its sampled texels'
  alpha (GPU-resident); the CPU cannot know what covers what, so the cull can drop visible shapes.
- **Barrier/fence trims** (the post-dispatch `DkBarrier_Full` + L2 invalidate, the pre-dispatch L2
  invalidate): **needs hardware** — a wrong barrier reads stale pictures (the ghost class) and the
  `pic:` stamps exclude nothing here (the trailing barrier is inside the window: it both drains the
  dispatch for the timestamp and makes the picture visible to the present). Expected saving: small.
- **Slim coverage extensions** (KOF_LOWER tiles — `pic_flags:` shows `lower` as the top blocker at
  ~12 tiles/picture; KOF_IMAGE tiles; animated pictures' tiles on the flat ground): **needs
  hardware first**. Each class is a past hardware bug (wrong screen / images drawn as nothing /
  smear) that the host fuzz cannot exonerate (it stubs `source_at`, `ko_x3d`, `ko_backdrop`). If a
  run with `pic_fast = on` shows a correct screen, the next step is extending `pic_rest_test.cpp`'s
  fuzz to `source_at` and un-banning `KOF_LOWER` — the one measured ~12-tile/picture blocker.
- **Shader edit: none needed or made.** A candidate for the architect if the ~4.8 ms floor must
  drop further: a front-to-back per-texel early-out in the walk at opaque covers (the walk is
  `source over` per texel, but see-through/weight shapes read through each other, so it needs the
  architect's shader rebuild and hardware proof).

## Risks

- The slim's rules (1)-(3) in `pic_fast.h` stand between the cut and the 9–11 Dec hardware bug
  classes; the routing is unchanged here, so the risk profile is round 1's. If a wrong panel
  appears with `pic_fast = on`, turn it off (byte-identical fallback) and read `pic_flags:` — it
  names the flag bits that blocked tiles to the generated shader in the window that just ran.
- The window line's counters cover the pictures *waited* since the line before: a window's last one
  or two pictures may land in the next (the noise floor of the ms average; noted on the line).
- With `pic_fast = ab`, windows whose `slim drew ...` is 0 in the `on` label mean the scene had no
  eligible rest tiles (or the shader would not load — `pic:` says so); those pairs are not a
  comparison.

## How to test on hardware

1. `settings.ini`: `pic_fast = ab` (exact line below). Play the field + a HUD/menu scene ~10
   minutes (the windows are 300 frames each).
2. In the log grep `pic_fast ` (the windows) and `pic: the GPU's own time`. The `on:` windows must
   show the slim drawing the rest tiles (`slim drew` well above 0) and lower ms than the `off:`
   windows pair by pair. Success (PLAN-perf-1213.md): **>= 2 ms saved per picture in the on
   windows** — the bisect says 4–6 is what to expect where rest tiles are many.
3. Eyes on screen in every window: panels, the mission panel, tutorial/movie scenes (they keep
   today's behaviour; the tutorial panel is the 10 Dec bisect's own scenario). Any wrong panel →
   `pic_fast = off` and send the log (the `pic_flags:` line names the blockers).
4. Then `pic_fast = on` for everyday play.

Exact settings.ini line:

```
pic_fast = ab
```

(or `pic_fast = on` once the ab windows have proven it — the default is `off`, byte-identical.)

## Files changed

- `docs/ai-tasks/picture-pass-profile.md` (step 0, committed alone)
- `port/host/switch/compose2d_deko3d.c` (gate entry, `khdays_switch_pic_fast_on`, the window line's call)
- `port/host/switch/onescreen_deko3d.c` (lever-turn routing, window accounting, `khdays_onescreen_nx_fast_log`)
- `port/host/switch/pic_fast.h` (`khdays_pic_fast_ab_says`, the ab comment)
- `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c` (comment/help text)
- `tools/tests/pic_fast_test.c` (the label truth test), `tools/tests/pic_ab_check.sh` (new grep-check)
