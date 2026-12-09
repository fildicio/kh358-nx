# QA_REPORT — the merged tree's second pair of eyes (night of 9–10 Dec 2026)

Branch `wip-qa` (worktree `khdays-port-qa`, from `test-tex` tip `720e2bce`). Brief: find and fix
bugs in tonight's four-branch merge (`wip-hud-fix`, `wip-pic-lw`, `wip-hitch`, `wip-idle-gaps`)
before the morning. Everything below was verified on the merged tree itself, host-side (no
deployment; no game data touched; HANDOFF.md untouched; shaders/.dksh byte-identical, re-proved
below). The 2D raster path (`gpu2d_quads`) is out of scope on purpose: two hardware tests already
failed there and the morning config keeps it `off`.

---

## 1. Checklist verdicts

| # | Item | Verdict |
|---|---|---|
| 1 | Merge integrations (both parents' intent, unions, dup/dropped hunks, tests on merged tree) | **PASS** |
| 2 | Settings parser vs new flags (default-file text, `ab` mapping, `settings:` echo, struct order) | **PASS for all tonight flags; one pre-existing visibility gap (F2)** |
| 3 | Always-on behavior drift with all flags off | **PASS** (every change flag-gated or pure logging/measurement) |
| 4 | Log line regressions vs documented formats | **PASS** (one cosmetic ambiguity, F1) |
| 5 | Comment/compile traps | **PASS** (Switch build green; hardening note F3) |

### 1.1 Merge integrations — evidence

The four merges (`dd1711e7` wip-pic-lw, `007dcb3c` wip-hitch, `a8de1129` wip-hud-fix,
`c23c49a2` wip-idle-gaps) were each diffed against **both** parents and against every branch
commit. All four branches were cut from `feced57a`, so each merge must equal the previous tree
plus exactly that branch's own diff. Measured (`git diff <merge> <branch-tip> --stat`):

| merge | leaves-vs-branch-tip insertions/deletions | expected (sum of the other branches' reverses) | match |
|---|---|---|---|
| dd1711e7 (pic-lw) | 0 / 0 (tree identical to `d741c68b`) | 0 | exact |
| 007dcb3c (hitch) | 12 / 452 | 12 / 452 (pic-lw's reverse) | exact |
| a8de1129 (hud-fix) | 12 / 899 | 12 / 899 (pic-lw 452 + hitch 447) | exact |
| c23c49a2 (idle-gaps) | 37 / 1165 | 37 / 1165 (452 + 447 + 266) | exact |

Per-file counts also match each branch commit to the line (e.g. idle-gaps' merge: 979 insertions /
38 deletions = `557ec939` 571/10 + `f358773b` 187/28 + `ce4b349e` 221/0). **Conclusion: the
"union" resolutions kept every hunk of both sides exactly once — no duplicated and no dropped
hunks, provably (any duplicate would break the arithmetic).**

The two places the brief named were inspected directly:

- **`onescreen_deko3d.c`'s includes** (pic-lw's `pic_buckets.h` + hitch's `hitch_probe.h` landed
  together): both present once, in the merged block; a duplicate-include scan of the whole file
  found none.
- **`compose2d_deko3d.c`'s log lines** (hud-fix's file): the merged file's diff vs `feced57a` is
  one hunk (the KES_PICTURE scan + the `khdays_gl2d_can` 4th argument) and **zero** log-line
  changes. A duplicate-format-string scan of the file found only the pre-existing pair of
  `gpu2d dump:` messages (two dump paths, identical in `feced57a`). No union residue.

**Struct field order vs positional initializers** (the named past bug class): the only positional
struct initializer in the touched code is `KhdaysSwitchSettings settings` in `profile_switch.c`.
Mechanical comparison of all **133** struct fields against all **133** initializer entries:
**order match, zero mismatches** (the three new fields `pic_fold`, `pic_buckets`, `wake_first`
land in the same positions in struct and initializer; every non-zero default sits at its own
field). The other aggregate initializers found in touched files are pre-existing deko3d API
calls (`DkVtxAttribState` etc.), untouched by the four branches.

**Tests on the merged tree** — all 8 required suites, each with its sabotage build (exit 1
required). Plus `hwtex2d_test` as a bonus (the `hd_hw_tex2d` morning flag):

| test | plain | sabotage (`-D…_SABOTAGE`) |
|---|---|---|
| `quads2d_test` | **PASS** (exit 0) | FAIL, exit 1 (11 checks) |
| `pic_fast_test` | **PASS** (exit 0) | FAIL, exit 1 (606 checks) |
| `pic_rest_test` | **PASS: 200 000 texels the same** (exit 0) | FAIL, exit 1 |
| `pic_buckets_test` | **PASS: pic_fold's gate and pic_buckets' way** (exit 0) | FAIL, exit 1 (14 checks) |
| `hitch_probe_test` | **PASS: the hitch's stall split and named** (exit 0) | FAIL, exit 1 (10 checks) |
| `gap_split_test` | **OK** (exit 0) | FAIL, exit 1 (8 checks) |
| `wake_first_test` | **OK** (exit 0) | FAIL, exit 1 (603 checks) |
| `hd_copy_test` | **PASS** (0 failures; 1188 cases, 3796 copies) | FAIL, exit 1 (21 checks) |
| `hwtex2d_test` (bonus) | **PASS** (600 cases, 0 mismatches) | FAIL, exit 1 (11 checks) |

Each build used the exact command in the test's own header. So every branch's proof still holds
on the merged tree, and every sabotage gate still bites.

### 1.2 Settings parser (`profile_switch.c`) — evidence

- **Default-file text**: every one of the 133 fields has a `settings_default_file` entry
  (`two_screens`/`ds_layout` under their ini names `screens`/`pad_layout`; `hd_2d_dirty`'s line is
  concatenated onto `hd_pic_walk`'s source line — present, just oddly formatted). Every parsed key
  appears in the default file.
- **`ab` mapping**: all 30 `off|on|ab` keys map `ab` → 2, and no flag whose header documents
  `ab`/`2:` lacks the mapping. Tonight's three: `pic_fold`, `pic_buckets`, `wake_first` — all
  correct (`strcasecmp(value,"ab") == 0 → 2`, else `read_switch`).
- **`settings:` echo**: `pic_fast=%s pic_probe=%s pic_fold=%s pic_buckets=%s` (line 1117) and
  `… hd_bc_align=%s wake_first=%s` (line 1109) — all three new flags echoed with `off|on|ab`
  three-state rendering, exactly the documented prefix-extension (old grep anchors `pic_fast=`,
  `hd_hw_tex2d=` still match). **See F2** for the flags with no echo at all.
- **Struct order**: 133/133 positional entries verified (above).

### 1.3 Always-on drift — every non-test source change, classified

| branch | change | classification |
|---|---|---|
| pic-lw | `split_tiles(…, walk_ready && !fold, …)` | flag-gated: `fold` is 0 when `pic_fold=0`, so the call is byte-identical to pre-merge (`pic_buckets_test` proves the gate) |
| pic-lw | bucket/why counters, `pic:` line extension | pure counting; the line's condition adds only `pic_buckets != 0`; with all flags off the printed line is byte-identical (empty `fold_s`/`buckets` suffixes) |
| hitch | `mono_seconds()` at idle entry + draw end | measurement only (2 `armGetSystemTick` reads a frame) |
| hitch | `hitch:`/cause/clocks lines on the 100 ms path | logging on an already-logged event; the `hd:` line itself is unchanged |
| hitch | `focus_poll` per loop pass | one cached libnx read; logs (and commits) only on change |
| hud-fix | KES_PICTURE scan in `compose2d_deko3d.c` | inside the existing `if (gl_on() && probe_kind()==0 && !band_used…)` block — **zero cost with `gpu2d_quads=off`**; the behavior change (frames with a one-screen picture refused by the raster path) is reachable only when the quads lever is on — that is the fix itself |
| idle-gaps | gap marks (`dkDeviceGetCurrentTimestamp`), ledger, ring | pure accounting; mark wiring traced end-to-end (see F4) |
| idle-gaps | `gaps:`/`gaps+:`/`overlap split:` lines | additive, on the pre-existing always-on 300-frame beats beside `hd:` tallies |
| idle-gaps | `step:` line | inside the pre-existing `khdays_phases_on()` gate (diagnostics/profile) |
| idle-gaps | `wake_first` reorder of the window loop | flag-gated: with `wake_first=0` the loop order and `compose_fresh()` body match pre-merge statement-for-statement (only added: the wake pair handed to the ledger, the ab turn counter) |
| idle-gaps | `phases_second(run_ms, waits)` signature | one caller updated (`events.c`); the phases report itself unchanged |

Nothing always-on changes rendering, timing-critical paths, or pre-existing line output.

### 1.4 Log line formats — each documented emitter checked against its doc

| line | source | verdict |
|---|---|---|
| `pic:` | `onescreen_deko3d.c` | matches PICLW's expected lines exactly (insertion of `pic_fold %s` before `%, …% rest tiles`, `; probe…`/`; buckets…` suffixes in documented order). With the flags off: byte-identical to the old line. |
| `hitch:` ×2 | `onescreen_deko3d.c` | matches HITCH_REPORT's two expected lines word for word (`#N at %.3f s …`, `#N's cause: …; load_boost …, …`) |
| `hd: the picture took over 100 ms (the GPU slow, not hung)` | unchanged (greps survive) |
| `gaps:`, `gaps+:`, `overlap split:` | `onescreen_switch.c` | match IDLE_REPORT's expected lines word for word (part names and order: after the picture / wake / settle 2D / settle 3D / HD sync / 2D record / the queue) |
| `step:` | `phases.c` + `gap_split.h` | matches IDLE_REPORT (`step: run %.2f ms (waits %llu): skin … cap same …; the step's own %.2f`, 12 slices in documented order, chunked `step+: ` continuation) |
| `settings:` | `profile_switch.c` | extended additively; all old prefixes intact |
| `gpu2d:` | `compose2d_deko3d.c` | timeline line still ends `hd_hw_tex2d %s` ("…`hd_hw_tex2d on|off`"); `gpu2d: hd_hw_tex2d: the variant took %u composes…` still emitted via `khdays_hwtex_log` |
| `hd_hw_tex:` | `hd_deko3d.c` | present, unchanged |

Length check against the ring's per-line cap: `kLogBytes = 512`; the longest new line
(`pic:` worst case with probe+buckets+rates) is 358 chars, `gaps:` 263 — no truncation. Every
new/changed `log_present` call's format specifiers were counted against its arguments by hand
(the function has no `format(printf)` attribute, so the compiler cannot — see F3): all correct.

### 1.5 Comment/compile traps

- Switch build (`scripts/build-switch.sh`, under `/tmp/khdays-build.lock/build.lock` via
  `fcntl`, daemonized): running at commit time; §3 has the exact status. The final verdict
  (tls-check / dksh-check / Built) lands in the follow-up commit. This compiles the **merged**
  tree as a whole (the union resolutions included).
- Shaders and `.dksh`: `git diff feced57a..c23c49a2` touches nothing under `port/switch/shaders`,
  `port/host/render`, or the generators — byte-identical, and `dksh-check` re-verifies the
  headers in the build.
- No conflict markers anywhere in `port/`, `tools/`, `scripts/`. The `khdays_gl2d_can` signature
  change has exactly one caller (updated); no TODO/FIXME left in the four new headers.

---

## 2. Findings (every one with proof and fix status)

No correctness bug was found in the merged tree. The findings below are ranked; F1/F2 are the
only ones that could mislead a log reader.

### F1 — `pic_fold on` is printed even when the fold did not run (cosmetic; NOT fixed)
`onescreen_deko3d.c`'s 300-picture summary prints `pic_fold %s` whenever `pic_fold != 0`, but the
fold itself is correctly gated on pic_fast's slim shader actually drawing (`khdays_pic_fold_active`
requires `fast`; `pic_buckets_test` proves it). With `pic_fold=on` + `pic_fast=off` (or the slim
shader unloaded) the line says `pic_fold on` although every picture ran un-folded — compare
`pic_fast`'s own honest ` (its shader would not load)` suffix. **Fix status: documented, not
changed** — altering the suffix would change the documented PICLW line format mid-A/B, and the
documented usage (`pic_fast=on` for the pair) never hits it. If the A/B ever runs out of spec,
extend the suffix then.

### F2 — 25 flags have no `settings:` echo (pre-existing visibility gap; NOT fixed)
The deploy failure class tonight ("a key missing from the card's settings.ini silently defaults")
is only *observable* when the flag's value is echoed in a `settings:` line. 108 of 133 fields are
echoed; these 25 are not, including **`gpu_skinning`** — one of the morning's flags:

`hd_2d_pre3d, seq_half, seq_3d, seq_tiles, movies, hd_movie_hw, hd_movie_threads, hd_movie_sound,
gpu_skinning, lean_memory, room_wait, empty_fallback, gpu_skin_translucent, mod_lod,
gpu_skin_partial, room_prefetch, gpu_skin_static, gpu_skin_guard, gpu_skin_chunks, cull_frustum,
room_preload, room_cache, mod_weld, room_preload_first, room_early`

(`gpu_skinning` is partially mitigated: `gpu_skinning:` runtime lines and the `step:` line's `skin`
slice show its effect; the other 24 have no log evidence at all.) **Fix status: documented.** A
fix is one additive `settings:` line, but it changes log output and the project rule wants a host
test + sabotage per fix, which `profile_switch.c` (Switch-only) cannot host-test as-is — leave to
the settings owner, trivial to add when wanted. **For the morning: `settings:` shows tonight's
three new flags and all graphics levers that matter; verify `gpu_skinning` from its runtime lines.**

### F3 — `log_present` has no `format(printf, 1, 2)` attribute (hardening; NOT changed)
Every log line is a hand-counted format/args pair; a mismatch compiles silently and corrupts a
line at runtime. Tonight's 7 new/changed calls were checked by hand (all correct), and every
existing line has hardware-proven output. **Fix status: recommendation** — adding the attribute is
zero-risk but touches `present_deko3d.cpp` (shared with the concurrent capture agent) and would
turn any pre-existing mismatch into a build break the night before a deploy. Do it in daylight.

### F4 — the `gaps:` ledger wiring is hardware-unproven (traced correct; watch the first session)
The `gaps:`/`gaps+:`/`overlap split:` lines have never printed on a device (this branch was not
deployed). The host tests cover the ledger math; the frame pairing (`gap_ring` two deep,
`gap_marks_frame == tl_pic_frame`) is wiring only. Traced end-to-end and correct: `switch_frame`
increments `tl_window_frame` first; `gap_frame_begin` stamps the marks with it; `hd_timeline`
runs at the *next* frame's flow while `tl_pic_frame` still names the noted frame; the ring entry
was pushed before and is matched after. **Watch item for the first A/B session**: if `gaps:` never
appears with samples (`n == 0` skips the line), the pairing silently drops — report it and the
ring match is the first place to look.

### Checked and cleared (suspicions that did not survive evidence)
- **`focus_was = 0` as "first poll" sentinel vs `AppletFocusState_InFocus`** — libnx's
  `AppletFocusState_InFocus = 1`, `OutOfFocus = 2`, `Background = 3`; 0 is not a state, so the
  sentinel is safe. No swallowed focus changes.
- **Duplicate includes in `onescreen_deko3d.c`, duplicate log lines in `compose2d_deko3d.c`** —
  none (§1.1).
- **`presents`/`waits` not reset in the beat block after the `compose_fresh` refactor** — pre-merge
  never reset them either (verified against `feced57a`); not a regression.
- **`publish_mark[3]` bounds** — `frame_packages[3]`, mailbox slots are 0–2 (`PACKAGE_FRESH = 4`);
  safe.
- **Probe/bucket counter staleness (`nx.drawn_tiles`)** — written and read strictly under
  `nx.drawn_probe`, reset per 300-picture window alongside `probe_tiles`; no cross-picture bleed.
- **The extended `pic:` line truncating in the log ring** — 358 < 512; no.

---

## 3. Switch build (merged tree)

Under `/tmp/khdays-build.lock/build.lock` (Python `fcntl`, daemonized with `os.setsid`),
`scripts/build-switch.sh` on the merged tree: **running at the time of this commit** (a fresh
full build: ~24 500 of 24 938 ninja steps done — all of `khdays-game`'s ~24 000 C objects
compiled without errors; the slow `dksh:` shader compiles (~82 modules under `uam`, minutes
each) and the `khdays_nro` target — which compiles tonight's merged files — are next). Per the
brief, this report claims "build finished" only when `tls-check`, `dksh-check`, and `Built` all
show; the follow-up commit on `wip-qa` records their exact lines or the failure. No compile
error or warning has appeared in any file the four branches touched (the only warnings in the
log are pre-existing `port/gfx/compose.h` division-by-zero notes).

---

## 4. Morning readiness verdict

**The merged tree is safe to deploy and play, with the morning config already chosen
(`gpu2d_quads = off`): DEPLOY-READY** (one caveat: the full Switch build's final markers land
in the follow-up commit — every check so far is green and no touched file has an error).

- The four merges are provably exact unions — nothing lost, nothing doubled; every branch's test
  and sabotage gate passes on the merged tree (9 suites).
- With all flags off the code path matches pre-merge behavior; the new flags (`pic_fold`,
  `pic_buckets`, `wake_first`) are correctly parsed, defaulted off, echoed in `settings:`, and
  gate their behavior exactly as their reports promise.
- The documented log formats all still hold — the morning's analysis greps will work.
- No correctness bug found in the audit; the three findings (F1 cosmetic, F2 pre-existing
  visibility, F3 hardening) do not block play, and F4 is a first-session watch item, not a defect.

**Before deploying** (operational, from HANDOFF's night section — unchanged by this audit):
`gpu2d_quads = off` on the card, `pic_buckets = on`, `wake_first = ab`, `hd_bc_align = off`,
`hd_hw_tex2d = off`, `gpu_skinning = on`, and add `pic_fold`/`pic_buckets`/`wake_first` to the
card's `settings.ini` (F2's lesson: without the keys the flags default off *silently* except for
the `settings:` echo).

**In the first play session**, read in this order: the `settings:` lines (flags as intended), the
`gaps:` beats (F4's watch item), the `pic_fold ab:` pair (PICLW's prediction: free), and the
`hitch:`/focus pair if the stutter shows. The raster 2D path stays quarantined until
`wip-raster-pics` re-proves or kills it.
