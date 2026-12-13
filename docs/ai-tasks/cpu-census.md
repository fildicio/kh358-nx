# cpu_census: where does the CPU time really go across all 3 cores?

Step 0, measured from the evidence logs (no hardware run in this task). Method: `evidence/cpu-profile.md`
(phase parser) + `grep 'busy over 5 s' evidence/run-1213-alllevers.log` (the pinned-thread census) +
`evidence/run-1213-alllevers.log` window/collect lines. The new `cpu_census = on` census (this branch)
prints the missing rows — game/main thread, window/present thread, and every thread we create — every
300 frames; the table below says what is on record **before** it runs and what each new row must confirm.

Frame budget: 30 fps at stock 460 MHz = **33.3 ms/frame**. CPU phases measured ~**24.2 ms/frame**
(run-1211 baseline, 4,486,098 ms over 185,457 frames). GPU sum median ~29.6 ms (borderline, 1213).

## Thread table (what the evidence knows today)

`cpu: busy over 5 s` only counts **pinned** threads (all pinned to core 2). The game/main thread and the
window/present thread are NOT in that census, so their busy time is invisible in the log.

| thread | core | busy (evidence) | ms/frame (derived) | source |
|---|---|---|---|---|
| game/main thread (the frame loop: capture, cap elements/2d/collect, pose, skin...) | unpinned (unknown) | **not measured** | **~24.2** (sum of all `phases:` time, cpu-profile.md) | run-1211 phases |
| window/present thread (compose + present) | unpinned (unknown) | **not measured** | ~9–10 (2D median 8.9 ms/compose, evidence/2d-ms-per-window.txt) + present | run-1213 |
| the HUD's worker | 2 | 24.7% avg (max 65%) | ~8.2 at avg | `cpu:` line, 1,006/1,590 samples |
| the game's tasks | 2 | 14.1% avg (max 26%) | ~4.7 | `cpu:` line |
| the shop screens' thread | 2 | 71.1% avg while a shop is up (max 90%) | ~23.7 while open | `cpu:` line, 159 samples |
| the compose helper | 2 | 49.0% avg (max 89%) | ~16.3 while running | `cpu:` line |
| the game's helper | 2 | 1.1% avg | ~0.4 | `cpu:` line |
| sound/music/file/model-import threads | unpinned | **not measured** | low, but the 5 s `game: N ms without a wait` stalls (240 lines, avg 92 ms) starve them | run-1211 |
| **core 2 total (pinned)** | 2 | 14–57% | — | `cpu: core 2 ...` |
| **cores 0 and 1** | 0, 1 | **0% in every one of 1,590 samples** | — | `cpu: core 0 0%, core 1 0%` |

What the 0% on cores 0/1 does and does not mean: nothing **pinned** runs there. The two heaviest threads
(game/main, window) are unpinned and may migrate there — the OS will place them where it likes — but the
census cannot see them at all, so today we cannot tell how much of cores 0/1 is idle capacity.

## The critical path

**The game/main thread is the critical path: ~24.2 ms of every 33.3 ms frame (73%)**, single-threaded,
in this order (cpu-profile.md): capture 6.97 (28.8%), cap elements 2.50, cap 2d 2.39, cap collect 2.35,
model pose 2.14, c2 wide 2.01, skin 1.31, cap 3d 0.96 ... The window thread is second (~9–10 ms, some of
it GPU wait). No pinned thread is near 33 ms; the shop thread's 71% is a burst, not the frame loop.
The census's job (Part 1) is to replace "~24.2 derived from phases" with a measured per-thread ms/frame
and to say where the game thread actually runs (which core), and how idle cores 0/1 really are.

## 3 ranked ideas to move work off the game/main thread

1. **Pipeline the capture of frame N onto the compose helper while the game steps N+1.**
   The capture half of the frame (capture 6.97 + cap elements 2.50 + cap 2d 2.39 + cap collect 2.35 +
   c2 wide 2.01 = **16.2 ms**) describes the DS state; the game thread then advances it. If a helper
   on core 0/1 captured a *snapshot* of the DS state while the game thread steps, the frame cost drops
   to max(step, capture) instead of step + capture. Cost: a snapshot of the DS state the capture reads —
   the 2D/3D VRAM areas, the capture's input registers, the model/skin tables the pose reads (the
   capture already reads a versioned copy of much of this: `track_pages`/`track_memory` in capture_2d).
   Unsafe parts: the capture reads live engine pointers (display.c's slices, elements.c's parts) — a
   snapshot must copy or freeze those too or the helper tears mid-frame; the UI parts' collect walks
   live text buffers (that is exactly kh2_mission_panel's every-frame mark, Part 2); and the game may
   mutate state mid-capture today only because capture is on the same thread. A one-frame latency
   (capture N while stepping N+1) is invisible at 30 fps but must keep the tutorial/movie scenes on
   today's path. Needs the census first: if the game thread is not the critical path after all, this is
   the wrong cut.
2. **Stop re-collecting UI parts whose inputs did not change** (cap elements + cap collect = 4.85 ms/frame).
   The first concrete cut is Part 2 (kh2_mission_panel marks KHDAYS_UI_TEXT every frame: cap collect
   87–100 ms/s in quiet windows, text-collect spikes to 83 ms and HUD to 93 ms per window). Same shape
   as the ui_fixes 2B gates: state hash + delta clause. Directly shrinks the critical path with no
   threading risk.
3. **Move the pinned helpers off core 2 and out of the frame's way.** Every pinned thread lands on
   core 2 (14–57% busy) while cores 0/1 show 0%: the compose helper (49%) and the game's tasks (14%)
   contend with the HUD worker (25%) on the one core the game thread also wants. Re-pinning the helpers
   to cores 0/1 (a one-line pin change each, after the census confirms the cores are free) removes
   contention without moving a single byte of work.

## What the census prints (Part 1, `cpu_census = on`, default off)

Every 300 frames, next to the existing `cpu:` line, one `cpu census:` line per window plus a summary:

```
cpu census: <name> core <c|?> busy <x.xx> ms/frame (<y.y%> of 33.3)
cpu census: cores 0/1/2 busy <a>/<b>/<c> ms per frame; critical path: <thread> at <x.xx> ms/frame
```

Per thread: name, core it ran on if known (the pinned core, else the core observed at registration /
at the last sample; `?` if unknown), busy ms per frame from the OS thread CPU clock
(`svcGetInfo(InfoType_ThreadTickCount, thread, TickCountInfo_Total)` — the Switch's per-thread CPU tick
counter, 19.2 MHz ticks, same clock the existing pinned census uses; `CLOCK_THREAD_CPUTIME_ID` is a
POSIX host clock and does not exist on the Switch), and the share of the 33.3 ms frame. Threads:
game/main, window/present, compose helper, HUD worker, game helper, shop thread, sound, movie/voice,
file/log, music feeder, model import, the game's tasks — every thread we create or know.

The critical-path row is the single thread closest to 33.3 ms/frame. Core idleness is reported as each
core's pinned+observed busy ms/frame vs 33.3, with the caveat that unpinned threads' cores are observed,
not guaranteed.
