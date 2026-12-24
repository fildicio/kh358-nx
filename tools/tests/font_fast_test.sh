#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/font_fast_test.cpp: the letters' painting against commit a0e65b95's; the sabotage must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/font_fast"; mkdir -p "$out"
git -C "$root" show a0e65b95:port/runtime/mods/font_raster.cpp 2>/dev/null |
    sed -e 's/namespace khdays::hd_fonts {/namespace khdays::hd_fonts_old { using namespace khdays::hd_fonts;/' -e 's/draw_glyph(/draw_glyph_old(/' \
        -e 's/int find_glyph(/int find_glyph_old(/' -e 's/^int layout_units(/static int layout_units_old(/' -e 's/^GlyphGeometry glyph_geometry(/GlyphGeometry glyph_geometry_old(/' \
        -e 's/^bool glyph_ink(/bool glyph_ink_old(/' > "$out/old.cpp"
[ -s "$out/old.cpp" ] || { echo "font_fast_test.sh: SKIP (no commit a0e65b95)"; exit 0; }
build() { c++ -std=c++20 -O2 $2 -I"$root/port/runtime/mods" -o "$out/$1" "$root/tools/tests/font_fast_test.cpp" "$out/old.cpp" "$root/port/runtime/mods/font_raster.cpp" || exit 1; }
build t ""; build san "-fsanitize=address,undefined"; build s "-DFONT_FAST_SABOTAGE"
"$out/t" || { echo "font_fast_test.sh: FAIL"; exit 1; }
"$out/san" > /dev/null || { echo "font_fast_test.sh: FAIL (sanitizers)"; exit 1; }
"$out/s" > /dev/null && { echo "font_fast_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
echo "font_fast_test.sh: PASS (every byte the same, sabotage caught)"
