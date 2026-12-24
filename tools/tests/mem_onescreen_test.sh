#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# mem_onescreen's host tests (MEMONESC): the story's memories (the 3D on both screens, the DS's
# capture/swap) with the secondary screen dropped.
#  (1) tools/tests/mem_onescreen_test.c built with the real port/ui/situation.c, situation_decide.c and
#      composition.c (the composition file parsed too): the detection (the capture/swap state decides
#      field-3d-both, another two-screen scene does not), the engage (only there, mem-onescreen set and
#      lower-shown cleared), and the picture (screens upper at the gameplay layout, the 3D drawn, no
#      shape reading the lower screen -- engine B's 2D compose goes with it; the lever off keeps the
#      halves unchanged). The two sabotages (the engage ignoring the situation; the engage keeping
#      lower-shown) must FAIL the checks they break.
#  (2) the wiring: mem_onescreen appended after fsr_mask in the struct and the initializer, parsed
#      off|on, the ini template line, the settings log line, the engage/disengage log line (its reason
#      and id), the compositions file's mem-onescreen sections (and the halves still gated on
#      lower-shown).
#  (3) no shader proven on hardware changed (this lever changes no shader).
#     tools/tests/mem_onescreen_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/mem_onescreen"
mkdir -p "$out/SDL3"
# the stub SDL header composition.c's backdrop read-ahead needs (the test provides the two functions)
cat > "$out/SDL3/SDL.h" <<'EOF'
#ifndef MEM_ONESCREEN_TEST_SDL_H
#define MEM_ONESCREEN_TEST_SDL_H
#define SDLCALL
typedef struct SDL_Thread { int unused; } SDL_Thread;
typedef int (*SDL_ThreadFunction)(void *data);
SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn, const char *name, void *data);
void SDL_WaitThread(SDL_Thread *thread, int *status);
#endif
EOF
# the port's own compositions, compiled in as the build does (port/CMakeLists.txt khdays_embed_text)
python3 - "$root/port/ui/compositions/port_days.txt" "$out/compositions_port.c" <<'PYEOF'
import sys
data = open(sys.argv[1], 'rb').read()
with open(sys.argv[2], 'w') as out:
    out.write('const unsigned char khdays_compositions_port[] = {')
    out.write(','.join('0x%02x' % b for b in data) + ', 0};\n')
    out.write('const unsigned int khdays_compositions_port_size = %du;\n' % len(data))
PYEOF
# (1)
build() { # name, defines...
    name=$1; shift
    cc -std=c11 -O1 -Wall -Wno-unused-function -Wno-unknown-pragmas -I "$root/port" -I "$out" \
        -DKHDAYS_PORT_COMPOSITIONS_FILE="\"$root/port/ui/compositions/port_days.txt\"" "$@" \
        -o "$out/$name" "$root/tools/tests/mem_onescreen_test.c" "$root/port/ui/situation.c" \
        "$root/port/ui/situation_decide.c" "$root/port/ui/composition.c" "$out/compositions_port.c" -lm || exit 1
}
build test
if ! "$out/test"; then
    echo "mem_onescreen_test.sh: the test FAILED (it must PASS)"; exit 1
fi
for sab in MEM_ONESCREEN_SABOTAGE MEM_ONESCREEN_SABOTAGE_SHOWN VEILFIX_SABOTAGE; do
    build "sab_$sab" "-D$sab"
    if "$out/sab_$sab" >/dev/null 2>&1; then
        echo "mem_onescreen_test.sh: the -D$sab build PASSED (the test must catch it)"; exit 1
    fi
    echo "mem_onescreen_test.sh: -D$sab build FAILS as required"
done
# (2)
h="$root/port/host/switch/include/switch_sys.h"
grep -qE '^    int mem_onescreen;' "$h" || { echo "mem_onescreen_test.sh: the struct field is missing"; exit 1; }
last=$(awk '/^} KhdaysSwitchSettings;/{print prev} {if ($0 ~ /^    int [a-z_0-9]+;/) prev=$2}' "$h")
# (later settings may follow it: only its place right after fsr_mask is checked below)
awk '/^    int fsr_mask;/{f=NR} /^    int mem_onescreen;/{m=NR} END{exit !(m > f)}' "$h" || \
    { echo "mem_onescreen_test.sh: mem_onescreen is not after fsr_mask in the struct"; exit 1; }
