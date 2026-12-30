#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# fsr_mask's host tests (FSRMASK):
#  (1) tools/tests/fsr_mask_test.c: the CPU model -- the picture pass's mark (gfx/onescreen.h with KO_MARK3D)
#      on a picture with a 3D region and a 2D HUD region, and the present's masked grow: EASU + the light
#      RCAS on the 3D region's pixels, the plain bilinear on the 2D region's; the "mask ignored" and
#      "mask inverted" sabotages must FAIL that check (both are run inside the C test).
#  (2) the wiring: fsr_mask appended after hd_pool_mb in the struct and the initializer, parsed (off|on|ab),
#      the ini template line, the settings log, fsr_mask == 2 in the ++lever_turn gate, the window line
#      (the window's name, the upscale pass GPU ms on vs off, the frame's total), the ab reader, the take API.
#  (3) the binding audit (the prior failure mode: levers whose CPU tests passed but that drew nothing): every
#      changed shader against what the host binds and uploads -- image bindings and formats against the host's
#      describe() order, buffer/sampler slots in the bound range, one local_size across the compute passes, the
#      mark reaching the out_picture store's alpha in each pass, present_fsr_mask.frag's bindings identical to
#      present_easu.frag's (the host's existing EASU wiring serves both), and the host's masked-grow block
#      (the shader pair, the pushed Grow uniforms, the slot != 4 gate for frame_gen, the marks getter).
#  (4) sabotages (in copies of the tree) must FAIL the audit: a moved sampler binding, the slot != 4 gate
#      removed, a changed image format.
#     tools/tests/fsr_mask_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/fsr_mask"
mkdir -p "$out"
cc -O1 -Wall -Wno-unused-parameter -o "$out/fsr_mask_test" "$root/tools/tests/fsr_mask_test.c" -lm || { echo "fsr_mask_test.sh: build failed"; exit 1; }
"$out/fsr_mask_test" || exit 1
grep -q 'range.b) < 1.0 / 64.0)' "$root/port/switch/shaders/present_fsr_mask.frag.glsl" || { echo "fsr_mask_test.sh: the shader's flat test is not the model's 1/64"; exit 1; }

