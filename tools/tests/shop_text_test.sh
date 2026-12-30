#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# shop_text_keep (runtime/menus/shop.c, shop_text.h): the shop's list kept while its words are; four sabotages must be caught.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); m="$root/port/runtime/menus"; out="$root/build/tests/shop_text"
cut_code() { # <dir>: the kept list's code out of shop.c
    mkdir -p "$1"; cp "$m/shop_text.h" "$1/"
    sed -n '/^\/\* The list.s drawing timed/,/^#endif/p' "$m/shop.c" | sed '$d' | sed 's,"\.\./\.\./ui/,"'"$root"'/port/ui/,' > "$1/cut.h"
}
build() { ${CC:-cc} -std=gnu11 -O1 -g -Wall -Wno-parentheses -Wno-unused-function -Wno-unused-variable -fsanitize=address,undefined -I "$1" "$root/tools/tests/shop_text_test.c" -o "$1/t"; }
cut_code "$out"; build "$out"; "$out/t"
n=0
for s in 'cut.h/dry_hash = shop_text_string(dry_hash,/(void)shop_text_string(dry_hash,/' 'shop_text.h/memcmp(k->copy, pixels, bytes) == 0/1/' \
    'cut.h/static void dry_font(u32 surface)/static void dry_font(u32 surface) { (void)surface; } static void dry_font_(u32 surface)/' \
    'cut.h/dry_five((u32)surface, value,/dry_five((u32)surface, 0,/'; do
    n=$((n + 1)); d="$out/s$n"; cut_code "$d"; f=${s%%/*}; cp "$d/$f" "$d/was"
    sed "s/${s#*/}" "$d/was" > "$d/$f"
    cmp -s "$d/was" "$d/$f" && { echo "shop_text_test.sh: FAIL (sabotage $n changed nothing)"; exit 1; }
    build "$d"; if "$d/t" > /dev/null; then echo "shop_text_test.sh: FAIL (sabotage $n not caught)"; exit 1; fi
done
echo "shop_text_test.sh: PASS ($n sabotages caught)"