p="$root/port/host/switch/profile_switch.c"
grep -qF '0,   /* mem_onescreen:' "$p" || { echo "mem_onescreen_test.sh: the initializer is missing"; exit 1; }
grep -qF 'strcasecmp(key, "mem_onescreen")' "$p" || { echo "mem_onescreen_test.sh: the parse is missing"; exit 1; }
grep -qF 'read_switch(key, value, &settings.mem_onescreen)' "$p" || \
    { echo "mem_onescreen_test.sh: the parse does not read off|on"; exit 1; }
grep -qF '"mem_onescreen = off' "$p" || { echo "mem_onescreen_test.sh: the ini template line is missing"; exit 1; }
grep -qF '"settings: mem_onescreen=%s"' "$p" || { echo "mem_onescreen_test.sh: the settings log line is missing"; exit 1; }
# the ordering the four places must agree on: mem_onescreen's line follows fsr_mask's in each
for place in '0,   /* fsr_mask:' '0,   /* mem_onescreen:'; do
    grep -qF "$place" "$p" || { echo "mem_onescreen_test.sh: '$place' is missing"; exit 1; }
done
awk '/0,   \/\* fsr_mask:/{f=NR} /0,   \/\* mem_onescreen:/{m=NR} END{exit !(m == f + 1)}' "$p" || \
    { echo "mem_onescreen_test.sh: the initializer's order is not fsr_mask, mem_onescreen"; exit 1; }
awk '/strcasecmp\(key, "fsr_mask"\)/{f=NR} /strcasecmp\(key, "mem_onescreen"\)/{m=NR} END{exit !(m > f)}' "$p" || \
    { echo "mem_onescreen_test.sh: the parse's order is not fsr_mask, mem_onescreen"; exit 1; }
awk '/"fsr_mask = off/{f=NR} /"mem_onescreen = off/{m=NR} END{exit !(m == f + 1)}' "$p" || \
    { echo "mem_onescreen_test.sh: the ini template's order is not fsr_mask, mem_onescreen"; exit 1; }
awk '/settings: fsr_mask=/{f=NR} /settings: mem_onescreen=/{m=NR} END{exit !(m == f + 1)}' "$p" || \
    { echo "mem_onescreen_test.sh: the settings log's order is not fsr_mask, mem_onescreen"; exit 1; }
o="$root/port/host/render/onescreen.c"
grep -qF 'khdays_situation_mem_onescreen(s, khdays_switch_settings()->mem_onescreen)' "$o" || \
    { echo "mem_onescreen_test.sh: the engage is not wired to the setting"; exit 1; }
grep -qF 'mem_onescreen: %s (reason: %s, game scene %d, engine swaps %u)' "$o" || \
    { echo "mem_onescreen_test.sh: the engage/disengage log line is missing"; exit 1; }
grep -qF 'KHDAYS_ST_MEM_ONESCREEN' "$root/port/ui/situation.c" || \
    { echo "mem_onescreen_test.sh: the engage does not set the state"; exit 1; }
grep -qF 'MEM_ONESCREEN_SABOTAGE' "$root/port/ui/situation.c" || \
    { echo "mem_onescreen_test.sh: the sabotage hooks are missing"; exit 1; }
d="$root/port/ui/compositions/port_days.txt"
grep -qF '[field-3d-both if mem-onescreen !hud dialog]' "$d" || \
    { echo "mem_onescreen_test.sh: the mem-onescreen dialog section is missing"; exit 1; }
n=$(grep -c '!mem-onescreen]' "$d")
[ "$n" -eq 2 ] || { echo "mem_onescreen_test.sh: expected 2 '!mem-onescreen' gates, got $n"; exit 1; }
grep -qF '[field-3d-both if lower-shown hud]' "$d" || \
    { echo "mem_onescreen_test.sh: the halves are no longer gated on lower-shown"; exit 1; }
# (3)
if ! (cd "$root" && git diff --quiet HEAD -- port/switch/shaders port/shaders port/gfx/onescreen.h); then
    echo "mem_onescreen_test.sh: a shader or gfx/onescreen.h was edited (this lever changes none)"; exit 1
fi
echo "mem_onescreen_test.sh: PASS"
