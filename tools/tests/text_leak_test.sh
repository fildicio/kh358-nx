#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/text_leak_test.c: the letters' canvases leave no memory behind; commit 13d8aaa5's text.c must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/text_leak"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
git -C "$root" show 13d8aaa5:port/ui/text.c 2>/dev/null |
    sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" > "$out/old.c"
sed "s#\"\.\./ui/text\.c\"#\"$root/port/ui/text.c\"#" "$root/port/tests/hd_text_test.c" > "$out/harness_new.c"
sed "s#\"\.\./ui/text\.c\"#\"$out/old.c\"#" "$root/port/tests/hd_text_test.c" > "$out/harness_old.c"
build() { ${CC:-cc} -std=gnu11 -O1 -w $3 $sdl_cflags -I"$root/port/ui" -I"$root/port/tests" "-DHARNESS=\"$out/harness_$2.c\"" -o "$out/$1" "$root/tools/tests/text_leak_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs || { echo "text_leak_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build new new "-g -fsanitize=address,undefined"
"$out/new" || { echo "text_leak_test.sh: FAIL"; exit 1; }
if [ -s "$out/old.c" ]; then
    build old old ""
    "$out/old" > /dev/null; [ $? -eq 1 ] || { echo "text_leak_test.sh: the text.c that leaks PASSED (it must FAIL)"; exit 1; }
fi
echo "text_leak_test.sh: PASS (sanitizers clean, the old one caught)"
