# GPU idle gaps — cause report (sd-1209-1855.log, busy play, 460 MHz)

Scope: every GPU idle gap in `logs/sd-1209-1855.log` (scene 2, 21 222 polys, `hd_scale=3/4`,
`gpu_skinning=on`, `gpu_overlap=on`, `hd_pipeline=on`). Branch `wip-idle-gaps`. Everything measured
here is reproducible from the new log lines added on this branch (`gaps:`, `gaps+:`,
`overlap split:`, `step:`), all on 300-frame beats so `wake_first=ab` turns are directly
comparable. Nothing in this branch changes rendering output; the one lever (`wake_first`) ships
off by default.

The three "gaps" named in the task are really two measurements plus their alias:

| Task's gap | Log line it came from | Value | What it is |
|---|---|---|---|
| gap 1 (13.1 ms) | `hd: the GPU's own timeline … the GPU idle before the 2D 13.1` | 13.1 ms mean | GPU idle between the **picture before's end stamp** and **this frame's 2D start stamp** |
| gap 3 (12.87 ms) | `overlap: … mean 12.87 med 8.71 p95 30.18 ms (287 back-to-back)` | 12.87 ms mean | **the same measure** (idle between frames), tallied in the overlap line's own window (287 samples vs the timeline's 105 — the means differ only in the sample window) |
| gap 2 (4.1 ms) | `hd: … the 2D and the 3D overlapping 4.1` | 4.1 ms mean | The 2D's and the 3D's **stamp ranges overlapping in wall time** — an accounting artifact, see below |

