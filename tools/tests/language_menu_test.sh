#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The title's language list (port/tests/language_menu_test.c), under the address and the thread sanitizers.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdl=${SDL3_PREFIX:-/opt/homebrew}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
python3 - "$out/kept.h" <<'P'
import sys
s = open('port/host/switch/profile_switch.c', encoding='utf-8').read()
s = s[s.index('#define LANGUAGE_FILE'):s.index('void khdays_settings_nickname')]
for name in ('cached', 'console'):  # each run of the game starts them again
    assert s.count('    static int %s' % name) == 1
    line = next(l for l in s.split('\n') if l.startswith('    static int %s' % name))
    s = s.replace(line + '\n', '')
open(sys.argv[1], 'w', encoding='utf-8').write('static int cached, console;\n' + s)
P
flags="-std=c17 -g -O1 -Wall -Wextra -Wno-unknown-pragmas -I$sdl/include -DKEPT=\"$out/kept.h\""
for kind in address,undefined thread; do
  clang $flags -fsanitize=$kind -fno-sanitize-recover=all port/tests/language_menu_test.c port/runtime/menus/language_menu.c \
    port/runtime/scripts/screens.c -L$sdl/lib -Wl,-rpath,$sdl/lib -lSDL3 -o "$out/t"
  echo "$kind:"; "$out/t"
  mkdir -p "$out/mod/layouts/language"; touch "$out/mod/layouts/language/language.txt"
  LANGUAGE_MOD="$out/mod" "$out/t" # the kept index does not know the folder
done
