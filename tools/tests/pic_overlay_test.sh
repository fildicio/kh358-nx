#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# pic_overlay's host tests (PICOVERLAY):
#  (1) tools/tests/pic_overlay_test.cpp: the record walk (onescreen_ovrec.comp's `pic_ov_walk` and `pic_ov_common`
#      regions, compiled as C++), the replay step (`pic_ov_common`) and the host's dirty/clean decision (pic_overlay.h)
#      run frame after frame over random mutations; every texel is compared with onescreen.h's ko_pixel. Replay ==
#      the full walk bit for bit where the overlay needs no ground, within one 8-bit level where it does. The three
#      sabotage builds (the 2D under a tile ignored; the tile's shapes ignored; the picture-wide inputs ignored) must
#      FAIL.
#  (2) the two shaders carry the same `pic_ov_common` text; ko_bright/ko_rule in it are onescreen_rest.comp's own;
#      the replay shader declares no 2D, key or HD binding; no shader that was proven on hardware changed.
#  (3) the wiring: pic_overlay == 2 in the ++lever_turn gate, the setting appended last in the struct and the
#      initializer, the ini template line, the settings log line, the line the picture logs every 300 pictures.
#     tools/tests/pic_overlay_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
sh="$root/port/switch/shaders"
out="$root/build/tests/pic_overlay"
mkdir -p "$out"
region() { sed -n "/BEGIN $2/,/END $2/p" "$1"; }
region "$sh/onescreen_ovrec.comp.glsl" pic_ov_common > "$out/pic_ov_common.inc"
region "$sh/onescreen_ovrec.comp.glsl" pic_ov_walk > "$out/pic_ov_walk.inc"
region "$sh/onescreen_ovrep.comp.glsl" pic_ov_common > "$out/pic_ov_common_rep.inc"
[ -s "$out/pic_ov_common.inc" ] && [ -s "$out/pic_ov_walk.inc" ] || { echo "pic_overlay_test.sh: a region is missing"; exit 1; }
# (2)
cmp -s "$out/pic_ov_common.inc" "$out/pic_ov_common_rep.inc" || { echo "pic_overlay_test.sh: the shaders' pic_ov_common differ"; exit 1; }
for fn in 'uint ko_bright(' 'uint ko_rule(' 'uint ko_channel('; do
    a=$(awk -v s="$fn" 'index($0,s)==1{f=1} f{print} f&&/^}/{exit}' "$sh/onescreen_rest.comp.glsl")
    b=$(awk -v s="$fn" 'index($0,s)==1{f=1} f{print} f&&/^}/{exit}' "$out/pic_ov_common.inc")
    [ -n "$a" ] && [ "$a" = "$b" ] || { echo "pic_overlay_test.sh: '$fn' differs from onescreen_rest.comp's"; exit 1; }
done
# the replay shader reads no 2D, no keys, no HD image (it must run on the ground and its overlay alone)
if grep -E 'upper2d|lower2d|upper_text|keys_1|hd_1|source_at' "$sh/onescreen_ovrep.comp.glsl" >/dev/null; then
    echo "pic_overlay_test.sh: the replay shader reads a 2D, key or HD input"; exit 1
fi
# the record pass reads an image as the rest shader's format rule does
a=$(awk 'index($0,"uint nx_texel(")==1{f=1} f{print} f&&/^}/{exit}' "$sh/onescreen_rest.comp.glsl")
b=$(awk 'index($0,"uint nx_texel(")==1{f=1} f{print} f&&/^}/{exit}' "$sh/onescreen_ovrec.comp.glsl")
[ -n "$a" ] && [ "$a" = "$b" ] || { echo "pic_overlay_test.sh: nx_texel differs from onescreen_rest.comp's"; exit 1; }
# the top (3D finish, backdrop) is the rest shader's: same text up to the walk
for shader in onescreen_ovrec onescreen_ovrep; do
    for fn in 'uint finished3d(' 'uint x3d_at(' 'uint backdrop_at(' 'uint finish3d_texel('; do
        a=$(awk -v s="$fn" 'index($0,s)==1{f=1} f{print} f&&/^}/{exit}' "$sh/onescreen_rest_na.comp.glsl")
        b=$(awk -v s="$fn" 'index($0,s)==1{f=1} f{print} f&&/^}/{exit}' "$sh/$shader.comp.glsl")
        [ -n "$a" ] && [ "$a" = "$b" ] || { echo "pic_overlay_test.sh: '$fn' differs between onescreen_rest and $shader"; exit 1; }
    done
