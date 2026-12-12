# CPU_REPORT: cpu_trim (off | on | ab) — the per-frame CPU cut where the picture provably stands

Branch `lever-cpu`, against the 12 Dec baseline (`evidence/run-1211-baseline-460mhz.log`,
`evidence/run-1213-partial-on.log`, parsed by `tools/tests/cpu_profile_parse.py`, numbers in
`docs/ai-tasks/cpu-profile.md`). GPU 460 MHz stock, 30 fps = 33.3 ms/frame; the measured unique-CPU
tree is ~14.6 ms/frame (capture/compose tree 6.97, model pose 2.14, skin 1.31, cloth 0.35, …) plus
~8 ms/frame in the HUD worker and ~4.7 ms/frame in task workers. Everything below is CPU time the
game thread (or its workers) burn on work whose result is provably unchanged.

## The setting

    settings.ini:  cpu_trim = ab     # off (default, byte-identical to today) | on | ab

`ab` alternates on/off every 300 frames (the `++lever_turn` gate in `compose2d_deko3d.c`, proven by
`tools/tests/cpu_trim_ab_check.sh`) and is the mode to measure with: run once with `cpu_trim = ab`
and the log tells both halves of every window. Boot echoes `settings: cpu_trim=…`.

## The two cuts and their log lines (one pair per 300 frames, labelled `[on]`/`[off]`)

Read these four lines per window; the `[on]` vs `[off]` difference is the gain.

    cpu_trim: ui: R of C part collects replayed in the window that just ran; the E emits took M.SS ms, so the replays kept about K.KK ms [on]
    cpu_trim: split: W helper waits in the window that just ran: S yield-spun (B.BB ms of the game thread's CPU burned), V waited on the condition (L.LL ms slept, that much of the game thread's CPU kept) [on]

**Cut A — the HUD probe's compare narrowed to what the pieces read** (`port/ui/hud_window.h`,
wired in `port/ui/hud.c`). Today `hud_probe` holds a part's replay only while a layer's *whole map*
(`wt*ht*2` bytes) memcmps equal, so any write anywhere in the layer — however far outside the HUD —
costs a full re-emit. A piece can read only the 33 × 25 map entries at the layer's scroll and the
tiles those entries point at; `khdays_hud_window_same` compares exactly that (plus the chars span,
closing a pre-existing probe gap: the tiles' bytes were never compared though `hud.c:241` proves the
emit depends on them). Expected gain: the collect HUD's emits measured **1.72 ms/frame** (and the
text HUD's 0.57 beside it) — how much of that becomes replayed is exactly what the `ui:` line's
`R of C` and `kept about` numbers answer on device, since the evidence logs have no
`KHDAYS_PROFILE_HUD` run and the probe's defeat cause is not recorded in them. The whole-map memcmp
itself (up to 8 layers × 8 KB per probe) also shrinks to the window; not separately measured.

**Cut B — the split helper's wait slept, not yield-spun** (`port/runtime/core/split.c`). The
caller's `sched_yield()` spin burns its whole quantum whenever the helper is late. Behind
`cpu_trim` the caller waits on a condvar the helper signals per job (the per-job handshake means an
`ab` flip can never leave one side waiting for a signal the other will not send). Expected gain:
the CPU burned in spins — read the `split:` line's `yield-spun (… ms burned)` vs
`waited on the condition (… slept)`; cross-check with the once-per-second `waits_by: … split helper`
line. Output is identical either way (same pieces, same finish).

## Tests (host only; shaders never rebuilt, Switch target never built)

| test | plain build | sabotage build |
|---|---|---|
| `tools/tests/cpu_trim_ab_check.sh` | PASS (turn advances, label = window that ran, situation told) | — (grep check) |
| `tools/tests/cpu_trim_hud_test.sh` | PASS | `-DHUD_WINDOW_SABOTAGE` **caught** (FAIL): vanishing box, moved box, scrolled corner, redrawn tile, 20 000 random states |
| `tools/tests/cpu_split_test.sh` | PASS | `-DCPU_TRIM_SPLIT_SABOTAGE` (wait skipped) **caught** (FAIL, chunk unfinished), no hang |
| `tools/tests/file_cache_ab_check.sh`, `partial2d_test.sh` (pre-existing) | PASS | caught |

The HUD test also proves the block-entry rule (GBATEK 32×32-cell blocks) equals the reference layout
cell by cell for every DS text-BG shape.

## Files changed

- `port/host/switch/include/switch_sys.h`, `port/host/switch/profile_switch.c` — the setting (default
  `off`), `ab` parse, template text, boot echo.
- `port/host/switch/compose2d_deko3d.c` — `khdays_switch_cpu_trim_on()`, the `== 2` entry in the
  `++lever_turn` gate, the per-300-frame `cpu_trim:` lines (inverted label: the window that **just**
  ran).
- `port/ui/hud_window.h` (new, header-only), `port/ui/hud.c` — cut A.
- `port/ui/elements.c/.h`, `port/runtime/display/display.c` — the window's counters, the situation
  (tutorial/movie keep today's behaviour).
- `port/runtime/core/split.c/.h`, `waits.h`, `events.c` (`khdays_waits_ms`) — cut B and its numbers.
- `tools/tests/cpu_trim_ab_check.sh`, `cpu_trim_hud_test.c/.sh`, `cpu_split_test.c/.sh`,
  `cpu_split_stubs.c` (new), `cpu_profile_parse.py`, `docs/ai-tasks/cpu-profile.md` (step 0).

## Risks and honest limits

- **The win size for cut A is not known from the evidence logs** (no `KHDAYS_PROFILE_HUD` run, no
  per-defeat cause recorded). The `ui:` line's counters measure it on device in one `ab` run; until
  then "up to 1.72 ms/frame of collect emits + 0.57 text" is the ceiling, not a claim.
- Cut A is conservative: a tile nothing reads, or a map write outside the window that *could* wrap
  into it, can still cost a re-emit (never a wrong picture). Exactness ("the same" ⇒ reads
  bit-identical) is what the host test proves.
- The narrow compare keeps the tiles' bytes only while the cut runs (64 KB/layer); the first frame
  of each `on` window re-emits once, then holds.
- Cut B changes no output and no scheduling priority; the helper still signals only jobs that asked.
- Tutorial/movie frames take today's code in both cuts (the file_cache lesson); `off` is byte-for-byte
  today's path.
- Rejected after measurement: `describe_wide` per-cell caching (compose.h is shared with the HLSL
  shader; mosaic/HD opacity semantics would change), minimap partial redraw (its save is unmeasured),
  shadow-record batching (unmeasured; mosaic-era subtleties). No render resolution/scale change.

## Measuring

    settings.ini:  cpu_trim = ab

Run one windowed session with `KHDAYS_PROFILE=1` (as the evidence runs), then read each 300-frame
block's `cpu_trim: ui:` and `cpu_trim: split:` pair and the `phases:`/`waits_by:` lines beside them
(`tools/tests/cpu_profile_parse.py` parses the phase totals; `kept about … ms` + `… ms slept` are the
two numbers to quote).
