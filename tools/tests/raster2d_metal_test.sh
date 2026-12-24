#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The shipped raster2d.comp.glsl and raster2d_gather.comp.glsl run on this Mac's GPU against compose_host.c, byte for byte (raster2d_metal_test.m), and four
# sabotaged shaders it must catch. Skipped where there is no Mac GPU, glslangValidator or spirv-cross.
#     tools/tests/raster2d_metal_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/raster2d_metal"
sw="$root/port/host/switch"
sh="$root/port/switch/shaders"
for t in glslangValidator spirv-cross; do
    command -v $t > /dev/null || { echo "raster2d_metal_test.sh: SKIPPED ($t is missing)"; exit 0; }
done
[ "$(uname)" = Darwin ] || { echo "raster2d_metal_test.sh: SKIPPED (no Metal here)"; exit 0; }
mkdir -p "$out"
fail() { echo "raster2d_metal_test.sh: $1"; exit 1; }
for c in "$root/tools/tests/raster2d_metal_test.m" "$sw/raster2d_draw.c" "$sw/gl2d/compose_host.c"; do
    clang -O2 -ffp-contract=off -fobjc-arc -Wall -Wno-unused-function -I "$root/port" -I "$sw" -I "$sw/gl2d" \
        -I "$root/tools/tests" -c "$c" -o "$out/$(basename "$c").o" || fail "build failed"
done
clang -framework Foundation -framework Metal "$out"/*.o -o "$out/test" || fail "link failed"
msl() { # shader, name, sed script: the uniform page gets its own number (Metal has one table for uniform and storage buffers)
    sed -e 's/layout(binding = 0, std140) uniform/layout(binding = 5, std140) uniform/' -e "$3" "$sh/$1.comp.glsl" > "$out/$2.comp"
    shift
    glslangValidator -V "$out/$1.comp" -o "$out/$1.spv" > "$out/$1.log" || fail "$1 does not compile"
    spirv-cross "$out/$1.spv" --msl --msl-version 30000 --msl-decoration-binding --output "$out/$1.metal" || fail "$1: spirv-cross"
}
msl raster2d shader ''
msl raster2d_gather gather ''
[ -n "${R2D_REAL:-}" ] && { "$out/test" "$out/shader.metal" "$out/gather.metal"; exit $?; } # the captured frames alone: tally and time
"$out/test" "$out/shader.metal" "$out/gather.metal" || fail "the shader does not match the compose"
msl raster2d sab_share 's/a8 = 1u + div255(f \* 254u + 127u);/a8 = 1u;/'
msl raster2d sab_marker 's/under3d = marker_hit;/under3d = false;/'
msl raster2d_gather sab_flip 's/(flags & 2u) != 0u ? 1.0 - sx : sx/sx/'
msl raster2d_gather sab_through 's/top0 == 4u) {$/false) {/'
msl raster2d_gather sab_kept 's/if (word_ == 0xffffffffu) {/if (false) {/;s/count = word_ \& 0x7fffffffu/count = word_ \& 0xffu/'
msl raster2d sab_bound 's/min(i, R.d.z - 1u)/min(i, R.d.y)/' # the lists cut short: the bound is live
for s in sab_bound sab_share sab_marker sab_flip sab_through sab_kept; do
    a="$out/$s.metal" b="$out/gather.metal" clean=shader
    case $s in sab_flip|sab_through|sab_kept) a="$out/shader.metal" b="$out/$s.metal" clean=gather;; esac
    cmp -s "$out/$s.comp" "$out/$clean.comp" && fail "the $s sabotage did not apply"
    "$out/test" "$a" "$b" > "$out/$s.txt" 2>&1 && fail "the $s sabotage PASSED: the test does not catch it"
    echo "raster2d_metal_test.sh: $s caught"
done
echo "raster2d_metal_test.sh: PASS"
