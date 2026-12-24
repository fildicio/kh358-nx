#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# unpack_cache's host test (tools/tests/unpack_cache_test.c): the decoder and its cache wrapper are cut out of
# port/hal/sdk_mi.c as they are (from the MI_ReadUncompLZ8 comment to the end of the file) and built with the real
# port/runtime/core/unpack_cache.c; random and crafted LZ10/LZ11 streams through the reference decoder alone and through
# the cache must leave identical destinations, contexts and results. The sabotage build (the cache keyed on the
# chunk's length alone) must be caught -- FAIL, exit 1. The grep checks prove the settings and ab wiring.
#     tools/tests/unpack_cache_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/unpack_cache"
mkdir -p "$out"
core="$root/port/runtime/core"
start=$(grep -n 'MI_ReadUncompLZ8 (func_02004484)' "$root/port/hal/sdk_mi.c" | head -1 | cut -d: -f1)
[ -n "$start" ] || { echo "unpack_cache_test.sh: the decoder's comment is gone from sdk_mi.c"; exit 1; }
tail -n +"$start" "$root/port/hal/sdk_mi.c" >"$out/lz.inc"
# the decoder before the cache (the commit before the hook), built apart under another name
base=$(git -C "$root" log --format=%H -n1 --diff-filter=A -- port/runtime/core/unpack_cache.c)
git -C "$root" show "$base^:port/hal/sdk_mi.c" | awk '/MI_ReadUncompLZ8 \(func_02004484\)/{p=1} p' |
    sed 's/func_02004484/base_func_02004484/g' >"$out/base_body.inc"
{ printf 'typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef int s32;\n'
  cat "$out/base_body.inc"; } >"$out/unpack_cache_base.c"
# sabotage: the key is the chunk's length alone and a "found" chunk is never compared
sed -e 's|return hash_bytes(h, data, len);|return mix(h, len);|' \
    -e 's|if (len != 0 \&\& memcmp(n->in, data, len) != 0)|if (0)|' "$core/unpack_cache.c" >"$out/unpack_sab.c"
if cmp -s "$core/unpack_cache.c" "$out/unpack_sab.c"; then
    echo "unpack_cache_test.sh: the sabotage edit did not apply"
    exit 1
fi
cflags="-O2 -std=gnu11 -Wall -Wno-unused-label -DLZ_INC=\"$out/lz.inc\" -I$core"
cc $cflags -o "$out/run" "$root/tools/tests/unpack_cache_test.c" "$out/unpack_cache_base.c" "$core/unpack_cache.c" -lpthread || exit 1
cc $cflags -o "$out/run_sab" "$root/tools/tests/unpack_cache_test.c" "$out/unpack_cache_base.c" "$out/unpack_sab.c" -I"$core" -lpthread || exit 1
if ! "$out/run"; then
    echo "unpack_cache_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/run_sab" >/dev/null 2>&1; then
    echo "unpack_cache_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
cf="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$cf" | head -1 | cut -d: -f1)
if [ -z "$gate" ] || ! awk -v to="$gate" 'NR > to - 60 && NR < to && /unpack_cache == 2/' "$cf" | grep -q .; then
    echo "unpack_cache_test.sh: unpack_cache == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'unpack_cache ab: %s' "$cf"; then
    echo "unpack_cache_test.sh: no unpack_cache ab: line"
    exit 1
fi
ps="$root/port/host/switch/profile_switch.c"
if ! grep -q '"unpack_cache = off' "$ps" || ! grep -q 'settings: unpack_cache=%s' "$ps" ||
    ! grep -q 'khdays_unpack_cache = settings.unpack_cache == 1' "$ps"; then
    echo "unpack_cache_test.sh: the setting's template, parse or log line is missing"
    exit 1
fi
echo "unpack_cache_test.sh: PASS (plain passes, sabotage caught, the ab gate, line and setting wired)"
