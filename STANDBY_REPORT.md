# Standby (sleep) freeze -- report

## Cause (from sd-1215-run51.log, no hardware claim)
- The game was alive until vblank ~9121 (`game: ... host 9121`, line ~9479 on, constant), then the 'spikes:' line (log l.9566) shows one wall gap of 324231 ms: the sleep. The Switch tick (armGetSystemTick, win32_shim.c:71 -> clock.c) keeps counting while the process is suspended.
- port/runtime/core/clock.c `khdays_clock_cycles()` is the raw counter less holds, so after the wake the DS time jumped 324 s (~19400 frames). Two catch-ups then ran on that jump:
  1. runtime/core/events.c:215 `while (now >= next_vblank)`: ~19400 VBlanks one by one on the game thread (each ~4 ms: display/input/arm7 work), one IRQ merged each (`merged` climbs 1 per vblank in the log: 1754 -> 21132; `vblank` 9121 -> 28500 = 19379, the gap). The game thread never reaches its frame (`host` stays 9121, `touch asks` and pad "the game takes" stop, beat2 identical, core 0 idle in the window thread's view).
  2. runtime/sound/sound_bridge.c:944/1157 `advance_locked(cycle)` (called by the sound thread, sound_output_switch.c:294, and by the game thread via khdays_sound_bridge_event) runs the sound driver 324 s ahead under `lock`.
- Window thread/present were unaffected (they keep their own pacing), hence "presents advance, 0 frames composed".
- Nothing handled the applet suspend for the clock: switch_sys.c only saved on focus loss.

## Fix
- port/runtime/core/clock_gap.h (pure): a gap over 4 s between two clock readings by any thread (the sound thread reads every few ms) is a suspension; all but one frame is taken out of the DS time.
- clock.c: `forgive_suspension()` at each `khdays_clock_cycles()`: CAS on `last_seen` (one thread claims the gap), adds the excess to `paused_ticks` (like a hold), skipped while a hold is on. `khdays_clock_forgiven_ms()` added. No setting (pure bug fix).
- switch_sys.c focus hook: logs `applet: suspended (focus N)` and `applet: resumed after N ms, the game's clock left out M ms so far`.

## Test
`tools/tests/clock_gap_test.sh`: plain PASS (first reading, a frame, a 3 s load, exactly the limit left alone; 324 s sleep leaves one frame; DS time moves <= a frame across it); `-DCLOCK_GAP_SABOTAGE` FAILs (2 checks) -> "PASS (plain passes, sabotage caught)". Not built as NRO; clock.c/switch_sys.c changes are compiled only by the reviewer's build.

## Risks
- A real stall of every thread over 4 s (not sleep) now also loses that time from the game clock (before: a burst of catch-up). Harmless.
- Audio device (audout) after sleep is NOT re-armed here; if sound stays silent after wake it is a separate issue (log shows `sound:` lines to check).
- `last_seen` is read unlocked (CAS-claimed); a stale value costs at most a missed/duplicate-free forgive.
- Hook's "resumed" may print before the first clock reading forgives (the ms is "so far").
Commit: a07e807f
