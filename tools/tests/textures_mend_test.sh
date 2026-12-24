#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# khdays_textures_mend's host test, plain and with the address sanitizer; a check that never differs must FAIL, and
# hd_deko3d.c must mend before it uploads.   tools/tests/textures_mend_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/textures_mend"; mkdir -p "$out"
sed 's/e->texture.info) != e->sum) {/e->texture.info) == 0u) {/' "$root/port/runtime/mods/textures.c" > "$out/textures.c"
cmp -s "$out/textures.c" "$root/port/runtime/mods/textures.c" && { echo "the sabotage changed nothing"; exit 1; }
opt="-O2 -g -std=gnu11 -D_strdup=strdup -I$root/port/host/switch/include -I$root/port/host/switch -I$root/port -I$root/port/runtime/mods -I$root/tools/tests"
rm -f "$out/t" "$out/asan" "$out/s"
b() { cc $opt $3 -o "$out/$1" "$root/tools/tests/textures_mend_test.c" "$2" "$root/port/gfx/mips.c" -lpthread -lm || exit 1; }
b t "$root/port/runtime/mods/textures.c" "" & b asan "$root/port/runtime/mods/textures.c" "-fsanitize=address,undefined" & b s "$out/textures.c" "" & wait
for x in t asan s; do [ -x "$out/$x" ] || { echo "textures_mend_test.sh: $x did not build"; exit 1; }; done
export ASAN_OPTIONS=detect_leaks=0
for x in t asan; do "$out/$x" "$out" > "$out/$x.log" 2>&1 || { tail -20 "$out/$x.log"; echo "textures_mend_test.sh: FAIL ($x)"; exit 1; }; done
"$out/s" "$out" > /dev/null 2>&1 && { echo "textures_mend_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
grep -q "khdays_textures_mend((int)id)) {" "$root/port/host/switch/hd_deko3d.c" || { echo "hd_deko3d.c does not mend"; exit 1; }
echo "textures_mend_test.sh: PASS (sanitizer clean, sabotage caught)"
