# TAIL2D report: gpu2d_slice + gpu2d_full_every (the 2D whole-compose spikes)

Goal (evidence/PLAN.md): stable 30 fps (33.3 ms) at stock 460 MHz, render scale unchanged,
by cutting the 2D whole-compose spikes (~23 ms, the 30 fps tail). Two levers, both default
OFF/byte-identical:

```ini
gpu2d_slice = on        # or: ab  |  off (default, as before)
gpu2d_full_every = 8    # 8 = today's interval; larger: repay composes rarer (1..256)
```

## What was built

**(B) `gpu2d_full_every`** — the kept-pixels' owed true whole compose (the wrong-keep bound)
is now a setting instead of `REUSE_FULL_EVERY`'s `#define`. Default 8: unchanged behaviour.

**(A) `gpu2d_slice`** — a whole 2D compose is spread over **2 horizontal bands on consecutive
frames** (rows 0–95 / 96–191, whole 8-dot groups). Each band dispatches the compose's own
passes over its rows' origin (the bounded dispatch every partial form already uses — `part`
bits 0–23; **no shader edit**), with every dot composed fresh (bit 27 and the reuse flags
out), so a completed slice is **bit for bit the whole compose's image**. While a slice is in
flight the **picture is held** (the last complete one stays shown — never a half-updated
one) and the image **always completes the next frame**: the next band while the inputs held
(reuse2d's own `engine_same` verdict), else today's whole compose (the abandon: the bands
never mix two frames' inputs — the ghost lesson). A half image is never reused
(`made[e].valid` invalidated on every give-up path).

- `gpu2d_slice = ab`: bands in odd 300-frame turns, whole composes in even ones
  (`lever_turn` bit 0; the `== 2` sits in the `++lever_turn` gate — the ab-lever lesson).
- A slice only starts at a full-screen compose with no whole_a, text, quads, band atlas,
  raster (gl) path, picture dump, probe, owed true whole, and not a tutorial/movie scene.
  Bounded forms (dirty rects, scroll strips, B's window) sit a completing frame out.
- One held present per slice; the slice's two band dispatches count as 2 composes in the
  existing per-compose censuses (their lines' denominators grow slightly in `on` windows).

## Files changed

| file | what |
|---|---|
| `port/host/switch/gpu2d_slice.h`, `gpu2d_slice.c` | new: band rects + the state machine (pure C, host-tested) |
| `port/host/switch/compose2d_deko3d.c` | slice state, start/complete/abandon hooks, band params pages + dispatch branch, `pre_stale` kept honest under bands, hold accessor, ab gate + lines; also fixes the dangling `REUSE_FULL_EVERY` in the census line (a Switch compile error left by the FULL_EVERY conversion) |
| `port/host/switch/compose2d_deko3d.h` | `khdays_compose2d_nx_slice_hold()` |
| `port/host/switch/onescreen_switch.c` | picture holds: `hd_frame` (waits the band, skips the 3D raster and the present) and `compose_picture` (no job, no pass) |
| `port/host/switch/dirty2d.h`, `dirty2d.c` | `khdays_dirty2d_full_every` + setter (`FULL_EVERY_SABOTAGE`: no-op setter) |
| `port/host/switch/include/switch_sys.h` | `gpu2d_full_every`, `gpu2d_slice` settings fields |
| `port/host/switch/profile_switch.c` | defaults, `settings.ini` parsing, doc text, echo lines |
| `port/switch/CMakeLists.txt` | `../host/switch/gpu2d_slice.c` listed (the rule) |
| `tools/tests/slice2d_test.c/.sh`, `full_every_test.c/.sh`, `gpu2d_slice_ab_check.sh` | the host tests below |
| `docs/ai-tasks/tail2d-profile.md` | step 0's measurement (commit `a49f29e3`) |

Commits: `a49f29e3` step 0, `d1c689ea` (B), `0b5eb565` module + test, `12473265` the
`REUSE_FULL_EVERY` fix, `ac962a71` the Switch wiring.

## Tests (host only; no Switch build, no shader edit)

```
tools/tests/slice2d_test.sh           # PASS plain; -DSLICE_SABOTAGE (drift ignored) caught FAIL
tools/tests/full_every_test.sh        # PASS plain; -DFULL_EVERY_SABOTAGE (no-op setter) caught FAIL
tools/tests/gpu2d_slice_ab_check.sh   # PASS: gate/label/tutorial-movie/parse/CMakeLists greps
tools/tests/gpu2d_dirty_test.sh       # PASS (unchanged code, regression check)
tools/tests/partial2d_test.sh         # PASS (unchanged code, regression check)
tools/tests/file_cache_ab_check.sh    # PASS (unchanged code, regression check)
```

`slice2d_test` proves, against `compose_host.c` (the GPU compose's own source): the bands'
rows cover the screen exactly once (8-dot groups, the origin/group encoding); an in-flight
image always completes (no skip, no slice over a slice, N=3 holds to the last band); the
held picture is never half; and the spliced sliced picture is **bit for bit** the whole
compose's for a still scene, while the **vanishing and moving box** scenarios abandon to
the whole compose. Full suite run before the wiring commit: everything runnable PASSes
(`gpu2d_empty_proof.sh` needs hardware dump dirs — 0 frames without them, pre-existing).

## Expected gain (numbers from `evidence/run-1213-alllevers.log`, step 0)

- Whole compose ≈ **23.17 ms** at 2x (dots ≈ 8.5 + pixels ≈ 14.7); 161–249 whole engine
  composes per 300 frames in the lever-on windows; the every-8th repay ≈ 52/300 frames.
- A slice turns each spike into **2 × ≈ 11.6 ms** on consecutive frames (the second half
  lands on what was a light/skip frame). On compose frames the 2D falls 23.2 → ~12 ms;
  GPU frame p95 37–64 ms should come under 33.3 ms wherever the whole compose was the tail.
- `gpu2d_full_every = N` makes the repay whole (23 ms) one per N composes instead of 8.
- **Only hardware can show:** actual ms saved per spike (the log lines below), whether the
  targeted scenes hold their inputs still across 2 frames so slices complete (3D-animated
  scenes fall back), and the visual cadence of the one held present per slice.

Log lines to read per 300-frame window:
- `gpu2d_slice: S slices over B bands, A abandoned (the picture held each slice's first band)`
  — `A/S` is the drift rate; `B = 2S` when slices complete.
- `gpu2d_slice ab: the last 300 frames ran with gpu2d_slice on|off` — the window that just ran.
- `hd: the GPU's own timeline ... 2D X.X` and `hd: the window thread's split ... 2D submit X.X`
  — the 2D's GPU span and the submit time per frame (the band frames' halves).
- `settings: gpu2d_slice=...` / `settings: gpu2d_full_every=...` — the parsed values.
- The gpu2d kind timings (`gpu2d_dirty = 1`): a band dispatch is timed as kind 0 (whole),
  so kind 0's per-dispatch ms should show two half numbers in `on` windows.

## Risks

- **Drifting scenes (3D-animated):** every slice abandons → each picture is held one frame
  and updates every other frame (one frame of latency, 15 Hz updates in the worst stretch),
  and the abandon frame still pays its whole compose. `ab` windows measure this; if `A/S`
  is high in a scene, the fix is to raise the start bar (e.g. require the frame before to be
  `same` too) — not done yet, measured first.
- **Wrong-keep bound:** with `gpu2d_full_every = N` a wrongly kept pixel may stand up to
  N−1 composes instead of 7. Keep 8 unless the repays show in the tail.
- **One held present per slice:** the display shows the previous frame on band-0 frames;
  present60's "the last picture stays shown" precedent covers it, but the cadence is only
  visible on hardware.
- **Censuses:** the two band dispatches count as 2 composes in the existing per-compose
  lines (why/kept/refused), so their "composes" denominators grow in `on` windows.
- The Switch compiles what the host tests do not: every identifier in the new hunks was
  re-read against its declaration (the lesson of the `REUSE_FULL_EVERY` defect this task
  also fixed), but only the architect's build proves it links.

## settings.ini (exact lines)

```ini
gpu2d_slice = on
gpu2d_full_every = 8
```

`gpu2d_slice = ab` for the A/B windows (odd 300-frame turns run the bands, even ones
today's whole composes, each window labelled in the `gpu2d_slice ab:` line). No line or
`off` = byte-identical to before. Render resolution/scale untouched.
