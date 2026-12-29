#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/text_rows_test.c: build_hd's pictures against commit a0e65b95's: every channel within two levels (the icons'
# smoothing adds in another order), and all but a few in a million the same; against commit 13d8aaa5's (which kept no small letter's tile) every byte the same; the sabotages must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/text_rows"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
git -C "$root" show a0e65b95:port/ui/text.c > "$out/old_text.c" 2>/dev/null || { echo "text_rows_test.sh: SKIP (no commit a0e65b95)"; exit 0; }
sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" "$out/old_text.c" > "$out/old.c"
sed "s#\"\.\./ui/text\.c\"#\"$out/old.c\"#" "$root/port/tests/hd_text_test.c" | sed "s/^const uint8_t \*khdays_button_icon(/const uint8_t *harness_button_icon(/" > "$out/harness_old.c"
sed "s#\"\.\./ui/text\.c\"#\"$root/port/ui/text.c\"#" "$root/port/tests/hd_text_test.c" | sed "s/^const uint8_t \*khdays_button_icon(/const uint8_t *harness_button_icon(/" > "$out/harness_new.c"
build() { ${CC:-cc} -std=gnu11 -O2 -w $3 $sdl_cflags -I"$root/port/ui" -I"$root/port/tests" "-DHARNESS=\"$out/harness_$2.c\"" -o "$out/$1" "$root/tools/tests/text_rows_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs || { echo "text_rows_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
sed "/^        PUT(colour);$/d" "$root/port/ui/text.c" | sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" > "$out/key.c"
sed "s#\"$root/port/ui/text.c\"#\"$out/key.c\"#" "$out/harness_new.c" > "$out/harness_key.c"
git -C "$root" show 13d8aaa5:port/ui/text.c | sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" > "$out/prev.c"
sed "s#\"$root/port/ui/text.c\"#\"$out/prev.c\"#" "$out/harness_new.c" > "$out/harness_prev.c"
build old old ""; build prev prev ""; build new new -DKEPT_ONES; build none old -DKEPT_ONES; build mapped new -DMAPPED; build mapkey key -DMAPPED; build key key ""; build san new "-g -fsanitize=address,undefined"; build sab new -DTEXT_ROWS_SABOTAGE
"$out/mapped" 2> "$out/mapped.txt" > /dev/null || { cat "$out/mapped.txt"; echo "text_rows_test.sh: FAIL (a tile at a second place)"; exit 1; }
"$out/mapkey" > /dev/null 2>&1 && { echo "text_rows_test.sh: a second place without its colour PASSED (it must FAIL)"; exit 1; }
"$out/old" > "$out/old.bin" 2> "$out/old.ms" || exit 1
"$out/new" > "$out/new.bin" 2> "$out/new.ms" || { echo "text_rows_test.sh: FAIL (run)"; exit 1; }
"$out/san" > /dev/null 2> "$out/san.log" || { head -30 "$out/san.log"; echo "text_rows_test.sh: FAIL (sanitizers)"; exit 1; }
"$out/sab" > "$out/sab.bin" 2> /dev/null; "$out/key" > "$out/key.bin" 2> /dev/null
"$out/prev" > "$out/prev.bin" 2> "$out/prev.ms"
cmp "$out/prev.bin" "$out/new.bin" || { echo "text_rows_test.sh: FAIL (not the bytes of 13d8aaa5)"; exit 1; }
"$out/none" > /dev/null 2>&1 && { echo "text_rows_test.sh: a text.c that keeps no tile PASSED (it must FAIL)"; exit 1; }
compare() { python3 -I - "$1" "$2" <<'P'
import sys
a, b = (open(f, 'rb').read() for f in sys.argv[1:3])
if len(a) != len(b) or not a: sys.exit('different sizes %d %d' % (len(a), len(b)))
n = worst = 0
for i in range(0, len(a), 65536):
    x, y = a[i:i + 65536], b[i:i + 65536]
    if x != y:
        for p, q in zip(x, y):
            if p != q: n += 1; worst = max(worst, abs(p - q))
print('%d bytes, %d different, %d levels at most' % (len(a), n, worst))
sys.exit(worst > 2 or n * 20000 > len(a))
P
}
compare "$out/old.bin" "$out/new.bin" || { echo "text_rows_test.sh: FAIL"; exit 1; }
compare "$out/old.bin" "$out/sab.bin" > /dev/null 2>&1 && { echo "text_rows_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
cmp -s "$out/new.bin" "$out/key.bin" && { echo "text_rows_test.sh: a tile kept without its colour PASSED (it must FAIL)"; exit 1; }
echo "a page: $(tail -1 "$out/old.ms") ms before, $(tail -1 "$out/prev.ms") in 13d8aaa5, $(tail -1 "$out/new.ms") now"; rm -f "$out"/*.bin
echo "text_rows_test.sh: PASS (sanitizers clean, sabotage caught)"
