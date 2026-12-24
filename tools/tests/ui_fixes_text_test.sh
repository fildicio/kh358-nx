#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# UIFIXES's host test for the text hitch's font state (port/ui/text.c's glyph_button):
# a text box open reloads the same NFTR into another block, and the button table built
# from its bytes must come back by content -- same glyph answers, one entry, nothing
# rebuilt (bit-exact) -- while a changed block must rebuild it. The sabotage build (the
# cache serves the old table after a real change) must FAIL the run.
#     tools/tests/ui_fixes_text_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
cc=${CC:-cc}
out=${TMPDIR:-/tmp}/ui_fixes_text_test.$$
plain=$out.plain
sab=$out.sab
trap 'rm -f "$plain" "$sab" "$out.log"' EXIT
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
sdl_libs=$(pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)

if ! $cc -std=c11 -O2 $sdl_cflags -o "$plain" "$root/port/tests/hd_text_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs; then
    echo "ui_fixes_text_test.sh: FAIL -- the plain build did not compile"
    exit 1
fi
if ! "$plain" --ui-fixes-only >/dev/null 2>"$out.log"; then
    echo "ui_fixes_text_test.sh: FAIL -- the plain run (the fix's own path)"
    cat "$out.log"
    exit 1
fi

if ! $cc -std=c11 -O2 -DUI_FIXES_SABOTAGE $sdl_cflags -o "$sab" "$root/port/tests/hd_text_test.c" \
    "$root/port/host/app/hud_settings.c" "$root/port/ui/hitch_text.c" "$root/tools/tests/steps_stub.c" $sdl_libs; then
    echo "ui_fixes_text_test.sh: FAIL -- the sabotage build did not compile"
    exit 1
fi
if "$sab" --ui-fixes-only >/dev/null 2>"$out.log"; then
    echo "ui_fixes_text_test.sh: FAIL -- the sabotage (a changed font block served the stale table) was not caught"
    exit 1
fi
rm -f "$out.log"
echo "ui_fixes_text_test.sh: PASS (identical reload kept bit-exact, changed block rebuilt, sabotage caught)"
