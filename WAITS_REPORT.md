# waits_by report (branch lever-waits)

## What it is
Measurement only, no behaviour change. Every second the game thread's `wait:` line gains a sibling,
`waits_by:` (same cadence, same `KHDAYS_PROFILE` gate -- on with `session_log`), splitting that
second's **waiting time by cause**. The causes sum to the `wait:` line's waiting exactly; whatever
is not explained is `other`. Example:

```
wait: 30 waits, 612.4 ms running, 387.6 ms waiting in the last second, longest 22.1 ms
waits_by: pacing (idle, fine) 262.4 ms (28), arm7 reply 18.0 ms (1), picture 105.9 ms (10), other 1.3 ms
```

New files/lines: `port/runtime/core/waits.h` (the API), the accounting in `port/runtime/core/events.c`
beside the `wait:` line (no build-list change, the `frameskip.h` rule); pieces measured in
`port/runtime/core/split.c`, `port/host/switch/skin_deko3d.c`, `port/host/switch/movie_hd_switch.c`.

## Where the game thread can wait at all
All emulated SDK threads run on the one host game thread. Its **only real wait** is the halt
(`khdays_wait_point`, `OS_Halt` `port/hal/sdk_os.c`, SWI Halt `sdk_bios.c`, `RtcWaitBusy`
`sdk_misc.c`, and the spin loops `port/tools/prepare.py` patched to wait points: the PXI/ARM7 reply
flags `TP_WaitBusy`/`PMi_WaitBusy`, the movie stream slots) -> `wait_for_interrupt`
(`port/runtime/core/events.c`): the loop runs time forward (`khdays_events_update`, which may take
the picture), then `khdays_clock_sleep_until_or_woken(next_event())` (`clock.c:232` `sleep_until` ->
`WaitForSingleObject(wake_event)` -> shim `khdays_switch_wait_one` -> libnx `waitSingle` on a UEvent).
The sleep ends at the next **VBlank or alarm** (`next_event()`), or when **another thread calls
`khdays_clock_wake`** -- on the Switch that is only `port/runtime/sound/sound_bridge.c:77` (a sound
reply queued). The halt ends when an interrupt is pending (`irq_line`).

## The causes
Halts (named by the interrupt that ended each one -- `halt_cause` in events.c):

| cause | interrupt | waits for | signalled by |
|---|---|---|---|
| `pacing (idle, fine)` | VBlank/timers | the next frame's tick (60 Hz VBlank; the field steps every 2) | the clock itself |
| `movie alarm` | timer 1 (IRQ 4) | a cutscene's frame alarm | the clock itself |
| `arm7 reply` | PXI (IRQ 18) | the sound's (or RTC's) ARM7 reply | the sound driver thread (`sound_bridge.c` `reply` -> `khdays_clock_wake`) |
| `card read` | card (IRQ 19) | a card read's completion | the card path (`card.c` `complete`) -- rare, the port answers reads itself |
| `gx fifo` | GXFIFO (IRQ 21) | the FIFO taking its words | the game's own drawing |
| `other` | anything else | the unexplained remainder (also pieces under 20 us) | |

Pieces (measured waits inside a halt's span -- the span is what `wait:` counts as waiting):

| cause | site | waits for | signalled by |
|---|---|---|---|
| `picture` | `khdays_display_vblank` in `events.c`'s `khdays_events_update` | -- (CPU work inside the halt: the capture/package fill, ~11 ms) | -- |
| `split helper` | `split.c` `khdays_split` spin | the split helper core's piece (the capture's own `khdays_split`s) | `finished_job` |
| `cloth task` | `split.c` `khdays_task_wait` | the tasks' worker (a cloth tick) | `task_done` |
| `skin lock` | `skin_deko3d.c` `lock()` spin | the window thread holding the skinning lock (`khdays_skin_nx_record`/`_collect`) | unlock |
| `movie open` | `movie_hd_switch.c` `opened_cv` wait | the HD movie's decoder thread opening it | `opened_cv` |

## Sites examined -- they do NOT contribute to `wait:` (they block while the game *runs*, i.e. in
`running`, and the report says where to see them instead)
- **Window mailbox: cannot block.** Three package slots, `package_mailbox` an atomic swap
  (`window_switch.c:66-75, 826-839`): a package the window never took is dropped, never waited on.
  ("window: N waits" lines are the *window* thread waiting for the game, not the other way round.)