# check_tree <root>: the structural checks and the binding audit; prints the first failure and returns 1
check_tree() {
    r=$1
    sw="$r/port/host/switch"
    sh="$r/port/switch/shaders"
    fail() { echo "fsr_mask_test.sh: $1"; return 1; }
    # (2) the wiring: the struct's field after hd_pool_mb, the initializer, the parse (off|on|ab), the template,
    #     the settings log
    grep -qE '^    int fsr_mask;' "$sw/include/switch_sys.h" || fail "fsr_mask is not in the struct" || return 1
    awk '/int hd_pool_mb;/{h=1} h&&/^    int fsr_mask;/{ok=1} /^} KhdaysSwitchSettings;/{exit} END{exit !ok}' \
        "$sw/include/switch_sys.h" || fail "fsr_mask is not appended after hd_pool_mb" || return 1
    grep -qF '0,   /* fsr_mask:' "$sw/profile_switch.c" || fail "fsr_mask's initializer line is missing" || return 1
    grep -q 'strcasecmp(key, "fsr_mask")' "$sw/profile_switch.c" || fail "fsr_mask is not parsed" || return 1
    grep -A4 'strcasecmp(key, "fsr_mask")' "$sw/profile_switch.c" | grep -q 'settings.fsr_mask = 2' || fail "fsr_mask ab is not parsed" || return 1
    grep -q '"fsr_mask = off ' "$sw/profile_switch.c" || fail "no ini template line" || return 1
    grep -q 'settings: fsr_mask=%s' "$sw/profile_switch.c" || fail "no settings log line" || return 1
    # the ab gate and reader
    grep -qF 'khdays_switch_settings()->fsr_mask == 2 ||' "$sw/compose2d_deko3d.c" || fail "fsr_mask == 2 is not in the lever_turn gate" || return 1
    awk '/fsr_mask == 2 \|\|/{g=1} g&&/\+\+lever_turn/{ok=1} END{exit !ok}' "$sw/compose2d_deko3d.c" || fail "the gate does not reach ++lever_turn" || return 1
    grep -A4 'int khdays_switch_fsr_mask_on' "$sw/compose2d_deko3d.c" | grep -q 'lever_turn & 1u' || fail "ab does not flip on lever_turn & 1" || return 1
    grep -B1 -A1 'khdays_fsr_mask_window_say();' "$sw/compose2d_deko3d.c" | grep -q 'fsr_mask == 2' || fail "the window line is not called at the flip" || return 1
    # the window line: the window's name, the upscale pass GPU ms on vs off, the frame's total
    grep -q 'fsr_mask: %s window, upscale pass GPU ms mean %.2f (on) vs %.2f (off), the frame.s total' "$sw/onescreen_switch.c" || fail "the window line's format changed" || return 1
    grep -q 'khdays_present_fsr_mask_take' "$sw/onescreen_switch.c" || fail "the window line does not take the present's buckets" || return 1
    grep -q 'void khdays_present_fsr_mask_take' "$sw/present_deko3d.cpp" || fail "the take API is gone" || return 1
    # (3) the binding audit: the host's describe() order (onescreen_deko3d.c) the images must match
    #     0 color3d r32ui, 1 attr3d r32ui, 2 upper2d rgba8, 3 lower2d rgba8, 4 out_picture rgba8,
    #     5 backdrop rgba8, 6 hud_color3d r32ui, 7 hud_attr3d r32ui
    contract_ok() { # <shader>: image bindings' formats against the table, slots in the bound range
        grep -E '^layout\(binding = [0-9]+, (r32ui|rgba8|rgba16f)\) uniform .*image2D' "$1" | while IFS= read -r line; do
            n=$(echo "$line" | sed -E 's/^layout\(binding = ([0-9]+),.*/\1/')
            fmt=$(echo "$line" | sed -E 's/^layout\(binding = [0-9]+, ([a-z0-9]+)\).*/\1/')
            want=rgba8
            case "$n" in 0 | 1 | 6 | 7) want=r32ui ;; esac
            if [ "$fmt" != "$want" ]; then echo "$1: image at binding $n is $fmt, the host binds $want"; exit 42; fi
            if [ "$n" -gt 7 ]; then echo "$1: image binding $n is past the bound 0..7"; exit 42; fi
        done || return 1
        grep -E '^layout\(binding = [0-9]+, std430\)' "$1" | sed -E 's/^layout\(binding = ([0-9]+),.*/\1/' | while IFS= read -r n; do
            if [ "$n" -gt 4 ]; then echo "$1: buffer binding $n is past the bound 0..4"; exit 42; fi
        done || return 1
        grep -E '^layout\(binding = [0-9]+\) uniform sampler' "$1" | sed -E 's/^layout\(binding = ([0-9]+)\).*/\1/' | while IFS= read -r n; do
            if [ "$n" -gt 1 ]; then echo "$1: sampler binding $n is past the bound 0..1"; exit 42; fi
        done || return 1
        return 0
    }
    local_size=$(grep -h '^layout(local_size' "$sh"/onescreen*.glsl | sort -u | wc -l)
    [ "$local_size" -eq 1 ] || fail "the compute passes do not share one local_size" || return 1
    for f in "$sh"/onescreen*.glsl "$sh"/picquad.frag.glsl "$sh"/picquads.frag.glsl; do
        contract_ok "$f" || return 1
    done
    # the mark reaches the out_picture store's alpha in every marked pass: the store's alpha argument is
    # float(MARK) and MARK is assigned at the decision points (>= 2 places), so it is not a constant
    for f in "$sh"/onescreen_lean.comp.glsl "$sh"/onescreen_lean_na.comp.glsl "$sh"/onescreen_piece.comp.glsl \
             "$sh"/onescreen_walk.comp.glsl "$sh"/onescreen_walk_na.comp.glsl "$sh"/onescreen_rest.comp.glsl \
             "$sh"/onescreen_rest_na.comp.glsl "$sh"/onescreen_ovrec.comp.glsl "$sh"/onescreen_ovrep.comp.glsl \
             "$sh"/picquad.frag.glsl; do
        grep -q 'float(nx_mark3d)' "$f" || fail "$(basename "$f"): the store's alpha is not the mark" || return 1
        want=2
        case "$f" in *ovrec* | *ovrep*) want=1 ;; esac # the ov passes fold every decision into one ov_texel rule
        [ "$(grep -c 'nx_mark3d = ' "$f")" -ge "$want" ] || fail "$(basename "$f"): the mark has no decision points" || return 1
    done
    # the generated shader: the same, its SSA names (the mark variable is whatever dxc named it: the store's
    # alpha is float(NAME) and NAME is assigned >= 3 times)
    mark=$(grep 'imageStore(out_picture' "$sh"/onescreen.comp.glsl | grep -o 'float(_[0-9]\+)' | tail -1)
    [ -n "$mark" ] || fail "onescreen.comp.glsl: the store's alpha is not a mark variable" || return 1
    mark=${mark#float(}; mark=${mark%)}
    [ "$(grep -c "$mark = " "$sh"/onescreen.comp.glsl)" -ge 2 ] || fail "onescreen.comp.glsl: $mark is not the marked decision" || return 1
    # pic_quads' quads carry the marks too since REPORT-quadsfsr.md: the store's alpha is the fragment's
    # mark, assigned at the record class's decision points (the ground's own, a shape's -- an image run's
    # clears it through the blend's alpha factors, onescreen_deko3d.c's run draws)
    grep -q 'float(mark)' "$sh"/picquads.frag.glsl || fail "picquads.frag: the store's alpha is not the mark" || return 1
    [ "$(grep -c 'mark = ' "$sh"/picquads.frag.glsl)" -ge 2 ] \
        || fail "picquads.frag: the mark has no decision points" || return 1
    # present_fsr_mask.frag: the bindings identical to present_easu.frag's (the host's EASU wiring serves both),
    # the mask read (the picture's alpha at the source texel), and no EASU anywhere but here and easu's
    grep '^layout' "$sh"/present_easu.frag.glsl | sed 's/Easu {/Grow {/' > "$out/easu.layout"
    grep '^layout' "$sh"/present_fsr_mask.frag.glsl > "$out/fsr_mask.layout"
    diff "$out/easu.layout" "$out/fsr_mask.layout" >/dev/null \
        || fail "present_fsr_mask.frag's bindings are not present_easu.frag's" || return 1
    grep -q 'texelFetch(u_screen, src, 0).a < 0.5' "$sh"/present_fsr_mask.frag.glsl || fail "the masked grow does not read the mark" || return 1
    grep -q 'clamp(ivec2(floor(in_uv \* size))' "$sh"/present_fsr_mask.frag.glsl || fail "the mark is not read at the nearest source texel" || return 1
    # the host's masked-grow wiring: the shader loaded and bound beside EASU, the Grow uniforms pushed, the
    # slot != 4 gate (frame_gen's generated frames carry LSFG's alpha, not marks), the marks getter
    grep -q 'load_shader(present_fsr_mask_frag_dksh' "$sw/present_deko3d.cpp" || fail "present_fsr_mask.frag is not loaded" || return 1
    grep -q '{&present.vertex, &present.fsr_mask}' "$sw/present_deko3d.cpp" || fail "the masked shader pair is not bound" || return 1
    grep -B6 'present.fsr_mask_said' "$sw/present_deko3d.cpp" | grep -q 'pushConstants' || fail "the Grow uniforms are not pushed" || return 1
    grep -q 'khdays_switch_fsr_mask_on() && slot != 4' "$sw/present_deko3d.cpp" || fail "the frame_gen slot is not excluded from the masked grow" || return 1
    grep -q 'khdays_onescreen_nx_picture_marks()' "$sw/present_deko3d.cpp" || fail "the present does not ask whether the picture carries marks" || return 1
    grep -q 'int khdays_onescreen_nx_picture_marks(void)' "$sw/onescreen_deko3d.c" || fail "the marks getter is gone" || return 1
    # every picture path writes the marks since REPORT-quadsfsr.md (pic_quads' quads write them in the
    # alpha byte too), so the getter reports them unconditionally -- the old per-quads fallback is gone
    grep -A3 'int khdays_onescreen_nx_picture_marks' "$sw/onescreen_deko3d.c" | grep -q 'return 1;' \
        || fail "the marks getter does not report the marks every picture path writes" || return 1
    if grep -A3 'int khdays_onescreen_nx_picture_marks' "$sw/onescreen_deko3d.c" | grep -q 'quads_last'; then
        fail "the marks getter still excludes pic_quads (REPORT-quadsfsr.md: its quads write the marks)"
        return 1
    fi
    # the timings: the picture draw's delta bucketed by the slot's way, taken by the window line
    grep -q 'grow_ms\[present.grow_masked\[staging\] != 0\]' "$sw/present_deko3d.cpp" || fail "the draw's delta is not bucketed by the way it grew" || return 1
    grep -q 'present.grow_masked\[staging\] = (unsigned)masked' "$sw/present_deko3d.cpp" || fail "the slot's way is not recorded for its stamps" || return 1
    # the dksh rule (the build compiles it) and the generated pair in step (the HLSL carries the marks)
    grep -q 'present_fsr_mask.frag.glsl' "$r/port/switch/CMakeLists.txt" || fail "no dksh rule for present_fsr_mask.frag" || return 1
    grep -q 'KO_MARK3D' "$r/port/shaders/onescreen.hlsl" || fail "the generated shader's HLSL lost the marks" || return 1
    grep -q 'KO_MARK3D' "$r/port/gfx/onescreen.h" || fail "the shared model lost the marks" || return 1
    return 0
}
check_tree "$root" || exit 1
echo "fsr_mask_test.sh: wiring and binding audit ok"
# (4) sabotages: copies of the tree with one wire cut must FAIL the audit
sab="$out/sab"
rm -rf "$sab"; mkdir -p "$sab/port/host/switch/include" "$sab/port/switch/shaders" "$sab/port/shaders" "$sab/port/switch"
cp "$root"/port/host/switch/*.c "$root"/port/host/switch/*.cpp "$sab/port/host/switch/"
cp "$root"/port/host/switch/include/switch_sys.h "$sab/port/host/switch/include/"
cp "$root"/port/switch/shaders/*.glsl "$sab/port/switch/shaders/"
cp "$root"/port/shaders/onescreen.hlsl "$sab/port/shaders/"
cp "$root"/port/switch/CMakeLists.txt "$sab/port/switch/"
cp "$root"/port/gfx/onescreen.h "$sab/port/gfx/onescreen.h" 2>/dev/null || { mkdir -p "$sab/port/gfx"; cp "$root"/port/gfx/onescreen.h "$sab/port/gfx/"; }
sed -i.bak 's/layout(binding = 0) uniform sampler2D u_screen/layout(binding = 1) uniform sampler2D u_screen/' "$sab/port/switch/shaders/present_fsr_mask.frag.glsl"
if check_tree "$sab" >/dev/null 2>&1; then echo "fsr_mask_test.sh: SABOTAGE (moved sampler binding) NOT caught"; exit 1; fi
cp "$root/port/switch/shaders/present_fsr_mask.frag.glsl" "$sab/port/switch/shaders/"
sed -i.bak 's/khdays_switch_fsr_mask_on() && slot != 4/khdays_switch_fsr_mask_on()/' "$sab/port/host/switch/present_deko3d.cpp"
if check_tree "$sab" >/dev/null 2>&1; then echo "fsr_mask_test.sh: SABOTAGE (frame_gen gate removed) NOT caught"; exit 1; fi
cp "$root/port/host/switch/present_deko3d.cpp" "$sab/port/host/switch/"
sed -i.bak 's/layout(binding = 4, rgba8) uniform writeonly image2D out_picture/layout(binding = 4, rgba16f) uniform writeonly image2D out_picture/' "$sab/port/switch/shaders/onescreen_lean.comp.glsl"
if check_tree "$sab" >/dev/null 2>&1; then echo "fsr_mask_test.sh: SABOTAGE (image format changed) NOT caught"; exit 1; fi
cp "$root/port/switch/shaders/onescreen_lean.comp.glsl" "$sab/port/switch/shaders/"
echo "fsr_mask_test.sh: sabotages caught"
echo "fsr_mask_test.sh: PASS"
