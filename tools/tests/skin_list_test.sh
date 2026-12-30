#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# skin_list: a room piece's triangles in the view alone draw what the whole piece did, and the code that must use it.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/skin_list"; mkdir -p "$out"
fail() { echo "skin_list_test.sh: FAIL -- $1"; exit 1; }
src="$root/tools/tests/skin_list_test.c"; skin="$root/port/host/switch/skin_deko3d.c"; models="$root/port/runtime/mods/models.cpp"
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined "$src" -o "$out/t" || fail "does not build"
"$out/t" || fail "the picture differs"
cc -std=c11 -DSKIN_LIST_SABOTAGE "$src" -o "$out/s" || fail "the sabotage does not build"
"$out/s" > /dev/null && fail "the sabotage PASSED"
# a fill keeps every corner's light: never a list
grep -q 'r->lit_mode != LIT_FILL && list_kept > 0u && list_kept < (uint32_t)triangles' "$skin" || fail "a fill may take a list"
# the kernel's binding holds the lists
[ "$(grep -c 'NEUTRAL_BYTES + LIST_BYTES' "$skin")" = 2 ] || fail "the block and its binding differ"
# no row read by the mesh's own numbering is left in the draw
grep -q 'gpu_rows + static_cast<std::int32_t>(t)' "$models" && fail "a draw names the whole mesh's rows"
grep -q 'if (celled && gpu_wants) {' "$models" || fail "the partial path would get a list"
echo "skin_list_test.sh: PASS (20000 meshes, sabotage caught)"