done
# no shader proven on hardware changed (the two new ones are the only onescreen shaders this lever adds)
if ! (cd "$root" && git diff --quiet HEAD -- port/switch/shaders/onescreen.comp.glsl port/switch/shaders/onescreen_lean.comp.glsl \
        port/switch/shaders/onescreen_walk.comp.glsl port/switch/shaders/onescreen_rest.comp.glsl \
        port/switch/shaders/onescreen_lean_na.comp.glsl port/switch/shaders/onescreen_walk_na.comp.glsl \
        port/switch/shaders/onescreen_rest_na.comp.glsl port/shaders/onescreen.hlsl port/gfx/onescreen.h); then
    echo "pic_overlay_test.sh: a proven onescreen shader or onescreen.h was edited"; exit 1
fi
# (1)
build() { # name, defines...
    name=$1; shift
    c++ -std=c++17 -O2 -ffp-contract=off -Wall -Wno-unused-function -Wno-unused-variable -I "$root/port" -I "$out" \
        "$@" -o "$out/$name" "$root/tools/tests/pic_overlay_test.cpp" || exit 1
}
build test
if ! "$out/test"; then
    echo "pic_overlay_test.sh: the overlay test FAILED (it must PASS)"; exit 1
fi
for sab in PIC_OVERLAY_SABOTAGE PIC_OVERLAY_SABOTAGE_SHAPES PIC_OVERLAY_SABOTAGE_GLOBAL PIC_OVERLAY_SABOTAGE_RECT PIC_OVERLAY_SABOTAGE_IMAGE PIC_OVERLAY_SABOTAGE_FILLS; do
    build "sab_$sab" "-D$sab"
    if "$out/sab_$sab" >/dev/null 2>&1; then
        echo "pic_overlay_test.sh: the -D$sab build PASSED (the test must catch it)"; exit 1
    fi
    echo "pic_overlay_test.sh: -D$sab build FAILS as required"
done
# (3)
c="$root/port/host/switch/compose2d_deko3d.c"
grep -qF 'khdays_switch_settings()->pic_overlay == 2 ||' "$c" || { echo "pic_overlay_test.sh: pic_overlay == 2 is not in the ++lever_turn gate"; exit 1; }
grep -qF 'khdays_ov_ring_refine' "$c" || { echo "pic_overlay_test.sh: the compose ring is not refined"; exit 1; }
grep -qF 'khdays_switch_pic_overlay_on' "$c" || { echo "pic_overlay_test.sh: the ab turn is not wired"; exit 1; }
h="$root/port/host/switch/include/switch_sys.h"
last=$(awk '/^} KhdaysSwitchSettings;/{print prev} {if ($0 ~ /^    int [a-z_0-9]+;/) prev=$2}' "$h")
grep -qE '^    int pic_overlay;' "$h" || { echo "pic_overlay_test.sh: pic_overlay is not in the struct ($last)"; exit 1; }
p="$root/port/host/switch/profile_switch.c"
grep -qF 'int pic_overlay;' "$h" || { echo "pic_overlay_test.sh: pic_overlay is not in the struct"; exit 1; }
# the discipline being guarded is "a new setting is appended at the END of the struct, its initializer
# last too and in the same order" (pic_quads step 2 appended after pic_overlay) -- so check the rule:
# the struct's last field IS the initializer's last entry, whatever the newest setting is called
last=$(awk '/^} KhdaysSwitchSettings;/{print prev} {if ($0 ~ /^    int [a-z_0-9]+;/) prev=$2}' "$h" | tr -d ';')
init_last=$(awk '/^static KhdaysSwitchSettings settings = \{/{f=1} f&&/^\};/{exit} f{prev=$0} END{print prev}' "$p" | sed -n 's/.*\/\* \([a-z_0-9]*\):.*/\1/p')
[ -n "$last" ] && [ "$last" = "$init_last" ] || { echo "pic_overlay_test.sh: the struct's last field ($last) is not the initializer's last ($init_last)"; exit 1; }
grep -qF '0,   /* pic_overlay:' "$p" || { echo "pic_overlay_test.sh: the initializer is missing"; exit 1; }
# (the initializer's order follows the struct's: later levers' fields come after pic_overlay's)
grep -qF '"pic_overlay = off' "$p" || { echo "pic_overlay_test.sh: the ini template line is missing"; exit 1; }
grep -qF 'settings: pic_overlay=%s' "$p" || { echo "pic_overlay_test.sh: the settings log line is missing"; exit 1; }
grep -qF 'strcasecmp(key, "pic_overlay")' "$p" || { echo "pic_overlay_test.sh: the parse is missing"; exit 1; }
grep -qF '"pic_overlay: %s window, tiles replayed' "$root/port/host/switch/onescreen_deko3d.c" || { echo "pic_overlay_test.sh: the 300-picture line is missing"; exit 1; }
echo "pic_overlay_test.sh: PASS"
