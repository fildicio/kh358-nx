# HITCH_REPORT: `hd: the picture took over 100 ms` — the one-off stutter

Branch `wip-hitch` (from test-tex's feced57a). Logs read: every run log on the SD card
(`/Volumes/SWITCH SD/switch/khdays/`, `present*.log` and `logs/stderr-*.log`, ~550 files, Nov 29 – Dec 9)
and the home copies (`/Users/filippo/Desktop/khdays-port/logs/`). Nothing deployed; the SD is read-only here.

## 1. What the signal is

`port/host/switch/onescreen_deko3d.c`, `khdays_onescreen_nx_idle()`: the window thread waits the last
picture's fence (`dkFenceWait(&nx.made[slot], WAIT_NS)`, `WAIT_NS = 100 ms`). The first wait timing out
but the 2 s grace succeeding prints:

    hd: the picture took over 100 ms (the GPU slow, not hung)

It is **not throttled**: every picture whose fence misses 100 ms prints one. A truly hung GPU prints
`hd: hung; the pass reached ...` and gives up after 2 s instead (never seen in any log).

## 2. Occurrence — the shape nobody expected

Census of every run (a run = one boot; `present*.log` split on the picture's init line,
`logs/stderr-*.log` one per run). Of ~75 substantial runs (≥ ~2000 lines) Dec 6–9:

| property | finding |
|---|---|
| rate | 19 runs with a hit (~25–40 %; see the tail caveat) — **not** every session |
| per run | **exactly one** hit, never mid-run (except the frame_gen regime below) |
| position | within **10–35 lines of the run's end** in every case (present stream), i.e. the run's **final seconds** |
| after the hit | the game keeps framing 1–5 s (`khdays-native: frame N+60` batches), then the log stops mid-batch |
| how runs end | **no run ever logged `window: the console asks to leave`** (~550 logs): no session ended through the polite exit; every run freezes mid-batch (HOME/sleep/kill) |

Per-run table (present stream = the one that survives a hard death longest; `dist` = lines from the hit
to the stream's end):

| run | log | hit | dist | the hit's second |
|---|---|---|---|---|
| Dec 6 21:58 | stderr-20261206-215817 | 7525/7534 | 9 | normal batches (`game: vblank 5100`) right before |
| Dec 6 22:14 | stderr-20261206-221408 | 7381 | 10 | heavy `wait:` second |
| Dec 6 22:21 | stderr-20261206-222132 | 8353 | 17 | — |
| Dec 6 22:38 | stderr-20261206-223812 | 8169 | 5 | — |
| Dec 6 22:49 | stderr-20261206-224910 | 9515 | 10 | — |
| Dec 7 09:30 | stderr-20261207-093017 | 10587 | 10 | — |
| Dec 7 10:13 | stderr-20261207-101343 | 8687 | 10 | — |
| Dec 7 10:25 | stderr-20261207-102529 | 14817 | 1 | `wait: ... 590.0 ms waiting in the last second`, `present60 gap 75.2 ms` |
| Dec 7 17:08 | stderr-20261207-170828 | 7149 | 2 | — |
| Dec 7 17:50 | stderr-20261207-175029 | 8302 | 34 | — |
| Dec 7 18:05 | stderr-20261207-180512 | 6458 | 57 | — |
| Dec 7 18:39 | stderr-20261207-183950 | 7367 | 10 | — |
| Dec 8 18:05 | present-1807 | 8871 | 12 | after `hdcheck` runs; HD replacements **202.7 MB of 256.0 MB, 511 pictures** (near budget) |
| Dec 9 08:23 | present-1209-0926 | 17787 | 14 | `game: 239 ms without a wait`, `present60 gap 459.5 ms`, rom 68069 reads 39.9 MB; window worst 179.1 ms after |
| Dec 9 11:09 | present-1111 (stderr-…-110908) | 10559 | 26 | mid-phases burst; `gpu_skinning: 0 requests dropped` just before |
| Dec 9 11:53 | present-1156 (stderr-…-115318) | 10792 | 10 | all-normal context; hitch samples 45/57 ms game frames just before |
| Dec 9 13:04 | present-1310 (stderr-…-130410) | 9083 | 35 | `game: 131 ms without a wait`, `hdcheck` runs, HD 118.7/256 MB |
| Dec 9 13:58 | present-1359 (stderr-…-135834) | 8456 | 15 | `hitch: 43/56/39/52/44/57 ms` sample burst + `game: 54 ms without a wait`; present60 gap 53.3 |
| Dec 9 14:27 | present-1509 (stderr-…-142726) | 8661 | 17 | a model's import (`cores:`/`priority:`), `game: 62/77 ms`, `present60 gap 100.8`, `seq_3d worst 100.92`; window worst 170.6 after |

The outlier: **Dec 7 19:13 (stderr-20261207-191325), 36 hits, all in the first ~700 of 6662 lines** —
that run had `frame_gen` on (LSFG, 268 images, 100 dispatches per generation): a genuinely saturated
GPU regime (a stall per picture), confined to startup, now switched off. It proves the line does print
mid-run whenever the condition really occurs — normal runs simply never miss 100 ms outside their last
seconds.

**Tail caveat (found during this analysis):** the two streams lose different ends. `stderr-*.log` opens
late and loses its buffered tail at the hard death (run Dec 9 14:27's hitch exists only in the present
copy); `present*.log`'s 96-line ring drops the *oldest* lines under bursts. So "0 hits" runs are not
proof of no hitch — the ~25–40 % affected rate is a lower bound, while the *position* finding (always
the run's last seconds) is solid: 19/19 hits sit in the final 10–35 lines of 8000–19000-line runs.

## 3. Ruled out

- **load_boost**: every `load_boost: on/off (game_stall)` turn in the logs sits *away* from the hits; no
  boost was active at any hit's moment. (Its known side effect — FastLoad drops the GPU to 76.8 MHz —
  would be a real suspect; the new probe line now logs the boost state so this stays checked.)
- **Clocks / thermal**: every `clocks: now cpu 1020 gpu 460 memory 1800 MHz` sample (~every 300
  composes) reads 460 GPU — no sustained drop ever logged. A sub-second blip is not visible at that
  cadence; the probe now logs clocks at the hit itself.
- **A crash behind the stutter**: the three Atmosphere crash reports (Dec 8 10:10, 10:38, Dec 9 10:52)
  belong to runs **without** a hitch (e.g. Dec 9 10:50's run). Their stacks (mixed effect/texture/
  autosave frames) look like a different bug — out of scope here, noted for the record.
- **A hung GPU**: never; the fence always returns inside the 2 s grace.
- **The game's routine hitches**: `hitch:`/`stall:` samples (game frames > 30 ms) and `game: N ms
  without a wait` are spread through every run — the workload is often heavy, but heavy seconds usually
  do **not** produce a slow picture. Something in a run's *final* seconds is special.

## 4. The bounded hypothesis

What the fence wait measures is a wall clock, so the >100 ms decomposes into two mechanisms the old
logs cannot separate (and the run's end adds a third question):

- **H1 — the picture's own GPU tail.** Routine GPU frames already run ~38–56 ms (p95 ~82: 2D 49 + 3D 35
  + picture 11); one frame past ~100 ms at a heavy moment (scene 2 + a model import + HD work near
  budget, per the table) crosses the signal. The window thread's worst composes (170.6 / 179.1 ms,
  runs 14:27 and 08:23) are consistent with one >100 ms fence wait inside a window frame.
- **H2 — the gap around the picture.** The picture is quick but its fence is late: the compute queue
  sits behind the 2D's/3D's fences (`dkQueueWaitFence`), the feed from the CPU pauses, or the waiting
  thread wakes late. The gap is the other agents' ground (ovl's idle gaps, the copy path).
- **Q — why the run's last seconds?** Two directions fit every fact: (a) the stutter is real, the player
  closes/sleeps the console within seconds of seeing it; (b) the closing action itself (the HOME menu /
  the power menu's overlay sharing the GPU and then suspending the app) produces the slow fence and the
  frozen log. The old logs carry no timestamps and no focus/exit lines, so direction is unresolvable
  from them — hence the instrumentation below.

The `frame_gen` storm fits both H1 and H2 (doubled GPU work, doubled queue depth) and is gone.

## 5. What this branch changes (instrumentation only — no behavior change)

| file | change |
|---|---|
| `port/host/switch/hitch_probe.h` | **new**, pure C: splits a stall into the picture's own GPU time and the gap (`khdays_hitch_split`) and names the side (`GPU` / `GAP` / `MIXED`) |
| `tools/tests/hitch_probe_test.c` | **new** host test + `-DHITCH_PROBE_SABOTAGE` |
| `port/host/switch/onescreen_deko3d.c` | the slow-fence path logs the probe's split (given→fence ms, the stamps' GPU ms, the gap, the CPU's give→wait lag, the wait itself), the hitch count, `load_boost` state and the applet's focus; the picture's give is stamped at submit; lines go to the card at once (`khdays_present_log_commit(1)`) — every hitch sits where unflushed lines die |
| `port/host/switch/switch_sys.c`, `include/switch_sys.h` | `khdays_switch_sys_load_boost_on()`, `khdays_switch_sys_focus()`, `khdays_switch_sys_focus_poll()` (each focus change logged and committed at once) |
| `port/host/switch/window_switch.c` | the window loop polls the focus once a loop next to the load_boost poll |

**Expected new log lines** (present.log and stderr):

    hd: the picture took over 100 ms (the GPU slow, not hung)            <- unchanged, keeps its greps
    hitch: #1 at 832.417 s, the picture's fence 132.4 ms after the picture was given: its own GPU 10.9 ms, the gap 121.5 ms, the CPU's give-then-wait lag 33.2 ms, the wait itself 99.2 ms
    hitch: #1's cause: the picture was quick, the gap around it was not (queued behind the 2D's and the 3D's, starved, or the waiting thread woken late); load_boost off, the applet in focus
    clocks: now cpu 1020 gpu 460 memory 1800 MHz                         <- khdays_switch_sys_log_clocks, at the hit
    window: the applet's focus went to the HOME menu open or the console sleeping at 832.640 s (was the applet in focus)

`at %.3f s` is uptime (the same monotonic tick in both lines), so the hitch and the focus change can be
ordered against each other and against the run's end.

Interpreting the cause line next session:

- `its own GPU` ≈ the fence's ms → **H1** (the GPU itself; then compare against `clocks:` and the
  `hd: the GPU's own time for the picture` history — a heavy picture or a clock blip).
- `the gap` ≈ the fence's ms → **H2** (the feed/queue side — ovl's and the copy path's ground; hand the
  numbers over).
- `load_boost on` at the hit → the boost's 76.8 MHz GPU is the cause after all.
- the focus line **before** the hitch line → direction (b) (the closing transition caused it);
  the focus line **after** (seconds later) → direction (a) (the player quit on the stutter).

## 6. Tests

- `cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/tests/hitch_probe_test
  tools/tests/hitch_probe_test.c && build/tests/hitch_probe_test` → `PASS: the hitch's stall split and named`.
- The same with `-DHITCH_PROBE_SABOTAGE` → 9 `FAIL` checks, exit 1 (the gate's rule).
- Existing `pic_fast_test` and `load_boost_test` unchanged and still passing.
- Switch build (`scripts/build-switch.sh` under the shared `/tmp/khdays-build.lock/build.lock` fcntl
  lock): `tls-check: PASS`, `dksh-check: PASS`, `Built build-switch/khdays.nro`. No shaders, `.dksh`,
  game data or settings touched (proven shaders byte-identical: nothing under `dksh/` or the generators
  is in the diff).

## 7. What to watch next session

1. Play a normal session until the stutter; then read `present.log` (and the stderr copy) for the
   `hitch:`/`window: the applet's focus` lines and their `at %.3f s` order — that alone answers Q (a/b).
2. Read the `cause` line: `its own GPU` vs `the gap` vs `load_boost on` settles H1/H2 (or hands ovl a
   measured gap).
3. Check `clocks:` at the hit for a sub-second blip (the one thing the 300-compose cadence could not see).
4. Count `hitch: #N` per run: if a session shows a mid-run hitch (a hit with thousands of lines after
   it), the end-correlation is broken and the cause is a pure workload tail — update the table.
5. If the cause is `the gap` and large: the next lever (spreading the picture, deepening the overlap)
   belongs behind `off|on|ab` with its own host test; not attempted here because the split was unknown.

## 8. Overlap with the other agents

- **khdays-port-fixhud** owns `compose2d_deko3d.c` / `hd_deko3d.c`: untouched here (read-only); the
  picture's 2D waits (`after2d`) are the most likely gap source — hand them the `gap` numbers.
- **khdays-port-ovl** owns the GPU idle gaps: H2's numbers are theirs if the gap wins.
- **khdays-port-piclw** owns the picture pass: `onescreen_deko3d.c` is shared — this branch only touches
  `khdays_onescreen_nx_idle`'s slow path and one line in `khdays_onescreen_nx_draw` (the give stamp);
  the dispatch/stamp machinery is unchanged.
- `window_switch.c` / `switch_sys.c`: mine (copy/clock/present paths + logging). The `game:`/`hitch:`
  sampler lines in `events.c` are the game-side sampler, not this probe — the names rhyme but are
  distinct.

## 9. The log streams' loss (for whoever reads logs next)

- `log_present` writes every line to **stderr at once** and to `present.log` through a 96-line ring
  (the committer thread flushes it every ~100 ms and tells the card at most twice a second).
- At a hard death (the way every session ends here) **stderr loses its buffered tail** (~1–2 s) and its
  head is missing the earliest lines (it opens after startup); `present.log` loses at most the last
  ~0.1 s. Use `present.log` for a run's ending, stderr for the `khdays-native: frame` lines it lacks.
- The new hitch and focus lines call `khdays_present_log_commit(1)` so they reach the card in the same
  breath — the case this whole investigation turned on (a hitch logged where unflushed lines die).
