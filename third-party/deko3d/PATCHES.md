# deko3d in this repo (AI-assisted, T101)

deko3d **0.5.0**, the same version as the devkita64 image's `libdeko3d.a` (`include/` is
byte-identical to `/opt/devkitpro/libnx/include/deko3d.h`), built from source by
`CMakeLists.txt` as the static library `deko3d_patched`. Only `include/`, `source/`,
`generated/` and `LICENSE` are kept.

- `include/`, `source/`, `LICENSE`: https://github.com/devkitPro/deko3d tag `v0.5.0`.
- `generated/`: what upstream's Makefile writes with devkitPro's dekotools (`dekodef`,
  `dekomme`), which the devkita64 image does not ship. Taken from
  https://github.com/centollOS/SwitchWakerHD `runtime/third_party/deko3d/generated/` at
  `44dc0e2` (built from the same v0.5.0 sources). Regenerate only if a `.def`/`.mme` changes.

Every change to upstream is marked `jak-switch patch N`. Both bugs were found and
documented by SwitchWakerHD (`runtime/third_party/deko3d/PATCHES.md` there) and are still
unfixed upstream (checked 2026-10-24, master `373bfd4`).

1. **Separate alpha destination factor** (`source/maxwell/gpu_3d_state.cpp`,
   `dkCmdBufBindBlendStates`): upstream writes `dstColorBlendFactor` into `FuncAlphaDst`,
   so any blend state whose `dstAlphaBlendFactor` differs from `dstColorBlendFactor`
   wrote the wrong framebuffer alpha. Here that is `dk_state.cpp` StdAlpha, PremulAdd,
   Fix128Add, Fix64Sub and SrcAlphaSub (all `dstA=Zero`; only DstAlphaAdd is unaffected)
   and the ocean flush passes (`dk_ocean_flush.cpp` kBlendStdAlpha/kBlendAlphaOnly),
   whose alpha the envmap pass then reads via `DkBlendFactor_DstAlpha`.
2. **Control memory chunks lost on clear** (`source/dk_cmdbuf.cpp`, `CmdBuf::clear`):
   used control chunks (1 KiB each) are a list, newest first. `clear()` linked only the
   newest to the free list, leaking every older one each time a recording needed more than
   one chunk. `dkCmdBufClear` runs every frame here (`dk_device.cpp`), so the heap shrinks
   over a long session.

## khdays-port's copy (AI-assisted, 29 Nov)

Copied from jak-project-nx's `third-party/deko3d` as it stood. Its `source/dk_queue.cpp`
also carries the change marked `jak-switch patch 3` there (not in the list above): a gpfifo
append or a channel kickoff that fails is drained (the oldest in-flight fence, 250 ms) and
retried up to 12 times before the queue is given up, each retry a `printf` line; plus a
per-second `printf` of gpfifo entries, kickoffs and retries ("J7"). One change of this
port's own:

3. **`source/gpu_error.cpp`, `Queue::checkError`: the error's details go to stderr whatever
   the build type.** Upstream prints them through its private warning macro
   (`source/dk_private.h`), a no-op under `NDEBUG`, so the release build this port links said
   nothing about what killed a queue. Here every one of those lines is also
   `fprintf(stderr, "[deko3d] …")` and flushed; the port keeps stderr in `logs/stderr-*.log`
   and stdout in `logs/stdout.log` (the retry lines).

4. **`source/maxwell/gpu_compute.cpp`, `ComputeQueue::initQmd` (marked `khdays patch 5`, as
   jak's `dk_queue.cpp` already uses 4): every compute launch invalidates the SMs' caches.**
   Upstream turns on `sm_global_caching_enable` but sets none of the QMD's six
   `invalidate_*` bits, and `dkCmdBufBarrier`'s invalidates are 3D-engine methods. So a
   dispatch could read a stale L1 copy of memory the CPU had rewritten since the previous
   frame. On hardware, whole 8x4 warps of the GPU-drawn HUD came out with another frame's
   or another picture's program (seqcheck, 5 Dec). Mesa's nouveau sets all six bits on
   every launch; so does this copy now.

This port's side of it, in `port/host/switch/`: `compose2d_deko3d.c` and
`raster3d_deko3d.c` ask `dkQueueIsInErrorState` (in the stock 0.5.0 header) before every
submit and after every fence wait, so a faulted queue is refused and the CPU takes the 2D
or the 3D, where before the next `dkQueueSubmitCommands` on it aborted the game
(`0x367`).
