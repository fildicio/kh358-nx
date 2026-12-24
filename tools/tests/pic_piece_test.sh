#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# pic_piece_lean's host tests (PICPIECE):
#  (1) tools/tests/pic_piece_test.cpp: the piece shader's ground (onescreen_piece.comp.glsl's `pic_piece_walk` region,
#      compiled as C++) over random animated pictures, the tile lists built as bin_tiles builds them, every texel
#      compared with a double-precision walk of all the pieces (within one 8-bit level, the exact ones counted); the
#      host's classification truth table (pic_piece.h). Three sabotage builds (a shape tile sent to the piece pass; the
#      lists' last tile dropped; the ADD blend renumbered in the extracted shader text) must FAIL.
#  (2) the shader against the lean pass: the 3D finish, the rule and the lean walk are onescreen_lean.comp's text
#      (only backdrop_at differs), and no shader proven on hardware changed.
#  (3) the wiring: pic_piece_lean == 2 in the ++lever_turn gate, the setting in the struct and the initializer, the
#      ini template line, the settings log line, the line the picture logs every 300 pictures, the ab turn.
#  (4) the bindings/layout audit (scripts/check-gl2d-bindings.py -- the build's bindings-check): the piece shader's
#      declared bindings and names, the Params block's std140 words against the host struct's pins, the fixed pool's
#      params-copy offsets, the piece dispatch's wiring. Four sabotage copies (the pieces' SSBO moved off binding 2;
#      a Params field dropped; the piece params copy moved onto another copy's words; the list-offset line dropped)
#      must FAIL it -- those are the classes that draw nothing on hardware.
#     tools/tests/pic_piece_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
sh="$root/port/switch/shaders"
out="$root/build/tests/pic_piece"
mkdir -p "$out"
sed -n '/BEGIN pic_piece_walk/,/END pic_piece_walk/p' "$sh/onescreen_piece.comp.glsl" > "$out/pic_piece_walk.inc"
[ -s "$out/pic_piece_walk.inc" ] || { echo "pic_piece_test.sh: the region is missing"; exit 1; }
# (2) every function but backdrop_at / main is the lean pass's text
for fn in 'uint finished3d(' 'uint x3d_at(' 'uint finish3d_texel(' 'uint ko_ground(' 'uint ko_pixel_lean(' 'uint ko_rule(' \
          'uint ko_bright(' 'uint ko_over3d(' 'uint source_at(' 'vec4 text_over(' 'vec4 backdrop_texel('; do
    a=$(awk -v s="$fn" 'index($0,s)==1{f=1} f{print} f&&/^}/{exit}' "$sh/onescreen_lean_na.comp.glsl")
    b=$(awk -v s="$fn" 'index($0,s)==1{f=1} f{print} f&&/^}/{exit}' "$sh/onescreen_piece.comp.glsl")
    [ -n "$a" ] && [ "$a" = "$b" ] || { echo "pic_piece_test.sh: '$fn' differs between onescreen_lean and onescreen_piece"; exit 1; }
done
if ! (cd "$root" && git diff --quiet HEAD -- port/switch/shaders/onescreen.comp.glsl port/switch/shaders/onescreen_lean.comp.glsl \
        port/switch/shaders/onescreen_walk.comp.glsl port/switch/shaders/onescreen_rest.comp.glsl \
        port/switch/shaders/onescreen_lean_na.comp.glsl port/switch/shaders/onescreen_walk_na.comp.glsl \
        port/switch/shaders/onescreen_rest_na.comp.glsl port/switch/shaders/onescreen_ovrec.comp.glsl \
        port/switch/shaders/onescreen_ovrep.comp.glsl port/shaders/onescreen.hlsl port/gfx/onescreen.h); then
    echo "pic_piece_test.sh: a proven onescreen shader or onescreen.h was edited"; exit 1
fi
# (1)
build() { # name, include dir, defines...
    name=$1; inc=$2; shift; shift
    c++ -std=c++17 -O2 -ffp-contract=off -Wall -Wno-unused-function -Wno-unused-variable -I "$root/port" -I "$inc" \
        "$@" -o "$out/$name" "$root/tools/tests/pic_piece_test.cpp" || exit 1
}
build test "$out"
if ! "$out/test"; then
    echo "pic_piece_test.sh: the piece test FAILED (it must PASS)"; exit 1
