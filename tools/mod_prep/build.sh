#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Builds the offline mod_prep tool (tools/mod_prep/mod_prep.cpp) and, with --test, its proof
# (tools/tests/mod_prep_test.cpp, which links assets/src/gltf.cpp: it needs cgltf.h and stb_image.h,
# from KHDAYS_DEPS, default /tmp/mod_lod_deps, or a CMake build's _deps).
# Output: build/mod_prep/mod_prep (and build/mod_prep/mod_prep_test). Host only, never the Switch's.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT="$ROOT/build/mod_prep"
mkdir -p "$OUT"
CXX=${CXX:-c++}
MESHOPT="$ROOT/third_party/meshoptimizer/src"
$CXX -std=c++20 -O2 -o "$OUT/mod_prep" "$ROOT/tools/mod_prep/mod_prep.cpp" \
    "$MESHOPT/indexgenerator.cpp" "$MESHOPT/vcacheoptimizer.cpp" "$MESHOPT/vfetchoptimizer.cpp" \
    "$MESHOPT/simplifier.cpp"
echo "Built $OUT/mod_prep"
if [ "$1" = "--test" ]; then
    DEPS=${KHDAYS_DEPS:-/tmp/mod_lod_deps}
    $CXX -std=c++20 -O2 -I "$ROOT/assets/include" -I "$DEPS" -o "$OUT/mod_prep_test" \
        "$ROOT/tools/tests/mod_prep_test.cpp" "$ROOT/assets/src/gltf.cpp" "$ROOT/assets/src/image.cpp" \
        "$ROOT/assets/src/dds.cpp"
    echo "Built $OUT/mod_prep_test"
fi
