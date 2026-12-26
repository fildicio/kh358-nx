#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/face_sheet_test.c: a mod's talk face drawn by the letters' canvas, with few and with more than 4095
# pictures registered before it (a word's id has 12 bits), and with the letters asked before the face's tiles are mapped.
# With a face's tiles and picture (raw bytes) as arguments, the same on them.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/face_sheet"; mkdir -p "$out"
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
sed "s#\"\.\./ui/text\.c\"#\"$root/port/ui/text.c\"#; s/^uint32_t khdays_tiles2d_bg_tile(/uint32_t harness_bg_tile(/; s/^const KhdaysTextureReplacement \*khdays_textures_replacement(/const KhdaysTextureReplacement *harness_replacement(/" \
    "$root/port/tests/hd_text_test.c" > "$out/harness.c"
${CC:-cc} -std=gnu11 -g -O1 -w -fsanitize=address,undefined -D_strdup=strdup $sdl_cflags -I"$root/port/host/switch/include" \
    -I"$root/port/host/switch" -I"$root/port" -I"$root/port/ui" -I"$root/port/tests" "-DHARNESS=\"$out/harness.c\"" -o "$out/test" \
    "$root/tools/tests/face_sheet_test.c" "$root/port/runtime/mods/tiles2d.c" "$root/port/runtime/mods/textures.c" \
    "$root/port/gfx/mips.c" "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" \
    "$root/tools/tests/steps_stub.c" $sdl_libs -lpthread -lm || { echo "face_sheet_test.sh: FAIL (did not compile)"; exit 1; }
bad=0
for others in 0 4352; do
    for first in 1 0; do
        "$out/test" $others $first "$@" 2> "$out/err" || { grep -m3 -E "ERROR|runtime error" "$out/err"; bad=1; echo "  ^ FAIL"; }
    done
done
[ $bad = 0 ] || { echo "face_sheet_test.sh: FAIL"; exit 1; }
echo "face_sheet_test.sh: PASS"
