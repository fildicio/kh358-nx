#!/bin/sh
# picture_fast's host tests: (1) pic_tilebox.h's tile boxes / ground-only class over random layouts
# (tools/tests/picture_fast_test.c; the -DPIC_TILEBOX_SABOTAGE build must FAIL), (2) the _na shaders are the
# plain ones with exactly the one attribute-read line changed (regenerate with the sed below if a base shader
# changes), (3) the ab wiring: picture_fast == 2 in the ++lever_turn gate (look up to 40 lines above it), the
# ab line names the window that ran, the setting is appended last in the struct and the initializer.
#     tools/tests/picture_fast_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/picture_fast"
mkdir -p "$out"
src="$root/tools/tests/picture_fast_test.c"
cc -O2 -std=c11 -o "$out/test" $src -lm || exit 1
cc -O2 -std=c11 -DPIC_TILEBOX_SABOTAGE -o "$out/sab" $src -lm || exit 1
if ! "$out/test"; then
    echo "picture_fast_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab" >/dev/null; then
    echo "picture_fast_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
echo "picture_fast_test.sh: PASS the sabotage build is caught"
# (2) the shader variants
sh=$root/port/switch/shaders
for f in lean walk rest; do
    want="$out/${f}_na.glsl"
    sed 's|^    uint att = attr_at(hud, ivec2(x, y));$|    uint att = (Params.disp3dcnt \& 0xa0u) != 0u ? attr_at(hud, ivec2(x, y)) : 0u; // picture_fast: att is read only by the edge (0x20) and fog (0x80) branches|' \
        "$sh/onescreen_$f.comp.glsl" > "$want"
    if ! cmp -s "$want" "$sh/onescreen_${f}_na.comp.glsl"; then
        echo "picture_fast_test.sh: onescreen_${f}_na.comp.glsl is not the sed of onescreen_$f.comp.glsl"
        exit 1
    fi
    if [ "$(diff "$sh/onescreen_$f.comp.glsl" "$sh/onescreen_${f}_na.comp.glsl" | grep -c '^<')" != 1 ]; then
        echo "picture_fast_test.sh: onescreen_${f}_na.comp.glsl differs in more than one line"
        exit 1
    fi
    # the attribute word is read only under the edge (0x20) and fog (0x80) tests: every use of att, depth, id,
    # edge, fog in finish3d_texel sits behind one of them
    if ! awk '/^uint finish3d_texel/,/^}/' "$sh/onescreen_$f.comp.glsl" | grep -q 'disp3dcnt & 0x20u) != 0u && edge'; then
        echo "picture_fast_test.sh: onescreen_$f's finish3d_texel changed: re-check the _na variant"
        exit 1
    fi
done
echo "picture_fast_test.sh: PASS the three _na shaders are the plain ones with the one line changed"
# (3) the ab wiring
cdk="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$cdk" | head -1 | cut -d: -f1)
if [ -z "$gate" ]; then
    echo "picture_fast_test.sh: no ++lever_turn gate found"
    exit 1
fi
if ! awk -v to="$gate" 'NR > to - 40 && NR < to && /picture_fast == 2/' "$cdk" | grep -q .; then
    echo "picture_fast_test.sh: picture_fast == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'khdays_onescreen_nx_pfast_log(khdays_pic_fast_ab_says(khdays_switch_picture_fast_on()))' "$cdk"; then
    echo "picture_fast_test.sh: the ab block does not label the window that just ran"
    exit 1
fi
if ! grep -q 'picture_fast %s: picture' "$root/port/host/switch/onescreen_deko3d.c"; then
    echo "picture_fast_test.sh: no picture_fast line"
    exit 1
fi
if ! awk '/int picture_fast;/ {seen = 1; next} seen && /^    int / && !/int (pic_full_fast|load_freeze);/ {bad = 1} /} KhdaysSwitchSettings;/ {exit !(seen && !bad)}' \
    "$root/port/host/switch/include/switch_sys.h"; then
    echo "picture_fast_test.sh: picture_fast is not the struct's last field (but the later-appended pic_full_fast)"
    exit 1
fi
if ! awk '/settings = \{/ {on = 1} on && /picture_fast:/ {seen = 1; next} on && seen && /^    [0-9]+,/ && !/(pic_full_fast|load_freeze):/ {bad = 1} on && /^};/ {exit !(seen && !bad)}' \
    "$root/port/host/switch/profile_switch.c"; then
    echo "picture_fast_test.sh: picture_fast is not the initializer's last entry"
    exit 1
fi
echo "picture_fast_test.sh: PASS the ab gate, the just-ran label and the settings' place"
