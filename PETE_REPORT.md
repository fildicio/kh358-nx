# Pete's capture stopping the game (Agrabah, 11 Dec 19:56)

`stop: a call through a function reference with no native function: 0x20cc5a8 (from ?, 0x195f4ce1a4)`
(`evidence/session-tail.log:3892`, `evidence/sd-1211-1743-stderr.log`) when Pete catches Roxas.
Fixed on `fix-pete-crash` (27398cc1).

## What 0x20cc5a8 is

A **function start in the enemy overlays' shared column**, not in arm9 main. On the DS every
enemy class is an overlay loaded into one of six fixed RAM columns (`config/arm9/overlays/ov*/delinks.txt`);
ov233 (stalwart blade) and ov291 both live at home `0x020cbf20`, so both have a function at
`home + 0x688 = 0x020cc5a8`:

| overlay | function at 0x020cc5a8 | moved to (port) |
|---|---|---|
| ov233 | `Ov233_NotifyPartsThenBase` (0x3c) | `0x09770688` |
| ov291 | `Ov291_RequestSubState6AndLatchTarget` (0x4c) | `0x09b10688` |

It is the **completion-hook slot** the game calls when a follower is captured:
`Ov016_FollowerComplete.c` (decomp) fires "the completion hooks (ov233 020cc5a8 with the piece
and its kind, then ov022 020888b8 with 0/1)". The call is unconditional `bl 0x020cc5a8`: on the
DS it runs whatever class's code currently holds the column. ov016's reloc agrees:
`ov016/relocs.txt:73 from:0x0208040c kind:arm_call to:0x020cc5a8 module:overlays(233,291)`.

Not a Thumb/ARM bit issue: `kind:function(arm,...)`, the reference `0x20cc5a8` (bit 0 clear) is
right and `khdays_native_at` masks `& ~1` anyway.

## Root cause

The call is rewritten to `((void(*)(khdays_ref,int))KHDAYS_FN(0x020cc5a8u))(...)` —
`prepare.py`'s `overlay_dispatch` routes an address several overlays share through a thunk per
address, resolved at runtime by `khdays_function` → `khdays_native_at` via `ds_functions.c`.
Two things broke that resolution for **enemy-column** addresses:

