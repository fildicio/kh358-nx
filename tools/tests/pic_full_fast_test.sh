#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# pic_full_fast's host tests (PICFULL):
#  (1) tools/tests/pic_full_fast_test.c: pic_fast.h's li-class routing over every flag word (the -DPIC_FULL_FAST_SABOTAGE
#      build must FAIL),
#  (2) tools/tests/pic_rest_test.cpp built -DPIC_FULL_FAST_CLASS: the slim walk (the shader's own text, compiled as C++)
#      gives every texel of the li class (lower-screen shapes, HD images, both, with every slim effect) what the
#      generated shader's math (port/gfx/onescreen.h, ko_pixel_fast and the eager ko_pixel) gives, random inputs; the
#      -DPIC_REST_SABOTAGE build (the image group's flush dropped) must FAIL,
#  (3) the parts of the slim shader outside that region the li class leans on -- nx_texel (the image slots) and
#      text_over (the lower/upper text) -- are the generated shader's own text, and no shader file changed in the
#      way this lever needs (the li class reuses the slim's binaries),
#  (4) the wiring: pic_full_fast == 2 in the ++lever_turn gate, the ab line labelled with the window that just ran,
#      the setting appended last in the struct and the initializer, the template line and the settings log line.
#     tools/tests/pic_full_fast_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/pic_full_fast"
mkdir -p "$out"
# (1)
cc -std=c11 -O2 -Wall -Wextra -I "$root/port/host/switch" -o "$out/route" "$root/tools/tests/pic_full_fast_test.c" || exit 1
cc -std=c11 -O2 -I "$root/port/host/switch" -DPIC_FULL_FAST_SABOTAGE -o "$out/route_sab" \
    "$root/tools/tests/pic_full_fast_test.c" || exit 1
if ! "$out/route"; then
    echo "pic_full_fast_test.sh: the routing test FAILED (it must PASS)"
    exit 1
fi
if "$out/route_sab" >/dev/null 2>&1; then
    echo "pic_full_fast_test.sh: the PIC_FULL_FAST_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
echo "pic_full_fast_test.sh: PASS routing over every flag word, the sabotage build is caught"
# (2)
sed -n '/BEGIN pic_rest_host/,/END pic_rest_host/p' "$root/port/switch/shaders/onescreen_rest.comp.glsl" \
    > "$out/pic_rest_region.inc"
cxx="c++ -std=c++17 -O2 -ffp-contract=off -Wall -Wno-unused-function -Wno-unused-variable -I $root/port -I $root/port/host/switch -I $out"
$cxx -DPIC_FULL_FAST_CLASS -o "$out/li" "$root/tools/tests/pic_rest_test.cpp" || exit 1
$cxx -DPIC_FULL_FAST_CLASS -DPIC_REST_SABOTAGE -o "$out/li_sab" "$root/tools/tests/pic_rest_test.cpp" || exit 1
if ! "$out/li"; then
    echo "pic_full_fast_test.sh: the li-class math test FAILED (it must PASS)"
    exit 1
fi
if "$out/li_sab" >/dev/null 2>&1; then
    echo "pic_full_fast_test.sh: the PIC_REST_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
echo "pic_full_fast_test.sh: PASS li-class math equals the generated shader's, the sabotage build is caught"
# (3) a function's text, from its signature line to its closing brace at column 0
fn() { awk -v sig="$2" 'index($0, sig) == 1 { on = 1 } on { print } on && /^}/ { exit }' "$1"; }
sh="$root/port/switch/shaders"
for sig in "uint nx_texel(uint slot)" "vec4 text_over(vec4 t, uvec2 at, uint which)"; do
    a=$(fn "$sh/onescreen_rest.comp.glsl" "$sig")
    b=$(fn "$sh/onescreen.comp.glsl" "$sig")
    if [ -z "$a" ] || [ "$a" != "$b" ]; then
        echo "pic_full_fast_test.sh: '$sig' differs between onescreen_rest.comp.glsl and onescreen.comp.glsl"
        exit 1
    fi
done
# the lower pick and its text overlay (source_at): the slim's lines are the generated shader's, spelled out
for needle in 'text_over(imageLoad(lower2d, ivec2(at)), at_n, 2u)' 'text_over(imageLoad(upper2d, ivec2(at)), at_n, 1u)'; do
    grep -qF "$needle" "$sh/onescreen_rest.comp.glsl" || { echo "pic_full_fast_test.sh: slim lost: $needle"; exit 1; }
done
for needle in 'text_over(imageLoad(lower2d, ivec2(_' 'text_over(imageLoad(upper2d, ivec2(_' \
    '_n, 2u);' '_n, 1u);' 'Params.unused2 != 0u ? Params.unused2 : Params.scale'; do
    grep -qF "$needle" "$sh/onescreen.comp.glsl" || { echo "pic_full_fast_test.sh: generated lost: $needle"; exit 1; }