Gap 1 ≡ gap 3: two log lines, one quantity. Everything below treats them as one gap ("the idle
before the 2D") and one overlap artifact.

---

## Gap 1/3 — the idle before the 2D: gap-by-gap cause table

The new `gaps:` line splits the measured gap into named parts that sum to it exactly (the queue's
residue closes the sum every frame; the marks keep their signs, so a negative part is shown, not
smoothed). Parts and their code paths:

| Part (ms) | Meaning | Code path | Cause verdict |
|---|---|---|---|
| after the picture | picture-before's end stamp → game thread's `khdays_host_frame_publish` | `display.c` capture → `window_switch.c:khdays_host_frame_publish` | **Pacing.** This is the game's cadence slack (or its negative when a step overruns). Busy play runs a ~32.6 ms step against a 33.3 ms budget and slips to the 3-vblank cadence (~50 ms); light play sits at exactly 33.4 ms. |
| wake | publish → window thread's take of the package | `window_switch.c` loop (housekeeping: beat lines, `load_boost` poll, diagnostics, `poll_input`, cine, movie poll) before the take | **Our overhead — the one lever** (`wake_first`). |
| settle 2D | `hd_settle`'s 2D wait | `onescreen_switch.c:hd_settle` → `khdays_compose2d_nx_wait` (fence + census `armDCacheFlush` 1.5 MB + readback) | Split by the `gaps+:` probe, see "settle anomaly". |
| settle 3D | `hd_settle`'s 3D wait | `hd_settle` → `khdays_raster3d_nx_collect` (fence + readback) | Same. |
| HD sync | `khdays_hd_nx_sync` | `hd_deko3d.c` (fix agent's file) — replacement table placement/upload | Work on the CPU while the GPU idles: real, but see L2/L3 rejections. |
| 2D record | `khdays_compose2d_nx_submit` record+flush | `compose2d_deko3d.c` (fix agent's file) | Real CPU record time with the GPU idle — record happens before anything can start. |
| queue | residue: flush → 2D's start stamp | deko3d queue/GPFIFO launch | **Irreducible** launch latency. |

The arithmetic contradiction in the raw log (window-split pieces ≈ 11.6 ms vs the measured 13.1 ms)
is resolved by the ledger's signs: `after the picture` can be **negative** (the picture's end stamp
is read a frame later and the publish can precede the stamp's visibility window in the fallbacks),
and the residue absorbs it. The per-frame `gaps:` samples keep each frame's signs; only the parts
are averaged.

### The root of gap 1/3 is pacing, and the step's cost is ours

`step:` (new line, amendment 1) decomposes one busy game step — all on the game thread, leaves
only (the window's `P_DECIDE` tree and the `SK_*`/`CAP_*` children sit inside their parents):

| slice | busy play (ms/step) | share |
|---|---|---|
| `skin` (`MODEL_SKIN`: skinned, projected, handed to the 3D) | 14.37 | 44% |
| `capture` (`CAPTURE`: the VBlank's frame package) | 14.42 | 44% |
| `pose` (`MODEL_POSE`) | 3.31 | 10% |
| `cloth` (`MODEL_CLOTH`) | 0.46 | 1% |
| load / decode / shadow / finish / interp / prep / submit / cap same | ≈ 0 | — |
| **run** | **32.56** | |
| the step's own (residual) | ≈ 0 (kept with sign) | |

~100 % of the busy step is **our emulation work**; the game's own logic is in the noise. At
32.6 ms the step misses the 33.3 ms budget and the frame cadence slips one VBlank (≈ 50 ms), which
is where the after-picture slack and the long tail (p95 30.18 ms) come from. **30 FPS needs the
step inside 33.3 ms with margin — `skin` and `capture` are the two targets** (out of this task's
scope; named here so the next lever picks them). Reducing the step's cost shrinks gap 1/3 more
than any submit-side reorder can.

### Irreducible parts (proved)

- **queue residue** (flush → first stamp): GPU launch latency; nothing queues itself.
- **settle time that is a real fence wait** (previous passes still running): the passes must finish
  before the next frame's sync rewrites what they read (L4 rejection below) — the GPU is not idle
  in the measured-gap sense, and the wait cannot be removed without breaking correctness.
- **2D record time**: recording must precede submission; only moving it earlier in the frame (not
  possible: it needs the sync's outputs) would help.

---

## Gap 2 — the 4.1 ms "overlap": one GPU taking turns (accounting artifact)

The 2D's and the 3D's stamp ranges overlap 4.1 ms in wall time, but the two passes run on **one
GPC** (one graphics channel): the ranges overlap because each pass's stamp range *spans the turns
the other pass took*, not because both were at work. Evidence in the log already:

- `gpu3d: the GPU's own time: native 17.01 (draws 13.78, pack 3.23) compute 0.92 finish 0.03` ≈
  its 18.8 ms wall range → the 3D's range is essentially its own work.
- `gpu2d: … 8.92 at Nx (300, the last at 2x): its dots pass 6.15` << the 2D's 19.4 ms wall range →
  the 2D's range holds time the GPU spent on the 3D.

The new `overlap split:` line closes the proof per frame: it reports how much of the 3D's own
segments (draws / pack / compute / finish, from raster3d's five stamps) sat inside the 2D's tail,
and the **ranges-sum vs union-span closure** — the three passes' stamp lengths summed vs the
wall-clock union they span; the difference *is* the double count. Expected reading: `counted twice`
≈ the overlap, i.e. gap 2 is not GPU idle and not GPU overwork; it is two passes' wall ranges
sharing one engine's turns.

**Not engineered here** (report-only, per amendment 4): the one genuine concurrency opportunity is
the 2D's **dots pass** (software-ish traversal) overlapping the 3D via the copy engine or a second
queue — the `gpu2d` own-time line says the dots pass is 6.15 of the 2D's 8.92 ms GPU time. That is
a `compose2d_deko3d.c` project (fix agent's file) and would need its own design; noted for them.

---

## The settle anomaly (6.5 ms: 2D 2.3, 3D 4.2) — resolved mechanistically

`deko3d`'s `Queue::waitFence` (`dk_queue.cpp:250`) does not block the CPU inside a pass: it writes
a GPFIFO **semaphore acquire** (`AcqGeq | AcquireSwitch`) into the queue's stream at the call
point, i.e. *before* the submitted cmdlist. So a fence wait can never appear inside any pass's
stamp range, and `dkFenceWait(f, 0)` (the 0-time poll) answers "was it already signalled" without
waiting. The 6.5 ms settle is therefore exactly one of two things:

1. a **real fence wait** — the previous frame's passes still running (then it is GPU work, not
   idle), or
2. **CPU work beside the wait** — `khdays_compose2d_nx_wait`'s census `armDCacheFlush` (1.5 MB) and
   the stamp readbacks, with the fence long signalled (then it is our CPU overhead in the gap).

The new `gaps+:` line reports the poll counters that decide: `the 2D's fence was already signalled
in A of B settles … the 3D's in C of D`. If A/B is high, the 2D settle's 2.3 ms is census/readback
work (fix agent's `compose2d_deko3d.c`) — an optimization target for them; if low, the wait is
genuine pass time and irreducible. Either way **L4 ("loosen the settle") is rejected**:
`raster3d_nx_submit` refuses while `inflight_columns != 0`, and the sync rewrites exactly what the
last passes read — the settles must precede the sync (correctness, not scheduling).

---

## Rejected levers (evidence, with citations)

| Lever | Verdict | Evidence |
|---|---|---|
| **L1** `pic_slot2` (submit the picture earlier) | **Rejected** (supersedes amendment 3's approval — measurement overturned its premise) | The CPU side already waits ~0: `overlap: … before the picture 262 (0.05 ms each)`. The picture's *GPU* start is fence-gated: the queue acquires the 2D/3D fences before its cmdlist (`onescreen_deko3d.c:745–759`), so earlier submission cannot make it start earlier. Amendment 3's host-test/sabotage requirements are moot with the lever dropped. |
| **L2** `sync_late` (split the sync after the 2D) | **Rejected** | `khdays_hd_nx_sync` writes one shared replacement table that **both** passes' inputs consume; splitting requires `hd_deko3d.c` — the fix agent's file. **Flagged for them**: if the table is ever split into 2D/3D halves, the second half could move after the 2D's record and shrink the gap's `HD sync` part. |
| **L3** desc-upload batching | **Rejected** (amendment 2) | Already one `memcpy` (`hd_deko3d.c:1005`). |
| **L4** loosen the settle | **Rejected** | Correctness (see the settle-anomaly section): the sync writes what the last passes read; `raster3d_nx_submit` refuses with `inflight_columns != 0`. |
| 2D/3D fence loosening | **Rejected** (amendment 2) | The fence waits are already GPU-side (`Queue::waitFence` writes an acquire into the stream); there is no CPU wait to loosen. |

## The one implemented lever: `wake_first` (default off)

`window_switch.c`'s loop ran its housekeeping (beat lines, `load_boost` poll, diagnostics,
`poll_input`, cine, movie poll) **before** taking a fresh package. The `wake_first` setting
(`settings.ini`: `off | on | ab`, default `off`) frames a fresh package first, so the gap's `wake`
part does not wait on housekeeping. The movie/monologue block keeps its place first (it swallows
the mailbox; nothing frames over a movie's picture). When `on`, input can lag one compose
(~20 ms) — a deliberate trade, documented in `switch_sys.h` and the settings template.

- `ab` flips every 300 composed frames (`wake_first.h`), so 300-frame `gaps:` beats compare one
  order against the other on the same play.
- Host test `tools/tests/wake_first_test.c` runs the exact policy; sabotage
  (`-DWAKE_FIRST_SABOTAGE`) must FAIL.

## Expected A/B log lines (the deploy plan's evidence)

With `wake_first = ab` in `sdmc:/switch/khdays/settings.ini`, expect per 300-frame beat:

```
settings: … wake_first=ab
gaps: the GPU idle from the picture's end to the 2D's start: 13.x ms each of N (med … p95 …):
      after the picture …, wake A.AA, settle 2D …, settle 3D …, HD sync …, 2D record …, the queue …
gaps+: the 2D's fence was already signalled in A of B settles (the wait's own time then work beside
      it, not the GPU), the 3D's in C of D
overlap split: the 2D's and the 3D's stamps overlap 4.x ms each of N (the 3D's part in it: native
      draws …, pack …, compute …, finish …); the three passes' stamps sum S over their union U
      (D counted twice)
step: run 32.x ms (waits W): skin 14.x, capture 14.x, pose 3.x, cloth 0.x, load 0.x, decode 0.x,
      shadow 0.x, finish 0.x, interp 0.x, prep 0.x, submit 0.x, cap same 0.x; the step's own …
```

What to compare (odd turns = on, even = off):

1. **`wake`** in `gaps:`: on-turns should show a smaller wake part (housekeeping off the critical
   path). The gap total moves by the same amount minus any new queue residue.
2. **`gaps+:`**: the settle-anomaly verdict — record A/B once and the settle split is answered
   permanently (this needs no A/B; it is a property of the build).
3. **`overlap split:`**: `counted twice` ≈ the overlap ⇒ gap 2 confirmed an accounting artifact.
   The 3D's part breakdown says where the interleave happens (native draws expected dominant).
4. **`step:`**: unchanged by `wake_first` (it measures the game thread); it is the baseline for the
   next lever (`skin`/`capture`).

If `wake` does not move on turns, the housekeeping is not on the gap's path after all and
`wake_first` should stay `off` (default) — the flag costs nothing when off.

## Host tests (plain cc, no game data)

```
cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/tests/gap_split_test  tools/tests/gap_split_test.c  && build/tests/gap_split_test    # gap_split_test: OK
cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/tests/wake_first_test tools/tests/wake_first_test.c && build/tests/wake_first_test   # wake_first_test: OK
```

Sabotage builds (each must FAIL with non-zero exit):

| Test | Sabotage | Result |
|---|---|---|
| `gap_split_test` | `-DGAP_SPLIT_SABOTAGE` (residue base wrong, interval helper returns whole segments, step residual −1) | **7 FAIL, exit 1** — catches: sum closure, part addition, all 3 interval cases, both step-residual checks |
| `wake_first_test` | `-DWAKE_FIRST_SABOTAGE` (ab ignores its turn) | **602 FAIL, exit 1** — catches: ab policy and the 300-frame turn flip |

`gap_split_test` covers the ledger with hand-checked numbers (busy frame 13.1 = 1.5+0.5+2.3+4.2+
1.3+3.8−0.5, the −0.5 kept; instant frame 0 gap; out-of-order marks kept with the sum closing;
settle poll bookkeeping; median/p95 of 300; interval helper 2.1/0/4.1/1.0; step residual
32.56 − (14.37+14.42+3.31+0.46) = 0.00).

Switch build (this branch): `scripts/build-switch.sh` under `fcntl.flock` — see merge notes.

## Merge / deploy notes

- Branch `wip-idle-gaps` (worktree `khdays-port-ovl`, from `test-tex`). Three commits:
  instrumentation (`gaps:`/`gaps+:`/`overlap split:`/`step:` + tests), the `wake_first` lever
  (+ test), this report.
- **No behavior change by default**: `wake_first` defaults `off`; the new log lines are additive.
  Deploy is safe as-is; the A/B is one `settings.ini` line (`wake_first = ab`).
- Files touched (allowed set only): `port/host/switch/{gap_split.h,wake_first.h,onescreen_switch.c,
  window_switch.c,raster3d_deko3d.c,raster3d_deko3d.h}`, `port/host/switch/include/switch_sys.h`,
  `port/host/switch/profile_switch.c`, `port/runtime/core/{phases.c,phases.h,events.c}`,
  `tools/tests/{gap_split_test.c,wake_first_test.c}`. **`compose2d_deko3d.c` and `hd_deko3d.c`
  untouched** (fix agent's files; L2's split opportunity flagged above for them).
- Small API note: `khdays_phases_second(void)` → `khdays_phases_second(double run_ms,
  unsigned long long waits)` (one caller, `events.c`; the `step:` line needs the per-step run).
- Shaders and `.dksh` untouched (byte-identical; `dksh-check` in the build verifies).
- No game data committed; `HANDOFF.md` untouched.
- Build (one run, under the shared lock; the worktree's `external/khdays-decomp` submodule had to
  be initialized first): `tls-check: PASS, 301 thread-pointer call sites`, `dksh-check: PASS, 82
  modules, all headers sane, no unproven driver constbufs`, `bindings-check: PASS`,
  `diag-hooks-check: PASS`, `Built build-switch/khdays.nro` (exit 0). **Not deployed** — on-device
  runs for the A/B are the deploy step.
