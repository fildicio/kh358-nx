#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# frag_lean: the three lean HD pixel shaders against the ones they stand for, both shaders' own text compiled as C++ and
# run on random pixels: the same ones dropped, the same texel read, the same colour and flags. The sabotages must FAIL.
#     tools/tests/native3d_frag_lean_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/native3d_frag_lean"
mkdir -p "$out"
cut_shader() { # the globals and main(), GLSL's constructors as functions (C++'s vector types have none)
    perl -0pe 's/^#.*\n//mg; s/^layout\(binding.*?^\} Params;//msg; s/^layout\(early.*\n//mg;
        s/^layout\([^)]*\) (?:flat |noperspective )?(?:in|out) //mg; s/precise float/float/g;
        s/\b([iu]?vec[234])\(/mk_$1(/g; s/discard;/{ dropped = 1; return; }/g' "$root/port/switch/shaders/$1"
}
build() { c++ -std=c++17 -O1 -w -ffp-contract=off -I"$out" "$@" "$root/tools/tests/native3d_frag_lean_test.cpp"; }
pair() { # the old, the new, a define
    cut_shader "$1" > "$out/old.inc"; cut_shader "$2" > "$out/new.inc"; cp "$out/new.inc" "$out/right.inc"
    build ${3:+-D$3} -o "$out/t" || exit 1
    "$out/t" || { echo "native3d_frag_lean_test.sh: $2 FAIL"; exit 1; }
    for s in 's/2\.0 - m/1.0 - m/' 's/\* cr \+ tr/* cr/' 's/roundEven\(/floor(/' "$4"; do
        [ -n "$s" ] || continue
        perl -pe "$s" "$out/right.inc" > "$out/new.inc"
        cmp -s "$out/right.inc" "$out/new.inc" && { echo "sabotage $s changes nothing"; exit 1; }
        build ${3:+-D$3} -o "$out/s" || exit 1
        if "$out/s" > /dev/null; then echo "native3d_frag_lean_test.sh: sabotage $s PASSED (it must FAIL)"; exit 1; fi
    done
}
pair native3d_hd_hw_whole_early.frag.glsl native3d_hd_hw_whole_lean_early.frag.glsl WHOLE ''
pair native3d_hd_hw.frag.glsl native3d_hd_hw_lean.frag.glsl '' 's/a <= least/a < least/'
pair native3d_hd_hw_early.frag.glsl native3d_hd_hw_lean_early.frag.glsl '' 's/a <= least/a < least/'
grep -q 'n3.frag_lean && n3.lean && n3.outputs == 0 && n3.frag_lean_ok' "$root/port/host/switch/native3d_deko3d.c" || { echo "native3d_frag_lean_test.sh: the gate is gone"; exit 1; }
echo "native3d_frag_lean_test.sh: PASS (11 sabotages caught)"