done
grep -qF 'Params.unused2 != 0u ? Params.unused2 : Params.scale' "$sh/onescreen_rest.comp.glsl" || exit 1
echo "pic_full_fast_test.sh: PASS nx_texel and text_over are the generated shader's text, source_at's pick the same"
# (4) the wiring
cdk="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$cdk" | head -1 | cut -d: -f1)
if [ -z "$gate" ] || ! awk -v to="$gate" 'NR > to - 60 && NR < to && /pic_full_fast == 2/' "$cdk" | grep -q .; then
    echo "pic_full_fast_test.sh: pic_full_fast == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'khdays_onescreen_nx_pfull_log(khdays_pic_fast_ab_says(khdays_switch_pic_full_fast_on()))' "$cdk"; then
    echo "pic_full_fast_test.sh: the ab block does not label the window that just ran"
    exit 1
fi
hdr="$root/port/host/switch/include/switch_sys.h"
prof="$root/port/host/switch/profile_switch.c"
# the setting's place: its distance from the end is the same in the struct and in the initializer
# (fields appended later may follow it, the two lists stay in step)
sfrom=$(awk '/^    int [a-z_0-9]+;/ { split($2, a, ";"); f[++n] = a[1] } /^} KhdaysSwitchSettings;/ { for (i = n; i > 0; --i) if (f[i] == "pic_full_fast") { print n - i; exit } }' "$hdr")
ifrom=$(awk '/settings = \{/ { on = 1 } on && /^    [0-9-]+, *\/\* [a-z_0-9]+:/ { s = $0; sub(/^.*\/\* /, "", s); sub(/:.*/, "", s); f[++n] = s } on && /^};/ { for (i = n; i > 0; --i) if (f[i] == "pic_full_fast") { print n - i; exit } exit }' "$prof")
if [ -z "$sfrom" ] || [ "$sfrom" != "$ifrom" ]; then
    echo "pic_full_fast_test.sh: pic_full_fast's place differs: struct $sfrom from the end, initializer $ifrom"
    exit 1
fi
grep -q '"pic_full_fast = off' "$prof" || { echo "pic_full_fast_test.sh: no settings.ini template line"; exit 1; }
grep -q 'settings.pic_full_fast == 2 ? "ab"' "$prof" || { echo "pic_full_fast_test.sh: no settings log line"; exit 1; }
echo "pic_full_fast_test.sh: PASS the ab gate, the just-ran label, the setting's place and log lines"
# (5) resource audit (15 Dec hardware: HD images vanished in the on windows): the li dispatch binds exactly what the
# generated shader's image path uses. Every storage/image binding the slim declares is declared identically by the
# generated shader (so the one set of binds before the dispatches serves both), the image path's buffers (shapes 0,
# keys 1, hd 3) are there, and the li block in onescreen_deko3d.c rebinds only the uniform buffer (AT_PARAMS_LI) and
# the shader.
decls() { grep -E '^layout\(binding = [0-9]+, (std430|r32ui|rgba8)\)' "$1" | sort; }
audit() { # $1 slim glsl, $2 generated glsl, $3 deko3d.c
    decls "$1" | while IFS= read -r l; do
        decls "$2" | grep -qxF "$l" || { echo "audit: slim declares '$l', the generated shader does not"; exit 1; }
    done || return 1
    for b in 0 1 3; do
        grep -qE "^layout\(binding = $b, std430\) readonly buffer" "$1" || { echo "audit: slim lost buffer binding $b"; return 1; }
    done
    awk '/if \(li_n != 0u\) \{/ { on = 1; blk = "" } on { blk = blk $0 "\n" } on && /DispatchCompute/ { on = 0; last = blk } END { printf "%s", last }' "$3" > "$out/li_block.txt"
    if grep -E 'dkCmdBuf(Bind|Barrier|Push|Set)' "$out/li_block.txt" |
        grep -v -E 'dkCmdBufBind(UniformBuffers|Shaders)\(' | grep -q .; then
        echo "audit: the li block binds something besides uniforms/shader"; return 1
    fi
    grep -q AT_PARAMS_LI "$out/li_block.txt" ||
        { echo "audit: the li dispatch does not bind AT_PARAMS_LI"; return 1; }
}
for s in onescreen_rest onescreen_rest_na; do
    audit "$sh/$s.comp.glsl" "$sh/onescreen.comp.glsl" "$root/port/host/switch/onescreen_deko3d.c" || exit 1
done
# sabotage: a slim whose hd buffer moved to binding 4 must be caught
sed 's/binding = 3, std430) readonly buffer hd/binding = 4, std430) readonly buffer hd/' "$sh/onescreen_rest.comp.glsl" > "$out/rest_sab.glsl"
if audit "$out/rest_sab.glsl" "$sh/onescreen.comp.glsl" "$root/port/host/switch/onescreen_deko3d.c" >/dev/null 2>&1; then
    echo "pic_full_fast_test.sh: the binding-audit sabotage PASSED (the audit must catch it)"; exit 1
fi
grep -qE '^#define KHDAYS_PIC_LI_BITS 0x1u ' "$root/port/host/switch/pic_fast.h" || { echo "pic_full_fast_test.sh: KOF_IMAGE is back in the li class"; exit 1; }
echo "pic_full_fast_test.sh: PASS binding audit (slim = generated declarations, li block rebinds only uniforms), sabotage caught"
