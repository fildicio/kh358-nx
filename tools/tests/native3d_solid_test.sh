#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# native3d_lean: native3d_deko3d.c's own state_for (cut from the file, with deko3d's header) gives a KEY_SOLID draw's targets; a
# software blender runs random lists of solid and translucent pixels through the old states and the lean ones, and
# native3d_pack.hlsl's arithmetic must give the same picture. The sabotages must FAIL.
#     tools/tests/native3d_solid_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/native3d_solid"
n="$root/port/host/switch/native3d_deko3d.c"
mkdir -p "$out"
{
    sed -n '/^static const int target_output/p' "$n"
    for f in "blend(DkBlendState" "polygon_targets(State" "solid_targets(State"; do
        awk -v f="static void $f" 'index($0, f) == 1 {on = 1} on {print} on && /^}/ {exit}' "$n"
    done
} > "$out/cut.h"
build() { cc -O2 -std=gnu11 -Wall -Wno-unused-function -I"$out" -I"$root/third-party/deko3d/include" -I"$root/port/host/switch" "$@" "$root/tools/tests/native3d_solid_test.c"; }
build -o "$out/t" || exit 1
"$out/t" || { echo "native3d_solid_test.sh: FAIL"; exit 1; }
for s in SAB_NOBLEND SAB_FIRSTKEPT SAB_TRANSLUCENT; do
    build -D$s -o "$out/s" || exit 1
    if "$out/s" > /dev/null; then echo "native3d_solid_test.sh: sabotage $s PASSED (it must FAIL)"; exit 1; fi
done
grep -q 'opaque_key | (n3.lean ? KEY_SOLID : 0), opaque_reference, second_key' "$n" || { echo "native3d_solid_test.sh: KEY_SOLID is not on the two-pass opaque draws"; exit 1; }
[ "$(grep -c 'KEY_SOLID' "$n")" = 3 ] || { echo "native3d_solid_test.sh: KEY_SOLID used somewhere this test does not know"; exit 1; }
echo "native3d_solid_test.sh: PASS (3 sabotages caught)"
