#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/letter_char_test.c: the port's LetterChar against the game's, and the game's file still hooks.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/letter_char"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
build() { ${CC:-cc} -std=gnu11 -O1 -w $2 $sdl_cflags -I"$root/port/ui" -I"$root/port/tests" "-DHARNESS=\"$root/port/tests/hd_text_test.c\"" -o "$out/$1" "$root/tools/tests/letter_char_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs || { echo "letter_char_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build test "-g -fsanitize=address,undefined -fno-sanitize=shift"
build sabotage -DLETTER_SABOTAGE
"$out/test" || { echo "letter_char_test.sh: FAIL"; exit 1; }
"$out/sabotage" > /dev/null && { echo "letter_char_test.sh: FAIL (a wrong pixel passed)"; exit 1; }
echo "letter_char_test.sh: PASS"
