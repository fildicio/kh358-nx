#!/bin/sh
# The shipped raster2d.comp.glsl run on this Mac's GPU against compose_host.c, byte for byte (raster2d_metal_test.m), and two
# sabotaged shaders it must catch. Skipped where there is no Mac GPU, glslangValidator or spirv-cross.
#     tools/tests/raster2d_metal_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/raster2d_metal"
sw="$root/port/host/switch"
f="$root/port/switch/shaders/raster2d.comp.glsl"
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
msl() { # name, sed script: the uniform page gets its own number (Metal has one table for uniform and storage buffers)
    sed -e 's/layout(binding = 0, std140) uniform/layout(binding = 5, std140) uniform/' -e "$2" "$f" > "$out/$1.comp"
    glslangValidator -V "$out/$1.comp" -o "$out/$1.spv" > "$out/$1.log" || fail "$1 does not compile"
    spirv-cross "$out/$1.spv" --msl --msl-version 30000 --msl-decoration-binding --output "$out/$1.metal" || fail "$1: spirv-cross"
}
msl shader ''
"$out/test" "$out/shader.metal" || fail "the shader does not match the compose"
msl sab_share 's/a8 = 1u + div255(f \* 254u + 127u);/a8 = 1u;/'
msl sab_marker 's/under3d = marker_hit;/under3d = false;/'
for s in sab_share sab_marker; do
    cmp -s "$out/$s.comp" "$out/shader.comp" && fail "the $s sabotage did not apply"
    "$out/test" "$out/$s.metal" > "$out/$s.txt" 2>&1 && fail "the $s sabotage PASSED: the test does not catch it"
    echo "raster2d_metal_test.sh: $s caught"
done
echo "raster2d_metal_test.sh: PASS"
