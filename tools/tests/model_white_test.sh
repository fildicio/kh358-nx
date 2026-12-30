#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# White heads: a KH2 model read with no large block of memory left keeps its pictures (model_white_test.cpp), the room
# made and the last build's picture (model_white_textures_test.c), and model_load.cpp using both. The old 4 MB block put
# back must FAIL.   tools/tests/model_white_test.sh      STB=<folder of stb_image.h> when it is not found
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/model_white"; mkdir -p "$out"
fail() { echo "model_white_test.sh: $1"; exit 1; }
stb="${STB:-}"
[ -n "$stb" ] || for d in "$root"/build*/_deps/stb-src "$HOME"/Desktop/khdays-port-arm7/build*/_deps/stb-src; do
    [ -f "$d/stb_image.h" ] && { stb="$d"; break; }
done
[ -f "$stb/stb_image.h" ] || fail "no stb_image.h: STB=<its folder>"
sed 's/kPiece = 32U \* 1024U;/kPiece = 4U * 1024U * 1024U;/' "$root/assets/src/kh2_map.cpp" > "$out/kh2_map_sabotage.cpp"
cmp -s "$out/kh2_map_sabotage.cpp" "$root/assets/src/kh2_map.cpp" && fail "the sabotage changed nothing"
rm -f "$out/t" "$out/s" "$out/asan" "$out/c"
a="$root/assets/src"
b() { c++ -std=c++20 -O1 -g -w $3 -I"$root/assets/include" -I"$a" -I"$stb" -o "$out/$1" "$root/tools/tests/model_white_test.cpp" "$2" \
    "$a/kh2_mdlx.cpp" "$a/kh2_bar.cpp" "$a/image.cpp" "$a/dds.cpp" "$a/filesystem.cpp" -lpthread; }
b t "$a/kh2_map.cpp" "" & b s "$out/kh2_map_sabotage.cpp" "" & b asan "$a/kh2_map.cpp" "-fsanitize=address,undefined" &
cc -O1 -g -std=gnu11 -fsanitize=address,undefined -D_strdup=strdup -I"$root/port/host/switch/include" -I"$root/port/host/switch" \
    -I"$root/port" -I"$root/port/runtime/mods" -I"$root/tools/tests" -o "$out/c" "$root/tools/tests/model_white_textures_test.c" \
    "$root/port/runtime/mods/textures.c" "$root/port/gfx/mips.c" -lpthread -lm &
wait
for x in t s asan c; do [ -x "$out/$x" ] || fail "$x did not build"; done
export ASAN_OPTIONS=detect_leaks=0
for x in t asan c; do "$out/$x" "$out" > "$out/$x.log" 2>&1 || { tail -20 "$out/$x.log"; fail "FAIL ($x)"; }; done
"$out/s" "$out" > /dev/null 2>&1 && fail "the 4 MB block PASSED (it must FAIL)"
m="$root/port/runtime/mods/model_load.cpp"
grep -q 'freed = khdays_textures_make_room(kRoom);' "$m" || fail "model_load.cpp makes no room"
grep -q 'khdays_textures_known((name + "/" + key + tag + "@face")' "$m" || fail "model_load.cpp does not take the last build's picture"
grep -q 'log_present("models: %s: no picture' "$m" || fail "a white mesh is not said in the SD's log"
echo "model_white_test.sh: PASS (sanitizer clean, sabotage caught)"
