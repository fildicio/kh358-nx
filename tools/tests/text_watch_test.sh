#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/text_watch_test.c: observe_vram (the "watch" of "slow text") and observe_source against commit 61b3e984's, which looked at
# every letter for every pixel written: the same letters, marks and snapshots, byte for byte; the sabotage must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/text_watch"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
git -C "$root" show 61b3e984:port/ui/text.c > "$out/old_text.c" 2>/dev/null || { echo "text_watch_test.sh: SKIP (no commit 61b3e984)"; exit 0; }
sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" "$out/old_text.c" > "$out/old.c"
sed "s#\"\.\./ui/text\.c\"#\"$out/old.c\"#" "$root/port/tests/hd_text_test.c" > "$out/harness_old.c"
sed "s#\"\.\./ui/text\.c\"#\"$root/port/ui/text.c\"#" "$root/port/tests/hd_text_test.c" > "$out/harness_new.c"
build() { ${CC:-cc} -std=gnu11 -O2 -w $3 $sdl_cflags -I"$root/port/ui" -I"$root/port/tests" "-DHARNESS=\"$out/harness_$2.c\"" -o "$out/$1" "$root/tools/tests/text_watch_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs || { echo "text_watch_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build old old ""; build new new ""; build san new "-g -fsanitize=address,undefined"; build sab new -DTEXT_WATCH_SABOTAGE; build sab2 new -DTEXT_SOURCE_SABOTAGE
"$out/old" > "$out/old.bin" 2> "$out/old.ms" || { echo "text_watch_test.sh: FAIL (run)"; exit 1; }
"$out/new" > "$out/new.bin" 2> "$out/new.ms" || { echo "text_watch_test.sh: FAIL (run)"; exit 1; }
"$out/san" > "$out/san.bin" 2> "$out/san.log" || { head -30 "$out/san.log"; echo "text_watch_test.sh: FAIL (sanitizers)"; exit 1; }
"$out/sab" > "$out/sab.bin" 2> /dev/null; "$out/sab2" > "$out/sab2.bin" 2> /dev/null
cmp "$out/old.bin" "$out/new.bin" && cmp "$out/old.bin" "$out/san.bin" || { echo "text_watch_test.sh: FAIL"; exit 1; }
cmp -s "$out/old.bin" "$out/sab.bin" && { echo "text_watch_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
cmp -s "$out/old.bin" "$out/sab2.bin" && { echo "text_watch_test.sh: observe_source's sabotage PASSED (it must FAIL)"; exit 1; }
echo "a look: $(tail -1 "$out/old.ms") before, $(tail -1 "$out/new.ms") now"; rm -f "$out"/*.bin
echo "text_watch_test.sh: PASS (sanitizers clean, sabotage caught)"
