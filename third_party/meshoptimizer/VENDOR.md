# VENDOR.md — meshoptimizer (vendored)

meshoptimizer, vendored unmodified, only the sources the port links (the mod
models' LOD: `meshopt_simplify` and the vertex-fetch remap that compacts the
vertices it keeps), MIT licensed (LICENSE.md).

## Upstream

- **Project:** meshoptimizer by Arseny Kapoulkine (zeux).
- **Source repo:** https://github.com/zeux/meshoptimizer
- **Tag:** `v1.3`, commit `9e1f07b159d3cb777f1c67ed31fc11fd117986f4` (2026-09-25).
- **Retrieved:** 2026-12-08 via the release tarball
  (`https://github.com/zeux/meshoptimizer/archive/refs/tags/v1.3.tar.gz`), files
  copied verbatim (byte-identical to upstream; no local modifications).

## Files

- `LICENSE.md` — upstream's MIT license.
- `src/meshoptimizer.h` — the API (also the C++ wrappers used).
- `src/simplifier.cpp` — `meshopt_simplify` (the LOD).
- `src/vfetchoptimizer.cpp` — `meshopt_optimizeVertexFetchRemap` (the remap the
  LOD compacts vertices with).

SHA-256 of the copies:

```
e3688ef553f603391747895a5c221ef1528574cc7f8173782417a96cb531f61b  src/meshoptimizer.h
719303b6970398631e30724e8eebc6cd2e7e08b67fe8ab7cbf7eecafdaa08616  src/simplifier.cpp
aa534bb8150ca27ae229c58a0dc51f85f9acccbc5d4214f4c82edd91fc08e478  src/vfetchoptimizer.cpp
f03037ca7bad1e3eb7f4a63fa6084a8baabd5ba30d3c239a9a7f35705d873e26  LICENSE.md
```

Not vendored (not linked): the rest of upstream's `src/`, its tools and demos.
`meshopt_remapVertexBuffer`/`meshopt_remapIndexBuffer` live in upstream's
`indexgenerator.cpp` and are deliberately not taken: `model_lod.cpp` applies the
remap itself, so the carrying of every per-vertex attribute is the port's own
small, checked loop (tools/tests/mod_lod_test.cpp).
