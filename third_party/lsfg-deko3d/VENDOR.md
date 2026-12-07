# VENDOR.md — lsfg-deko3d (vendored)

Lossless Scaling frame-generation library for deko3d, vendored unmodified.

## Upstream

- **Project:** lsfg-deko3d (the `third_party/lsfg-deko3d` / DKFrameGenerator
  library from the Cemu Nintendo Switch port; also used by celosia-nx,
  gow-collection-nx and DrasticDS_nx).
- **Source repo:** https://github.com/NaGaa95/Cemu-nx
- **Upstream path:** `third_party/lsfg-deko3d/`
- **Commit:** `2979481dfd2e1933e453af8a6e8e6f1476538530`
  (branch `main`, "Bump version to 1.3.4", 2026-11-24)
- **Tree (this folder upstream):** `766fa005bb426c4d4ebf71e87dd97ade86d0e1fc`
- **Retrieved:** 2026-12-07 via `git clone --sparse` + GitHub API, files copied
  verbatim (byte-identical to upstream; no local modifications).

Alternative upstreams that were NOT needed (the first source worked):
https://github.com/lemasterxar5/celosia-nx and https://github.com/NaGaa95/DrasticDS_nx.

## License

- **GPL-3.0-or-later.** Every source/header file carries an
  `SPDX-License-Identifier: GPL-3.0-or-later` header
  (Copyright 2026 PalindromicBreadLoaf). `CMakeLists.txt` carries
  `SPDX-License-Identifier: GPL-2.0-or-later` (also Copyright 2026 Dolphin
  Emulator Project); GPL-2.0-or-later code may be combined under GPL-3.0-or-later,
  so the vendored tree as a whole is GPL-3.0-or-later.
- Upstream ships no LICENSE/COPYING file inside this folder; the full GNU GPL
  v3 text is provided here as `LICENSE` and the per-file SPDX headers (which
  grant the "-or-later" option) are preserved untouched.
- This folder is GPL-licensed and deliberately kept isolated so the default
  build of this MIT repository stays MIT-clean.

## Shaders / proprietary material

The compute shaders used with this library are extracted from the user's own
copy of Lossless.dll (Lossless Scaling is proprietary); they are never
committed to this repository and never shipped — see `.gitignore` in this
folder.

## MISSING files

None. All 33 files present upstream at the commit above were retrieved.
