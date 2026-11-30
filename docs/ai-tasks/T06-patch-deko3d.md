# T06 — Patch deko3d (the dkCmdBufClear leak + the alpha blend factor)

Size: a build evening. Stock deko3d 0.5.0 has two known bugs this port pays for; both are
fixed in the local reference: `/Users/filippo/.local/share/deko3d-ref/github/switchwaker-hd/
runtime/third_party/deko3d/PATCHES.md` (the bugs, the diffs, the build steps).

## Do

1. **First the pending measurement** (HANDOFF item 19): with T04's truthful print (or
   `svcGetSystemInfo` directly), read free memory at minute 1 vs minute 10 of one session.
   The port clears the command buffer per frame (grep `dkCmdBufClear` in
   `port/host/switch/` for today's sites — item 19 listed `compose2d_deko3d.c:1059/:1390`,
   `onescreen_deko3d.c:475`, `raster3d_deko3d.c:805`; the file has moved since). A real fall
   ⇒ the leak is live. No fall ⇒ item 19 closes — and the alpha patch still stands alone.
2. **Bug 1 — `dkCmdBufClear` leaks control memory**: only the newest 1 KiB control chunk is
   recycled; a per-frame clear leaks every recording that needed more than one chunk (menu
   compose lists are the likely payer). Fix per PATCHES.md.
3. **Bug 2 — separate alpha blend factor ignored**: `dstColorBlendFactor` is written into
   the alpha destination slot; framebuffer alpha is wrong whenever the two differ. Harmless
   to today's picture, poison to any future `DkBlendFactor_DstAlpha` use or alpha readback.
   Fix per PATCHES.md.
4. Ship the patched libdeko3d with the port; keep `THIRD_PARTY_NOTICES.md` truthful (it
   already tracks the deko3d notice — note the local patch there).

## Acceptance

- 10-minute free-memory delta ≈ 0 with per-frame clears on.
- One `hd_2d_dump = on` run: the canary still reads `ff00ff` at slot 1 — the patch changed
  nothing visually.
