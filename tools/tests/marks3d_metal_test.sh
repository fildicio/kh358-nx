#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The shipped marks3d.comp.glsl (seq_marks) against the shipped raster3d.comp.glsl on this Mac's GPU, both targets word
# for word (marks3d_metal_test.m), and sabotages it must catch. Skipped where there is no Mac GPU, glslangValidator or
# spirv-cross. MARKS_REAL=<capture>: a captured mark's frames alone, compared and timed.
#     tools/tests/marks3d_metal_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/marks3d_metal"
sh="$root/port/switch/shaders"
for t in glslangValidator spirv-cross; do
    command -v $t > /dev/null || { echo "marks3d_metal_test.sh: SKIPPED ($t is missing)"; exit 0; }
done
[ "$(uname)" = Darwin ] || { echo "marks3d_metal_test.sh: SKIPPED (no Metal here)"; exit 0; }
mkdir -p "$out"
fail() { echo "marks3d_metal_test.sh: $1"; exit 1; }
build() { # name, flags
    clang -O2 -fobjc-arc -Wall -Wextra -Werror -Wno-missing-field-initializers -I "$root/port" $2 "$root/tools/tests/marks3d_metal_test.m" \
        -framework Foundation -framework Metal -o "$out/$1" || fail "build failed"
}
msl() { # shader, name, sed script: the uniform blocks get numbers of their own (Metal has one table for both kinds)
    sed -e 's/layout(binding = 0, std140) uniform/layout(binding = 8, std140) uniform/' \
        -e 's/layout(binding = 1, std140) uniform/layout(binding = 9, std140) uniform/' -e "$3" "$sh/$1.comp.glsl" > "$out/$2.comp"
    glslangValidator -V "$out/$2.comp" -o "$out/$2.spv" > "$out/$2.log" || fail "$2 does not compile"
    spirv-cross "$out/$2.spv" --msl --msl-version 30000 --msl-decoration-binding --output "$out/$2.metal" || fail "$2: spirv-cross"
}
build test ''
msl raster3d old ''
msl marks3d new ''
"$out/test" "$out/old.metal" "$out/new.metal"
rc=$?
[ $rc = 77 ] && { echo "marks3d_metal_test.sh: SKIPPED (no GPU)"; exit 0; }
[ $rc = 0 ] || fail "marks3d.comp does not draw what raster3d.comp does"
[ -n "${MARKS_REAL:-}" ] && exit 0
msl marks3d sab_add 's/how.z == 1u/how.z == 3u/'
msl marks3d sab_depth 's/depth >= (attr/depth > 16777215u + (attr/'
msl marks3d sab_mask 's/how.y < mask/how.y > mask/'
msl marks3d sab_fog 's/M.writes.y != 0u ?/true ?/'
msl marks3d sab_edge 's/tn >= det)$/false)/'
for s in sab_add sab_depth sab_mask sab_fog sab_edge; do
    cmp -s "$out/$s.comp" "$out/new.comp" && fail "the $s sabotage did not apply"
    "$out/test" "$out/old.metal" "$out/$s.metal" > "$out/$s.txt" 2>&1 && fail "the $s sabotage PASSED: the test does not catch it"
    echo "marks3d_metal_test.sh: $s caught"
done
echo "marks3d_metal_test.sh: PASS"
