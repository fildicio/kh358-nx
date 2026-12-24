#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hd_3d_whole: native3d_hd_hw_whole_early.frag.glsl against native3d_hd_hw.frag.glsl, both shaders' own text compiled as
# C++ and run on random solid pixels: no discard, and the same six targets. The sabotages must FAIL.
#     tools/tests/native3d_whole_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/native3d_whole"
mkdir -p "$out"
cut_shader() { # the globals and main(), GLSL's constructors as functions (C++'s vector types have none)
    perl -0pe 's/^#.*\n//mg; s/^layout\(binding.*?^\} Params;//msg; s/^layout\(early.*\n//mg;
        s/^layout\([^)]*\) (?:flat |noperspective )?(?:in|out) //mg; s/precise float/float/g;
        s/\b([iu]?vec[234])\(/mk_$1(/g; s/discard;/{ dropped = 1; return; }/g' "$root/port/switch/shaders/$1"
}
cut_shader native3d_hd_hw.frag.glsl > "$out/old.inc"
cut_shader native3d_hd_hw_whole_early.frag.glsl > "$out/new.inc"
build() { c++ -std=c++17 -O1 -w -ffp-contract=off -I"$out" "$@" "$root/tools/tests/native3d_whole_test.cpp"; }
build -o "$out/t" || exit 1
"$out/t" || { echo "native3d_whole_test.sh: FAIL"; exit 1; }
for s in SAB_CLEAR_TEXEL SAB_VERTEX_ALPHA SAB_ALPHA_REF; do
    build -D$s -o "$out/s" || exit 1
    if "$out/s" > /dev/null; then echo "native3d_whole_test.sh: sabotage $s PASSED (it must FAIL)"; exit 1; fi
done
n="$root/port/host/switch/native3d_deko3d.c"
grep -q 'const int whole = once && whole_now && lean == KEY_HD && !blends && whole_replacement(p->replacement);' "$n" &&
grep -q 'const int whole = hd && (key & KEY_WHOLE) != 0 && rules == STENCIL_OPAQUE && write && effect == EFFECT_NONE && n3.early;' "$n" &&
grep -q '(frame->alpha_ref & 31u) != 31u' "$n" || { echo "native3d_whole_test.sh: a gate is gone"; exit 1; }
echo "native3d_whole_test.sh: PASS (3 sabotages caught)"
