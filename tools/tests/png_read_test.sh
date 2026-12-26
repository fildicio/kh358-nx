#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# port/tests/png_read_test.c over the repository's PNGs, broken files, and PNG_MORE (a file: a path a line), under the
# address and undefined sanitizers. Also: the readers on the loading path keep their one read (_IONBF).
set -euo pipefail
cd "$(dirname "$0")/../.."
sdl=${SDL3_PREFIX:-/opt/homebrew}; out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
clang -std=gnu11 -g -O1 -w -fsanitize=address,undefined -fno-sanitize-recover=address -Iassets/third_party -Ithird_party/stb -I"$sdl/include" \
  $(find . -name stb_image.h -not -path './external/*' -exec dirname {} \; | sort -u | sed 's/^/-I/') \
  port/tests/png_read_test.c -L"$sdl/lib" -Wl,-rpath,"$sdl/lib" -lSDL3 -o "$out/t"
find port assets tools docs -name '*.png' -not -path '*/node_modules/*' | head -200 > "$out/list"
one=$(head -1 "$out/list"); [ -n "$one" ] || { echo "png_read_test.sh: no PNG in the repository"; exit 1; }
: > "$out/empty.png"; head -c 200 "$one" > "$out/short.png"; head -c 5000 /dev/urandom > "$out/noise.png"
printf '%s\n' "$out/empty.png" "$out/short.png" "$out/noise.png" "$out/none.png" >> "$out/list"
[ -z "${PNG_MORE:-}" ] || cat "$PNG_MORE" >> "$out/list"
tr '\n' '\0' < "$out/list" | xargs -0 -n 2000 "$out/t" | grep -E 'FAIL|png_read_test'
for f in port/runtime/mods/textures.c port/runtime/mods/import_cache.cpp port/host/render/png_io.c port/host/switch/sdl3_shim.c; do
  grep -q 'setvbuf(.*_IONBF' "$f" || { echo "png_read_test.sh: $f reads through the 1 KB buffer again"; exit 1; }
done
echo "png_read_test.sh: PASS"
