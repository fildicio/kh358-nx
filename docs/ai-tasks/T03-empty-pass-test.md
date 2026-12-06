# T03 — The empty-pass test (HANDOFF item 16): walk or shape?

Size: ~1 h of code + one log-reading run. This is the discriminating test the 26–28 Nov
marathon lacked: every floor so far was measured by switching a feature off *inside* a pass,
never by emptying the pass.

## Do

1. `hd_emptypass = off | picture | dots | pixels` in `profile_switch.c` (settings block +
   parse, the way `hd_2d_dump` is).
2. `port/switch/shaders/empty.comp.glsl`: same `[numthreads(8, 8, 1)]`, same uniforms, same
   dispatch, same barriers; writes one constant and returns. List it in
   `port/switch/CMakeLists.txt` the way `quads2d_band_clear.comp` is (then the usual uam →
   .dksh step).
3. Bind sites (grep the current line numbers first — the file has moved):
   `onescreen_deko3d.c` picture pass (~:510), `compose2d_deko3d.c` dots (~:1237) and pixels
   (~:1239/:1263).
4. Add the **game thread's busy ms a frame** to the 300-frame log line (never measured; the
   25–45 ms "sequences"/skin phases are symptoms, not a budget).

## Run

A log-reading run, not a play run — the screen is wrong while a flag is set. Flags off, at the
T02 baseline ini (`fast_clocks = off`, `hd_scale = 3`, `hd_3d_keep = off`).

## Verdict (item 16's own rule)

- Empty picture still ~7 ms or more ⇒ **shape** (dispatch, syncs, barriers) is the cost — a
  cheap fix; item 18's tile-class split may pay too.
- Under ~1 ms ⇒ the **walk** is the cost — only item 17 (per-BG-layer caches, 3–5 days, needs
  the user's go) and upstream's faster compose shader (#46/#67) help.

## Acceptance

The verdict sentence + per-pass empty-vs-real numbers into HANDOFF, and the next 2D task
chosen *by* it.
