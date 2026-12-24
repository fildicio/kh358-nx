#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# sheets_ahead.c: plain and under the thread and address sanitizers must PASS; each sabotage must FAIL; and tiles2d.c,
# origin.c and the host's close use it.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests"; mkdir -p "$out"
src="$root/port/runtime/mods/sheets_ahead.c"
build() { # name, source, flags...
    name=$1; from=$2; shift 2
    cc -std=c11 -Wall -Wextra -O1 -DSHEETS_AHEAD_TEST -DSHEETS_AHEAD_BYTES=5000000u "$@" -I "$root/port" -I "$root/port/runtime/mods" \
        -I "$root/port/host/switch/include" -include khdays_gcc.h -o "$out/$name" "$root/tools/tests/sheets_ahead_test.c" "$from" -lpthread
}
build sheets_ahead "$src" && "$out/sheets_ahead"
build sheets_ahead_t "$src" -g -fsanitize=thread && "$out/sheets_ahead_t"
build sheets_ahead_a "$src" -g -fsanitize=address,undefined && "$out/sheets_ahead_a"
sabotage() { # name, sed script
    sed -e "$2" -e 's|"names.h"|"runtime/mods/names.h"|; s|"\.\./core/rom.h"|"runtime/core/rom.h"|; s|"\.\./\.\./host|"host|; s|"textures.h"|"runtime/mods/textures.h"|' "$src" > "$out/$1.c"
    if sed "$2" "$src" | cmp -s - "$src"; then echo "FAIL: sabotage $1 changed nothing"; exit 1; fi
    build "$1" "$out/$1.c" -g -fsanitize=thread -Wno-unused -Wno-unused-function
    if "$out/$1" > /dev/null 2>&1; then echo "FAIL: sabotage $1 not caught"; exit 1; fi
}
sabotage sheets_nowait 's/(\*at)->state == READING) {$/0) {/'
sabotage sheets_twice 's/ || was_shown(name) / /'
sabotage sheets_nocap 's/ || ready_bytes >= SHEETS_AHEAD_BYTES//'
grep -q 'khdays_sheets_ahead_picture(name' "$root/port/runtime/mods/tiles2d.c"
grep -q 'khdays_sheets_ahead_loaded(name)' "$root/port/runtime/core/origin.c"
grep -q 'khdays_sheets_ahead_stop()' "$root/port/host/switch/window_switch.c"
echo "sheets_ahead_test.sh: PASS (plain, thread and address sanitizers; 3 sabotages caught)"
