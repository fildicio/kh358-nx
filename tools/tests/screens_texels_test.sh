#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The colours of the DS screens the shop and the camp draw (screens_texels.h), its sabotage, and what the texture code must keep:
# the format given is used, and a picture not whole yet is never drawn (24 Dec: half the save page was old memory after Continue).
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/screens_texels"
mkdir -p "$out"
fail() { echo "screens_texels_test.sh: FAIL -- $1"; exit 1; }
cc -std=c11 -Wall -Wextra -Werror "$root/tools/tests/screens_texels_test.c" -o "$out/t" || fail "does not build"
"$out/t" || fail "the colours are wrong"
cc -std=c11 -DTEXELS_SABOTAGE "$root/tools/tests/screens_texels_test.c" -o "$out/s" || fail "the sabotage does not build"
"$out/s" > /dev/null && fail "the sabotage PASSED"
s="$root/port/host/switch/screens_deko3d.cpp"
grep -q 't->kind = texel_kind(format);' "$s" || fail "SDL_CreateTexture drops the format"
grep -q 'khdays_texels_rgba(rgba, (const uint8_t \*)pixels' "$s" || fail "SDL_UpdateTexture does not turn the words round"
[ "$(grep -c 'texture->waiting) {' "$s")" -ge 3 ] || fail "a draw takes a picture that is not whole"
grep -q 'if (khdays_screens_pictures_waiting())' "$root/port/host/screens/overhaul_camp_screen.c" || fail "the save page does not wait for its pictures"
# the title makes the save page's textures ahead (0.45 s held at CONTINUE before)
camp="$root/port/host/screens/overhaul_camp_screen.c"
grep -q 'load_ahead(renderer);' "$camp" || fail "the title no longer makes the pages' textures ahead"
grep -q 'khdays_camp_preloaded() &&' "$camp" || fail "the title would decode the pictures itself"
[ "$(grep -c 'backend.hurry = 1;' "$s")" -eq 4 ] || fail "a picture wanted now goes up at the slow rate"
# the white pixel every plain fill reads: the pass's staging is started once, before the backend is made (26 Dec: the language
# list had no veil and no chosen row, the pass's next picture had taken the pixel's bytes)
awk '/^void khdays_screens_overlay\(/{p=1} p{print} p&&/^}/{exit}' "$s" > "$out/pass.txt"
[ "$(grep -c 'r.upload_at = 0;' "$out/pass.txt")" -eq 1 ] || fail "a pass starts its staging more than once"
[ "$(grep -n 'r.upload_at = 0;' "$out/pass.txt" | cut -d: -f1)" -lt "$(grep -n 'if (!make_backend' "$out/pass.txt" | cut -d: -f1)" ] ||
    fail "the white pixel's bytes are given to the pass's next picture"
echo "screens_texels_test.sh: PASS"