fi
mkdir -p "$out/sab_blend_inc"
sed 's/case 1u:/case 7u:/' "$out/pic_piece_walk.inc" > "$out/sab_blend_inc/pic_piece_walk.inc"
build sab_plain "$out" -DPIC_PIECE_SABOTAGE_PLAIN
build sab_box "$out" -DPIC_TILEBOX_SABOTAGE
build sab_blend "$out/sab_blend_inc"
for sab in sab_plain sab_box sab_blend; do
    if "$out/$sab" >/dev/null 2>&1; then
        echo "pic_piece_test.sh: the $sab build PASSED (the test must catch it)"; exit 1
    fi
    echo "pic_piece_test.sh: $sab build FAILS as required"
done
# (3)
c="$root/port/host/switch/compose2d_deko3d.c"
grep -qF 'khdays_switch_settings()->pic_piece_lean == 2 ||' "$c" || { echo "pic_piece_test.sh: pic_piece_lean == 2 is not in the ++lever_turn gate"; exit 1; }
grep -qF 'khdays_switch_pic_piece_on' "$c" || { echo "pic_piece_test.sh: the ab turn is not wired"; exit 1; }
h="$root/port/host/switch/include/switch_sys.h"
grep -qE '^    int pic_piece_lean;' "$h" || { echo "pic_piece_test.sh: the struct field is missing"; exit 1; }
p="$root/port/host/switch/profile_switch.c"
grep -qF '0,   /* pic_piece_lean:' "$p" || { echo "pic_piece_test.sh: the initializer is missing"; exit 1; }
grep -qF '"pic_piece_lean = off' "$p" || { echo "pic_piece_test.sh: the ini template line is missing"; exit 1; }
grep -qF '"settings: pic_piece_lean=%s"' "$p" || { echo "pic_piece_test.sh: the settings log line is missing"; exit 1; }
grep -qF 'strcasecmp(key, "pic_piece_lean")' "$p" || { echo "pic_piece_test.sh: the parse is missing"; exit 1; }
grep -qF '"pic_piece_lean: %s window,' "$root/port/host/switch/onescreen_deko3d.c" || { echo "pic_piece_test.sh: the 300-picture line is missing"; exit 1; }
# (4)
ck="$root/scripts/check-gl2d-bindings.py"
if ! python3 "$ck" --only onescreen_piece.comp.glsl >/dev/null 2>&1; then
    echo "pic_piece_test.sh: the bindings check FAILED on the tree (it must PASS)"; exit 1
fi
sab="$out/sab_check"; rm -rf "$sab"; mkdir -p "$sab/sh"
sab_case() { # name, shader-copy or -, host-copy or -
    name=$1; shc=$2; hc=$3
    if [ "$shc" = - ] && [ "$hc" = - ]; then echo "pic_piece_test.sh: $name sabotages nothing"; exit 1; fi
    set -- --only onescreen_piece.comp.glsl
    [ "$shc" = - ] || set -- "$@" --shaders "$sab/sh"
    [ "$hc" = - ] || set -- "$@" --host "$sab/onescreen_deko3d.c"
    if python3 "$ck" "$@" >/dev/null 2>&1; then
        echo "pic_piece_test.sh: the $name check PASSED (the audit must catch it)"; exit 1
    fi
    echo "pic_piece_test.sh: $name check FAILS as required"
}
# the pieces' SSBO moved off binding 2 (the pass reads another slot's words: nothing drawn)
sed 's/layout(binding = 2, std430) readonly buffer pieces/layout(binding = 3, std430) readonly buffer pieces/' \
    "$sh/onescreen_piece.comp.glsl" > "$sab/sh/onescreen_piece.comp.glsl"
sab_case sab_bind "$sab/sh/onescreen_piece.comp.glsl" -
# a Params field dropped (every field after it reads another's value)
sed '/^    uint lists;$/d' "$sh/onescreen_piece.comp.glsl" > "$sab/sh/onescreen_piece.comp.glsl"
sab_case sab_word "$sab/sh/onescreen_piece.comp.glsl" -
# the piece params copy moved onto the li copy's words
sed 's/AT_PARAMS_PIECE = 0xb00,/AT_PARAMS_PIECE = 0x800,/' "$root/port/host/switch/onescreen_deko3d.c" > "$sab/onescreen_deko3d.c"
sab_case sab_at - "$sab/onescreen_deko3d.c"
# the piece list's offset line dropped (the pass reads slice 0's neighbours or nothing)
sed '/piece_p->split_lean = /d' "$root/port/host/switch/onescreen_deko3d.c" > "$sab/onescreen_deko3d.c"
sab_case sab_list - "$sab/onescreen_deko3d.c"
echo "pic_piece_test.sh: PASS"
