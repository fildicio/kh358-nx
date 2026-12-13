# ARM7 fast reply (`arm7_fast_reply`): the sound command's 5.21 ms wait

## Cause

Each sound command the game sent could take up to **5.21 ms** to reach its result, and the per-step
reply wait the `waits_by:` line books as `arm7 reply` ended only when that result finally arrived.

The path (all in the port's HLE of the DS sound driver):

1. The game sends a command list as one FIFO word -- the list's address (`>= 0x02000000`),
   `SND_FlushCommand` with flags 0 (`NNS_SndMain` always uses `SND_COMMAND_NOBLOCK`, so **no**
   `RequestCommandProc` word 0 follows).
2. `snd7_command_receive` (port/sound/snd7_command.c) only **queues** the list (`lists[]`, 8 deep).
3. The list is processed by `snd7_thread_loop` -- but the only wake that reaches it now is the
   driver's **periodic alarm** (snd7_driver.c: `0xaa8` = 2728 ticks ~ 5.21 ms, message 1), so
   `snd7_command_process` -- and with it the finished tag, the shared status and the replies --
   runs up to 5.21 emulated ms later.
4. By contrast word 0 posts message 2 (`snd7_os_send_message(2)`), whose run
   (`snd7_os_after_interrupt -> run_thread -> snd7_thread_loop(2)`) does the same work **at once**.

So the result of a command was already known when the list was sent, but was only produced (and its
PXI reply raised) at a later emulated event: the game slept until the next sound tick.

## Design

`settings.ini`: `arm7_fast_reply = off | on | ab` (default **off** = byte-for-byte the old
queueing; logged in the `settings:` line; `ab`: on/off in turn every 300 frames, the frame_skip
turn's rule).

When **on**, an accepted list also posts message 2 -- the same wake word 0 has always used -- so the
driver's loop runs `snd7_command_process` + `snd7_update_shared_status` + the replies **at the
word's own run** instead of at the periodic tick. The run is the non-periodic one (`is_periodic =
0`): the sequencer's and the channels' periodic steps stay on the alarm, so sound timing is
unchanged apart from commands landing up to 5 ms sooner. Delivery is the same code path word 0 has
always taken; nothing is dropped or reordered (the list FIFO and the reply FIFO are untouched).

Files:

- `port/host/switch/arm7_fast.h` (new, pure C): the decision (`khdays_arm7_fast_wants` -- the ab
  turn, `khdays_arm7_fast_routes` -- a list word with the lever on, `khdays_arm7_fast_seen` -- the
  counts) and the resolved lever `khdays_arm7_fast_setting`, set at every VBlank.
- `port/sound/snd7_command.c`: reads the lever in `snd7_command_receive`, posts message 2 for a
  routed list, counts the lists (`khdays_arm7_fast_stats_take`). The lever defaults to 0, so a host
  that never sets it (the PC) keeps the old behaviour.
- `port/runtime/core/events.c`: resolves the lever each VBlank (ab's `(vblank_count / 300) & 1`
  turn) and prints the per-second `arm7:` line behind `KHDAYS_PROFILE`, beside `waits_by:`.
- `port/host/switch/profile_switch.c`, `include/switch_sys.h`: the key, default, help, getter.
- `tools/tests/arm7_test.c` + `arm7_test.sh`: the host test.

Measurement (`KHDAYS_PROFILE=1`), once a second next to `waits_by:`:

    arm7: 214 lists (214 now, 0 tick), 28 reply halts, mean 7.93 ms, max 11.80 ms

the command lists of that second and where each ran (at once / at the tick), and the halts a PXI
reply ended (`waits_by`'s `arm7 reply`, waits.h) with their mean and longest span -- so `off` vs
`on` is read directly in the log.

## Test

`tools/tests/arm7_test.sh`: the plain build must PASS; the `-DARM7_FAST_SABOTAGE` build (the lever
ignored -- lists run at once even when `off`, so the default is no longer byte-for-byte) must be
caught by the same test (FAIL, exit 1). Both verified.

## Risks

- **A flush that also sends word 0** (the blocking `SND_AllocCommand`/`RecvCommandReply` paths) now
  runs the driver loop twice back to back (once per wake) instead of once; two wakes in a row are
  normal on the DS too, and the loop body is queue-consuming work, so the extra run is harmless.
- **Commands land up to 5.21 ms earlier** (a sequence starts slightly sooner); the periodic
  sequencer/channel steps are unchanged, so pitch/tempo/timing of the audio itself is unchanged.
- **`ab` toggles the behaviour mid-play**; both halves are complete, order-preserving paths, so
  sound stays correct across the turn.
- **Lists dropped at 8 waiting** are dropped as ever (OS_SendMessage's refusal is kept) and are not
  counted in the `arm7:` line.
- The counts are read once a second from the halting thread while the game thread may be sending a
  word in the same instant: a count may land in the next second's line (measurement only).
