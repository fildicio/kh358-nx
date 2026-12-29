#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/text_run_test.c: text.c against commit 062d4e3f's, which compared the whole canvas at each letter; a
# text.c that does not look under the letter must differ.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/text_run"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
git -C "$root" show 062d4e3f:port/ui/text.c 2>/dev/null |
    sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" > "$out/old.c"
[ -s "$out/old.c" ] || { echo "text_run_test.sh: SKIP (commit 062d4e3f is not here to compare with)"; exit 0; }
sed "s#\"\.\./ui/text\.c\"#\"$root/port/ui/text.c\"#" "$root/port/tests/hd_text_test.c" > "$out/harness_new.c"
sed "s#\"\.\./ui/text\.c\"#\"$out/old.c\"#" "$root/port/tests/hd_text_test.c" > "$out/harness_old.c"
build() { ${CC:-cc} -std=gnu11 -O1 -w $3 $sdl_cflags -I"$root/port/ui" -I"$root/port/tests" "-DHARNESS=\"$out/harness_$2.c\"" -o "$out/$1" "$root/tools/tests/text_run_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs || { echo "text_run_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build new new "-g -fsanitize=address,undefined"
build old old -DOLD_TEXT
build blind new -DTEXT_RUN_SABOTAGE
for seed in 1 2 3 4; do
    "$out/new" $seed > "$out/new.txt" && "$out/old" $seed > "$out/old.txt" || { echo "text_run_test.sh: FAIL (seed $seed did not run)"; exit 1; }
    [ "$(wc -l < "$out/new.txt")" -eq 300 ] || { echo "text_run_test.sh: FAIL (seed $seed: not every frame)"; exit 1; }
    cmp -s "$out/new.txt" "$out/old.txt" || { echo "text_run_test.sh: FAIL (seed $seed)"; diff "$out/new.txt" "$out/old.txt" | head -3; exit 1; }
done
"$out/blind" 1 > "$out/blind.txt"; "$out/old" 1 > "$out/old.txt"
cmp -s "$out/blind.txt" "$out/old.txt" && { echo "text_run_test.sh: FAIL (a text.c that does not look under the letter passed)"; exit 1; }
echo "text_run_test.sh: PASS (4 runs of 300 frames the same, the blind one caught)"
