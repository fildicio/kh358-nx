#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/button_icons_ahead_test.c: plain, under the thread and address sanitizers, and a sabotage that must FAIL;
# and that the preload asks for it once the mods are listed.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/button_icons_ahead"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
printf 'atlas sheet.png\nicon xbox:east 1 2 4 3\nicon key:40 0 0 2 2\n' > "$out/camp.txt"
build() { ${CC:-cc} -std=gnu11 -O1 -g $2 $sdl_cflags -o "$out/$1" "$root/tools/tests/button_icons_ahead_test.c" $sdl_libs || { echo "button_icons_ahead_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build plain ""; build tsan -fsanitize=thread; build asan -fsanitize=address,undefined; build sab -DICONS_SABOTAGE
for t in plain tsan asan; do "$out/$t" "$out" > "$out/$t.log" 2>&1 || { head -30 "$out/$t.log"; echo "button_icons_ahead_test.sh: FAIL ($t)"; exit 1; }; done
"$out/sab" "$out" > /dev/null 2>&1 && { echo "button_icons_ahead_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
grep -q 'khdays_button_icons_ahead();' "$root/port/ui/kh2_preload.cpp" && grep -q '!khdays_mods_indexed()' "$root/port/ui/kh2_preload.cpp" || { echo "button_icons_ahead_test.sh: FAIL (nothing asks for it)"; exit 1; }
echo "button_icons_ahead_test.sh: PASS (sanitizers clean, sabotage caught)"
