#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The logos before the title passed at a press (port/tests/logo_skip_test.c), over the decomp's own states (KHDAYS_DECOMP,
# or external/khdays-decomp). They keep pointers in ints: their `int *h` is made `long *h` here, nothing else.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdl=${SDL3_PREFIX:-/opt/homebrew}; decomp=${KHDAYS_DECOMP:-external/khdays-decomp}
title=$decomp/src/overlays/scenes/ov000_title
[ -f "$title/Ov000_LogoFadeState3.c" ] || { echo "logo_skip_test.sh: no decomp at $decomp (KHDAYS_DECOMP)"; exit 1; }
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir -p "$out/game"
cat > "$out/game/engine.h" <<'H'
void SetMasterBrightnessMain(int); void SetMasterBrightnessSub(int); void Gfx_EnqueueTableCmdAtC(int, void *, int, int);
H
echo '#define ARCHIVE_HANDLE(a, b) ((unsigned)(a) + (b))' > "$out/game/archive.h"
for n in "" 2 3; do
  sed 's/int \*h = (int \*)/long *h = (long *)/' "$title/Ov000_LogoFadeState$n.c" > "$out/state$n.c"
  grep -q 'long \*h = (long \*)' "$out/state$n.c" || { echo "logo_skip_test.sh: not the state this knows"; exit 1; }
done
build() { # the port's file, the program
  clang -std=c17 -g -O1 -w -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -I"$out" -I"$sdl/include" \
    -Iport/runtime/menus port/tests/logo_skip_test.c "$1" port/runtime/scripts/screens.c "$out"/state*.c -L"$sdl/lib" -Wl,-rpath,"$sdl/lib" -lSDL3 -o "$2"
}
clang -std=c17 -Wall -Wextra -Werror -fsyntax-only port/runtime/menus/logo_skip.c
build port/runtime/menus/logo_skip.c "$out/t"; "$out/t"
# what it must catch
sabotage() {
  sed "$2" port/runtime/menus/logo_skip.c | sed 's|"../../host|"../port/host|; s|"../core|"../port/runtime/core|; s|"../scripts|"../port/runtime/scripts|' > "$out/bad.c"
  sed -i.bak "s|\"../port|\"$PWD/port|" "$out/bad.c"
  cmp -s <(sed "$2" port/runtime/menus/logo_skip.c) port/runtime/menus/logo_skip.c && { echo "sabotage $1 changed nothing"; exit 1; }
  build "$out/bad.c" "$out/bad"
  if "$out/bad" > /dev/null 2>&1; then echo "logo_skip_test.sh: sabotage $1 NOT caught"; exit 1; fi
  echo "sabotage $1 caught"
}
sabotage FIRSTFRAME 's/counter <= 0 ||/counter < 0 ||/'
sabotage FLASH 's/LAST_FULL + (FULL - counter)/LAST_FULL/'
sabotage HELD 's/held = 0xffff/held = 0/; s/held = buttons;/held = 0;/'
sabotage OTHERS 's/return DARK + 1;$/return counter + 1;/'
sabotage NOTICE 's/khdays_screens_notice(NULL, NULL);/;/'
echo "logo_skip_test.sh: PASS"
