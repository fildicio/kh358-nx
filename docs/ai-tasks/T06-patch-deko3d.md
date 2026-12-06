# T06 — Patch deko3d (the dkCmdBufClear leak + the alpha blend factor)

**STATUS (2026-12-01, audit): DONE and already deployed — only the acceptance measurement
remains.** The patches were vendored and linked before anyone re-opened this task:

- `third-party/deko3d` holds deko3d 0.5.0 built from source (zlib; its own `PATCHES.md`
  marks every change):
  - **jak-switch patch 1** (`source/maxwell/gpu_3d_state.cpp:130`): `dstAlphaBlendFactor`
    written into `FuncAlphaDst` (was `dstColorBlendFactor`) — the separate alpha
    destination blend factor bug, poison to any `DkBlendFactor_DstAlpha` use or alpha
    readback.
  - **jak-switch patch 2** (`source/dk_cmdbuf.cpp:65`): `CmdBuf::clear` walks the used
    chunk list to its end and links ALL of it into the free list — the stock bug recycled
    only the newest 1 KiB control chunk and leaked the rest on every per-frame clear
    (verified correct against the switchwaker-hd reference fix, 2026-12-01).
  - Plus the T05-era diagnostics: a failed channel kickoff / gpfifo append is drained and
    retried instead of aborting, and a queue fault says on stderr what it was.
- Linked as `deko3d_patched` in place of the devkitA64 image's `libdeko3d.a` since
  `1856ba21` (29 Nov night, `port/switch/CMakeLists.txt:634`).
- **Containment:** the build dir's `libdeko3d_patched.a` is Nov 30 21:15; every card build
  after it — perf1 (21:50), perf2 (22:04), **perf3 (23:01, the deployed baseline)**, span,
  pre-span, staleshader, L1 — contains both fixes. `THIRD_PARTY_NOTICES.md` already tells
  the truth about it (lines ~291-295).

## What is left (one hardware session, no build)

1. The acceptance measurement (was "Do 1"): free memory at minute 1 vs minute 10 of one
   session (T04's truthful print, the `events.c` free-memory line). Expected now: delta
   ~ 0. If it still falls, the leak is NOT dkCmdBufClear — say so and hunt elsewhere (the
   compose's own kept-image allocations first).
2. The canary check: one `hd_2d_dump = on` run, canary still `ff00ff` at slot 1 (the
   patches changed nothing visually). Revert the dump after.

## Consequence for the record

The patched deko3d was live in the L1 build, so **the deko3d leak cannot explain the L1
run's session degradation** (scene 2 104->448 ms, presents thinning). Do not re-cite the
leak as that degradation's cause; the suspects are back to the compose kept-image
invalidation thrash, the L1 slowdown's own mechanism, or genuine content growth. The
scene-5 crash of the B2 night also happened with the patched lib — it was later cleared
as not-B2 anyway (HANDOFF 559+).