- **GPU fences (`dkFenceWait`/`dkQueueWaitIdle`) are all window-thread**: compose2d
  (`compose2d_deko3d.c:3289`), raster3d (`raster3d_deko3d.c:1329`), onescreen
  (`onescreen_deko3d.c:305`), sequence (`sequence_switch.c:1512`), frame_gen. The game thread never
  waits on the GPU: GPU skinning results are collected on the window thread *after the fence*
  (`raster3d_deko3d.c:1440 khdays_skin_nx_collect`); the game thread only ever spins on `skin lock`
  and drops requests when the arena/batch is full (`skin_deko3d.c:743`).
- **Model loads**: `room_wait` (`models.cpp:2061-2079`) busy-polls `load_ahead` on the game thread
  (the build worker's `done` flag); a model's build runs synchronously (`models.cpp` `load`); SD
  reads are synchronous `fread`s (`files.c:98-108`, `rom.cpp`). All running-time -- see the
  `models: ... waited for (room_wait)` and `read ... ms` log lines and `phases: model load`.
- **Sound**: the game *commands* the driver synchronously under `sound_bridge.c`'s lock (running
  time); the *waits* for sound are the `arm7 reply` halts above. Mutex contention there is under a
  millisecond and folds into the halt's cause.
- **Input/session-log/net mutexes, `video_mod.c`'s decoder join, `svcSleepThread` in
  `switch_sys.c`** (thread pinning, stall sampler): not on the game thread's wait path, or at most
  microseconds.
- **The press pace** (`input.c:535-563`, `khdays_runtime_wait_or`): a halt that ends on new pad
  input is not `wait:` time at all (the `waited` counter only counts halts that end on an
  interrupt) -- it is invisible in both lines by design.

## Design notes (how the sum matches)
`waited` (the `wait:` line) is one span per halt: from `wait_for_interrupt`'s entry to the pending
interrupt. `waits_span_open`/`waits_span_halt` bookend the same span; each piece is measured in raw
ticks (`armGetSystemTick` via `QueryPerformanceCounter`, one tick read per boundary) and scaled per
span onto the cycles `waited` counts (so a held clock -- room_wait, a movie -- skews nothing), and
the span's remainder goes to the halt's cause. Only spans the game thread halts in are counted:
`khdays_waits_begin` answers 0 to any other thread (the window shares the skinning lock) and while
the game runs. Nested pieces (the capture's `khdays_split`) count their own time only, so nothing
is counted twice. Overhead: two tick reads per halt plus two per measured wait; nothing else.

Known bias (documented, accepted): a halt that is *parked* on a reply and ends at a VBlank counts
as `pacing`; only the final halt of a reply wait shows as `arm7 reply`. In a healthy second this is
a handful of milliseconds; a large `pacing` with slow steps/s is still a signal to look.

## Hypothesis for busy Twilight Town
Expect `pacing (idle, fine)` to dominate (~250-350 ms of the ~400): the field's step cadence is one
step per 2 VBlanks (33.4 ms), the game logic takes ~20 ms of it, and the rest is the halt until the
next VBlank -- the game's own 30 fps cap, not a blocker. Second: `picture`, the captures the
`frame_skip` lever still takes (~11 ms each; whatever it drops is gone from here too). `arm7 reply`
and `skin lock`/`split helper` should be small; if they are not, they name the real blocker (a
sound reply late every second, or the window thread holding the skinning lock while it composes).

What would remove each: nothing needs removing for `pacing` (it is the frame cap; the game runs at
real speed while it is there). `picture` is what `frame_skip`/`pic_fast` attack. A large
`arm7 reply` would point at the sound driver's advance cadence; `skin lock` at the window thread's
hold times (its `2D and 3D settle wait` lines); `split helper` at core 2 being busy (the HUD
worker's `seq_async`). If Twilight Town is in slow motion with a large `pacing`, the problem is
*not* in the waiting at all -- it is running time over 33 ms a step (read `phases:` and the hitch
samples).

## Log lines to read
- `waits_by: ...` -- once a second, right after `wait:`. Named causes carry their ms and count;
  `other` (always printed) is the unexplained remainder. The ms sum equals the `wait:` line's
  waiting (whole spans: both lines count a halt in the second it *ended*).
- Cross-check: `frameskip:` (steps vs pictures), `game: ... rate %.4f` (1.0000 = real speed),
  `phases:` (where running time goes), `window: ... waits` (the window thread's side).

## settings.ini
None: no new settings. The line rides `KHDAYS_PROFILE` (set together with `session_log`), like
`wait:` and `phases:`.
