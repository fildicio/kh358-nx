#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# skin_fast.comp against skin_lean.comp: both kernels' own text compiled as C++, the same requests through both. The
# sabotages must FAIL.     tools/tests/skin_fast_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/skin_fast"
mkdir -p "$out"
cut_shader() {
    perl -0pe 's/^#.*\n//mg; s/^layout\(binding.*?^\} \w+;//msg; s/^layout\(.*\n//mg; s/\b([iu]?vec[234])\(/mk_$1(/g;
        s/\bout (vec[23]|float) /$1 &/g' "$root/port/switch/shaders/$1"
}
build() { c++ -std=c++17 -O1 -w -ffp-contract=off -I"$out" "$@" "$root/tools/tests/skin_fast_test.cpp"; }
cut_shader skin_lean.comp.glsl > "$out/old.inc"; cut_shader skin_fast.comp.glsl > "$out/right.inc"
cp "$out/right.inc" "$out/new.inc"
build -o "$out/t" || exit 1
"$out/t" || { echo "skin_fast_test.sh: FAIL"; exit 1; }
n=0
for s in 's/if \(lit_mode != LIT_FILL\)/if (true)/' 's/, joint_count\) \* 64u/, joint_count) * 0u/' 's/c \/= total;//' \
         's/lit_at \+ i2 \* LIT_VERTEX\);/lit_at + i1 * LIT_VERTEX);/' 's/kx = stf\(pa \+ OFF_P_SIDE\) \* 0\.5/kx = 1.0/' \
         's/one != 0u/false/ if 0; s/place\(v2, viewport\)/place(v1, viewport)/'; do
    perl -pe "$s" "$out/right.inc" > "$out/new.inc"
    cmp -s "$out/right.inc" "$out/new.inc" && { echo "sabotage $s changes nothing"; exit 1; }
    build -o "$out/s" || exit 1
    "$out/s" > /dev/null && { echo "skin_fast_test.sh: sabotage $s PASSED (it must FAIL)"; exit 1; }
    n=$((n + 1))
done
cp "$out/right.inc" "$out/new.inc"
build -DSKIN_FAST_SABOTAGE_ONE -o "$out/s" || exit 1
"$out/s" > /dev/null && { echo "skin_fast_test.sh: the one-joint sabotage PASSED (it must FAIL)"; exit 1; }
echo "skin_fast_test.sh: PASS ($((n + 1)) sabotages caught)"
