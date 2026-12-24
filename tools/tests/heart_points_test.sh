#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The heart counter (port/tests/heart_points_test.cpp), its files read at the first heart and ahead on a thread, on any host;
# the ahead ones under the thread sanitizer too, and a run that ends with the thread never collected.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/heart_points"; mkdir -p "$out"; cd "$root/port"
cat > "$out/stubs.c" <<'C'
int khdays_hud_setting(int which) { (void)which; return 1; } /* hud_settings.c needs SDL */
C
cc -c "$out/stubs.c" -o "$out/stubs.o"
build() { n=$1; shift
    c++ -std=c++20 -O1 -g -w "$@" -I ../assets/include -I . -o "$out/$n" tests/heart_points_test.cpp ui/heart_points.cpp ui/kh2_hp_gauge.cpp \
        ui/kh2_hp_config.cpp ui/kh2_enemy_gauge.cpp ../assets/src/kh2_sequence.cpp gfx/kh2_sequence.cpp ui/flat_json.cpp "$out/stubs.o"
}
build plain; build tsan -fsanitize=thread
for mode in --plain --missing --disabled --pickup-loop --final-tick --native-chain; do
    "$out/plain" $mode > /dev/null; "$out/plain" $mode --ahead > /dev/null; "$out/tsan" $mode --ahead > /dev/null
done
echo "heart_points_test.sh: PASS (six modes, read at the first heart and ahead, thread sanitizer)"
