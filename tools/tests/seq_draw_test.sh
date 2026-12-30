#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The HUD pictures' texels: seq_draw.h draws what the plain way drew (seq_draw_ref.h), and faster; once under
# AddressSanitizer. Two sabotages must be caught.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); h="$root/port/host/switch"; t="$root/tools/tests"; out="$root/build/tests/seq_draw"
mkdir -p "$out/port/host/switch" "$out/port/gfx"
cp "$root/port/gfx/sequence_image.h" "$out/port/gfx/"
b() { # name, seq_draw.h's folder, flags
    name=$1; from=$2; shift 2
    w="-std=gnu11 -Wall -Wextra -Werror -I $from -I $t -I $root/port/gfx"
    cc $w "$@" -DREF -c "$t/seq_draw_one.c" -o "$out/ref.o"
    cc $w "$@" -c "$t/seq_draw_one.c" -o "$out/new.o"
    cc $w "$@" "$t/seq_draw_test.c" "$out/ref.o" "$out/new.o" -lm -o "$out/$name"
}
b test "$h" -O2; "$out/test"
b asan "$h" -O1 -g -fsanitize=address,undefined -fno-sanitize=float-cast-overflow -fno-sanitize-recover=all; "$out/asan" > /dev/null
n=0
for s in 's/colour == 0x80808080u/1/' 's/cover(covered, quads\[q\].x0, quads\[q\].x1)/cover(covered, quads[q].x0 + 3, quads[q].x1)/'; do
    n=$((n + 1))
    sed "$s" "$h/seq_draw.h" > "$out/port/host/switch/seq_draw.h"
    cmp -s "$h/seq_draw.h" "$out/port/host/switch/seq_draw.h" && { echo "sabotage $n changed nothing"; exit 1; }
    b sab "$out/port/host/switch" -O2
    if "$out/sab" > /dev/null; then echo "sabotage $n not caught"; exit 1; fi
done
echo "seq_draw_test.sh: PASS (2 sabotages caught)"
