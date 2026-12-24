#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# mods_index_test.cpp, and rom.cpp still using it.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$root/build/tests"
c++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -o "$root/build/tests/mods_index_test" "$root/tools/tests/mods_index_test.cpp"
"$root/build/tests/mods_index_test"
grep -q 'mods_index::read(' "$root/port/runtime/core/rom.cpp" && grep -q 'mods_index::write(' "$root/port/runtime/core/rom.cpp"