1. **The function list lost the shared address** (the "why did prepare leave it out" part).
   Commit `3ff68493` ("any enemy classes together") moved each enemy overlay's symbols to a
   per-class place (`runtime_address`: ov291's hook `0x020cc5a8` → `0x09b10688`) and
   `ds_functions.append((runtime_address(m, n, a), ...))` lists them **at the moved address
   only**. The shared address — the one the game's calls and the thunks hold — has **no row**
   (`grep -c "0x020cc5a8" ds_functions.c` = 0), while every non-enemy shared address works
   because those overlays stay at home and their rows *are* at the shared address
   (e.g. `{0x020888ec, 22, ...}`, `{0x020888ec, 25, ...}`).
2. **The compensating fallback picked the wrong class.** `khdays_native_at`'s moved-overlay
   fallback (added in the same commit) scanned `n = 114..301` and returned the **first**
   loaded class whose DS home covered the address. `khdays_overlay_ended` keeps `loaded`
   ("its functions stay its own"), so at the crash ov114 — the first mission's class, unloaded
   at 7401.1 s (`session-tail.log:387`) — still answered first, although ov291 (Pete's class,
   started 7961.9 s, `session-tail.log:3572`) was the class loaded there last. The map
   `ov114_start + 0x688 = 0x09000688` lands **inside `Ov114_OnHit`** (0x570..0x76c) — no
   function starts there — the recursion found nothing, `khdays_function` stopped the game.
   The crash log's stack (`Ov002_SceneStep → Ov016_FollowerStep → Ov016_FollowerComplete →
   … → exit`) is exactly this lookup's stop path.

So: the target **is** code (ov233's and ov291's hook), it was left out of the function list at
the address the call uses, and the fallback's class choice was not the DS's.

## Fix (27398cc1)

At the translator/prepare/function-list level — the call runs, it is not skipped:

- **`port/tools/prepare.py`** — new `shared_function_rows(thunks, ds_functions)`: one
  `ds_functions` row per function several overlays share an address for, **at the shared
  address** (`{0x020cc5a8, 233, 0x3c, Ov233_NotifyPartsThenBase}`,
  `{0x020cc5a8, 291, 0x4c, Ov291_RequestSubState6AndLatchTarget}`), merged into the table in
  `main()`. Restores what `3ff68493` removed; the runtime's per-address loop already picks a
  row by module.
- **`port/runtime/core/overlays.c`** — `khdays_overlay_at` now answers a moved enemy overlay at
  its **DS home** too (the address the game's calls/data hold), keeping "the one loaded there
  last"; the fallback maps **that** class instead of the first in id order (same bug shape for
  a static initializer's reference). With ov291 loaded the hook resolves to
  `Ov291_RequestSubState6AndLatchTarget` and Pete's capture completes; when no class with a
  hook holds the column, `khdays_function`'s existing "left out" path (`e4f2bdf7`) skips the
  call instead of stopping, as before.

## Siblings (same gap, same fix)

Shared-address call sites whose candidates in enemy overlays had **no row at the shared
address** in the crash build (all covered by `shared_function_rows`):

| shared address | missing candidates | call site |
|---|---|---|
| `0x020cc5a8` | ov233 `Ov233_NotifyPartsThenBase`, ov291 `Ov291_RequestSubState6AndLatchTarget` | ov016 (Pete's capture — the crash) |
| `0x020cc64c` | ov214/ov264 `*_releaseHandles` | ov069 |
| `0x020cc6dc` | ov256 `Ov256_RemoveItemsFromScene` | ov069 (×2) |
| `0x020cc718` | ov123 `Ov123_InitNode` | ov069 |
| `0x020cdd60` | ov153 `Ov153_ConfigHw60Action49ThenAdvance`, ov245 `Ov245_DiveTick` | (thunked; its call sites' files) |

The non-enemy candidates (ov302 etc.) already had their rows (they stay at home). A latent
second shape of the same bug — the fallback mapping a static initializer's reference to the
wrong class's function — is fixed by the "loaded there last" selection.

## Tests (each fails without its half of the fix)

- **`port/tests/overlays_dispatch_test.c`** (registered as `khdays-overlays-dispatch` in
  `port/CMakeLists.txt`): drives `overlays.c` with a synthetic ROM table — ov114 started then
  ended, ov291 started (the crash's overlay history), ov233 later taking the column. Checks
  `khdays_native_at(0x020cc5a8)` returns ov291's hook (and ov233's after its load), that a
  column interior maps to nothing rather than to another class's function, and the
  `khdays_overlay_function_at` "left out" contract. With the old runtime it fails at the crash
  lookup; with the rows removed it fails the "left out" check (verified both ways).
- **`port/tools/prepare_test.py`** — `SharedFunctionRows` cases, incl. the five sibling gaps
  above: without the generator fix `shared_function_rows` does not exist (the tests error).

`python3 port/tools/prepare_test.py`: 8 tests OK. (On this Mac
`port/tools/references_test.py` errors on pycparser 2.23 < 3 — a pre-existing environment
issue, not related; it runs on the Windows host.)

## Rebuilding

The generated sources change (`build/port/gen-nx/ds_functions.c`), so `KHDAYS_GEN` must be
regenerated before the next Switch build — from the build worktree (its decomp submodule
checked out), the exact commands (what `scripts/gen-switch-sources.sh` runs; `--force` because
`sources.cmake` already exists and the script otherwise exits early):

```
cd ~/Desktop/khdays-port-arm7/port
python3 tools/prepare.py --out ../build/port/gen-nx --force
python3 ../scripts/normalize-gen-gcc.py ../build/port/gen-nx/rewritten
```

then the architect's usual incremental build (`scripts/build-switch.sh` with the existing
build dir). Nothing else in the build changes; no shader was touched and none needs it.

## Reproduce / verify on hardware

1. **Reproduce (old build)**: Agrabah, get caught by Pete (the follower capture event). The app
   closes; the log's last line is the `stop:` above.
2. **Verify (new build)**: same capture — Pete's completion hook runs (ov291's
   `Ov291_RequestSubState6AndLatchTarget`), the capture event completes and play continues.
   `KHDAYS_TRACE_OVERLAYS=1` shows `overlay 291 started` before the capture and no `stop:`. If
   the hook's class is genuinely absent the log shows one
   `overlays: a call into overlay N's function ... left out` line and play continues.
3. Regression watch: a mission with several enemy classes changing mid-fight (the moved-column
   selection), and the ov069 paths in the siblings' table (any capture/stage transition that
   routes through `020cc64c/6dc/718`).

## Secondary symptom (not fixed here, per TASK)

The window thread's deko3d User Break (`crash-1211-1956-pete.log`:
`dkQueueAcquireImage` raising during the exit) is a consequence of `stop()` exiting the process
while the window thread holds a queue image — it does not occur without the `stop:`.
