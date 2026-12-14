# SLOW2D report: why did slow 2D composes double (6.8% -> 13.8%)?

## Verdict: the rise is real as measured, but it is play content, not a regression.
**Change nothing** (the fix branch did not trigger). Numbers from
`tools/analysis/slow2d_compare.py` (commit 30f7da73) over both logs:

- totals: run47 1692/24900 = 6.8%, run48 3108/22500 = 13.8% (matches the task's figures).
- like-for-like battle scenes (windows whose top refills are the model face textures
  `tex1@face` -- the screens that dominate both runs): run47 861/18600 = **4.6%** vs
  run48 603/13800 = **4.4%**. Unchanged.
- every workload shape (engines, A/B elements, quads of the normal composes) that BOTH
  runs played: run48 mostly better (TOTAL shared shapes 4.9% -> 2.9%). Three small
  shared shapes are worse in run48 -- (1,3,7,5) 1.0%->4.0%, (2,4,8,7) 0.3%->7.3%,
  (2,7,8,7) 1.3%->4.0% -- together 46 of run48's 3108 slow composes (1.5%, small
  battle windows of 12/22/12 slow vs run47's 3/1/4 in the same shapes).
- the doubling is one long shop/menu stretch in run48 (tool rows 44-59, 2264 of run48's
  3108 slow composes = 73%). Its rows 55-59 are a screen class run47 never played
  (engine A only, 4 elements, 0 quads, normal composes 24.2-24.5 ms -- just under the
  25 ms line, so 47-94% of them tip over): 974 slow composes alone. run47's own menu
  stretch (rows 54-57 plus the INFORMATION banner row 3) is 615 of 1692 (36%).
  Outside the menu stretches: run47 1077/23400 = 4.6%, run48 844/17700 = 4.8%.
- the texture mod is not implicated in those windows: `3D on-demand ... 0 drew this
  frame` through the whole shop stretch; the replacement footprint is the same as
  run47's own menu stretch (237.6 vs 238-242 MB used of 256, 40 vs 34 alpha pictures,
  413 vs 399-474 changing pictures); no budget thrash (0 `emptied`/`are full` lines in
  both logs); needless identical refills equal (22% vs 23%); hd_hw_tex copies similar
  (337 vs 397 over the runs). picture_fast ran ab (on/off per window) through the shop
  stretch and the slow rate is the same in both modes (24.x ms in all of rows 55-59).

## Findings (reported, not changed)

1. `2d spikes`' `HD MB uploaded` field is underflow garbage in EVERY window of both
   logs (83/83, 75/75): compose2d_deko3d.c ~2810 does `filled - sk_filled_prev` where
   `khdays_hd_nx_filled_bytes()` (hd_deko3d.c:724) already returns a delta and resets,
   so the subtraction wraps uint64 whenever the current delta is smaller (the logs'
   values are 2^42-2^44 MB). Worse, onescreen_switch.c ~2044 drains the same counter,
   so the window-split line always prints `HD pictures upload ... (0.00 MB)` even
   during uploads. Future fix: `sk_now.filled = filled;` and one accumulator per caller.
2. A mod-vs-no-mod A/B of the shop screens is impossible from these two logs (run48's
   shop screens never appear in run47). To settle it, replay the same content with and
   without the mod and compare the tool's rows 55-59 signature (engines 1.00, A 4,
   B 0, quads 0).

## Tool output (verdict excerpt; full tables: `python3 tools/analysis/slow2d_compare.py sd-1214-run47.log sd-1214-run48.log`)

