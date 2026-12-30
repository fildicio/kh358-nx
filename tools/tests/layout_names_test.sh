#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/layout_names_test.c: port/ui/layout.c with names that go away; commit a8350a60's (it kept the asker's pointer) must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/layout_names"; mkdir -p "$out"
cat > "$out/stubs.c" <<'S'
#include <stdint.h>
#include "ui/elements.h"
#include "ui/parts.h"
#include "host/app/files.h"
#include "runtime/core/rom.h"
#include "runtime/core/session_log.h"
const char *khdays_ui_part_name(int p) { return p == 0 ? "text" : p == 1 ? "hud" : "none"; }
int khdays_mods_find(const char *r, char *o, int n) { (void)r; (void)o; (void)n; return 0; }
long khdays_host_read_file(const char *p, void *b, size_t n) { (void)p; (void)b; (void)n; return -1; }
void khdays_log(const char *f, ...) { (void)f; }
S
build() { ${CC:-cc} -std=gnu11 -g -w -fsanitize=address,undefined -I"$root/port" -I"$root/port/ui" -o "$out/$1" "$root/tools/tests/layout_names_test.c" "$2" "$out/stubs.c" || { echo "layout_names_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
build new "$root/port/ui/layout.c"
"$out/new" > "$out/new.txt" 2>&1 || { head -20 "$out/new.txt"; echo "layout_names_test.sh: FAIL"; exit 1; }
if git -C "$root" show a8350a60:port/ui/layout.c 2>/dev/null | sed "s#^\#include \"\([a-z0-9_]*\.h\)\"#\#include \"$root/port/ui/\1\"#; s#^\#include \"\.\./#\#include \"$root/port/#" > "$out/old.c" && [ -s "$out/old.c" ]; then
    build old "$out/old.c"
    "$out/old" > "$out/old.txt" 2>&1 && { echo "layout_names_test.sh: the layout that kept the pointers PASSED (it must FAIL)"; exit 1; }
fi
echo "layout_names_test.sh: PASS"
