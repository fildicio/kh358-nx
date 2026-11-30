# T04 — True diagnostics: the free-memory print + the GPU timeline

Size: small–medium. Two open HANDOFF items (the "0 MB" print, item 10's sampling) that make
the log lie. Fixing them also arms T06's leak measurement.

## Do

1. `port/runtime/core/events.c:377–384` — the "stall: %.0f ms without a wait, scene %u, %llu
   MB of memory free" line has printed **0 MB constantly since frame 91** in every session,
   reading like a leak symptom while being meaningless. Find what feeds it; then either
   print a true number (the port's own arena free + `svcGetSystemInfo` system memory) or
   drop the phrase. The point: no diagnostic line may be false.
2. HANDOFF item 10: `hd_timeline` samples only 61–73 of 300 frames and never consecutive
   ones. `khdays_onescreen_nx_stamp` (`onescreen_switch.c:1281` area) — find why (the
   `waited` path? a stamp read 0?) and make the sample full.
3. With honest sampling, take the measurement item 10 wants: picture(N−1) ∥ 2D(N) — the
   passes sum to ~37 ms against the 33.4 ms period, so ~3–4 ms of overlap should appear;
   find where (or show none).

## Acceptance

One log run where the free-memory line is truthful (or gone) and `hd_timeline` samples
300/300; the overlap number (or "none") into HANDOFF with its lines.