```
== totals sd-1214-run47.log: slow 1692 of 24900 = 6.8%; windows with garbage `HD MB uploaded` 83/83; refills 23236 (5107 identical/needless, 22%); hd_hw_tex copies 337; partial-check refused 1522; HD pictures upload 231.5 ms, 0.00 MB (window splits)
== totals sd-1214-run48.log: slow 3108 of 22500 = 13.8%; windows with garbage `HD MB uploaded` 75/75; refills 17847 (4046 identical/needless, 23%); hd_hw_tex copies 397; partial-check refused 1054; HD pictures upload 167.4 ms, 0.00 MB (window splits)

== like-for-like (same scene class in BOTH runs): slow composes
  scene    |   sd-1214-run47.log | sd-1214-run48.log
    battle |     861/18600  4.6% |   603/13800  4.4%
     other |      16/600   2.7% |     61/900   6.8%
        ui |     815/5700  14.3% |  2443/7500  32.6%   <- 2264 of the 2443 are the
                                                            run48-only shop stretch
  workload shapes (eng,A-el,B-el,quads) in BOTH runs:
                (1, 3, 8, 3)  |  40/300  13.3% |  39/600   6.5%
                (1, 4, 8, 2)  |  56/300  18.7% |  36/300  12.0%
                (1, 4, 8, 6)  |  19/300   6.3% | 27/1500   1.8%
                (2, 4, 8, 7)  |   1/300   0.3% |  22/300   7.3%   <- the 3 shapes worse
                                                                    in run48 are small
         TOTAL shared shapes  | 248/5100  4.9% | 176/6000  2.9%
  windows of shapes only one run saw: run47 1444 slow, run48 2932 slow (excluded)

  win  line  scene    slow   %  worst  ms slow/nrm  eng  A-el B-el  qd  hdUp ms/MB
  run47's menu stretch:
   54 26426  ui        205  68   56.4   27.6/13.5  1.40  3.9  5.9 1.3  0.7/0.00
   55 27079  ui        181  60   67.2   41.5/10.4  1.29  3.2  2.3 0.1  0.5/0.00
   56 27545  ui         74  25  118.9   40.8/11.4  1.26  1.1 21.1 1.9  3.8/0.00
   57 28042  ui         65  22   99.7   44.3/9.5   1.26  2.0 14.5 0.4  1.5/0.00
  run48's shop stretch (rows 55-59 the screen class run47 never played):
   55 29087  ui          0   0   24.5    0.0/23.7  1.00  3.9  0.0 0.0  0.1/0.00
   56 29759  ui        140  47   26.1   25.6/24.2  1.00  4.0  0.0 0.0  0.1/0.00
   57 30408  ui        274  91   26.9   25.9/24.3  1.00  3.7  0.0 0.0  0.2/0.00
   58 31136  ui        282  94   26.7   25.9/24.5  1.00  3.7  0.0 0.0  0.1/0.00
   59 31789  ui        278  93   27.1   26.2/24.5  1.00  3.9  0.0 0.0  0.2/0.00
  (hdUp: `HD pictures upload` ms/MB from the window-thread split; its MB is always
   0.00 because of finding 1 above.)
```

## Tests

```
$ sh tools/tests/slow2d_compare_test.sh
slow2d_compare_test.sh: PASS -- sabotage caught (SLOW2D_SABOTAGE=1 changes the totals and this check notices)
slow2d_compare_test.sh: PASS -- the tool's totals match grep/awk on both logs
```

No game code changed, so there is no lever and no game-side test (the fix branch did
not trigger). The test checks the tool's parse against plain grep/awk on both logs and
that its sabotage mode (drops every 10th window) is caught.

## Risks

- The HD columns (refills, replMB, hw-cop, parRef, culprits) are joined from the
  nearest report lines; the report families count 300 composes vs 300 frames vs 300
  syncs, so their windows do not align exactly. They are context only -- the verdict
  stands on the `2d spikes` fields themselves and on the scene/shape tables, which
  agree with each other.
- Scene classes come from the top-3 refill names; the workload-shape table needs no
  join and reaches the same conclusion.
- The shop screens' 24 ms composes are content run47 never played, so "the screen is
  heavy" vs "the mod made it heavy" cannot be separated from these two logs alone
  (finding 2); every footprint and on-demand counter says the mod's textures were not
  even read in those windows.

## Commits

- 30f7da73 tools: slow2d_compare.py + tools/tests/slow2d_compare_test.sh
- this commit: SLOW2D_REPORT.md
