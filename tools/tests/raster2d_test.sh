#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# RASTER2D's host tests (settings.ini raster2d, port/host/switch/raster2d_draw.[ch], docs/STUDY-2D-RASTER.md):
#  (1) tools/tests/raster2d_test.c: the draw list rasterized on the CPU (the shader's per-dot twin, back to front and as the compute pass's binned front-to-back walk) against compose_host.c's
#      kd_pixel over synthetic frames -- byte for byte, the alpha mark included -- the gate's refusals each under its
#      reason, and a hostile-description fuzz under ASAN+UBSAN (no read or write out of bounds);
#  (2) the sabotages MUST fail it: the cell lists losing cells (BINLAST) or walked the wrong way (BINORDER), wrong priority, window ignored, blend factor lost (an effect frame
#      drawn as plain), the 3D mark (alpha byte) lost, a flip ignored, elements drawn under everything, the left-out
#      parts drawn, a BLOCKY image read a texel a DS pixel, a layer's direct image drawn, brightness ignored, the windows'
#      effect bit ignored, every layer a first target, the 5-bit / 8-bit arithmetic swapped, an EVY past 16 drawn, the
#      master brightness applied to the picture, a read past the fragment's bounds (desc / hd) trusted;
#  (3) the settings wiring (raster2d appended after hd_3d_once_skin: struct, initializer, parse, ini template, log line);
#  (4) the GPU wiring, checked textually: a compute pass only (no graphics call, the old shaders gone), a thread a DS dot,
#      the cell lists walked front to back, desc/hd read only through their bounded helpers, the once-per-300 log line, the gate in front of every draw, the reuse2d skip left alone (the draw is inside `dispatch');
#  (5) scripts/check-draw-state.py and scripts/check-gl2d-bindings.py cover the new files and shaders.
#     tools/tests/raster2d_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/raster2d"
sw="$root/port/host/switch"
sh="$root/port/switch/shaders"
mkdir -p "$out"
fail() { echo "raster2d_test.sh: $1"; exit 1; }
CC="${CC:-cc}"
build() { # name, extra flags...
    name=$1; shift
    $CC -std=c11 -O1 -g -ffp-contract=off -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
        -I "$root/port" -I "$sw" -I "$sw/gl2d" "$@" -o "$out/$name" "$root/tools/tests/raster2d_test.c" \
        "$sw/raster2d_draw.c" "$sw/gl2d/compose_host.c" -lm || fail "build of $name failed"
}
# one sabotage (the loop below runs them on every core): its build must FAIL the test
if [ "${1:-}" = --sabotage ]; then
    build "sab_$2" -DR2D_SABOTAGE_$2
    "$out/sab_$2" > "$out/sab_$2.log" 2>&1
    code=$?
    [ "$code" != 0 ] || fail "the $2 sabotage PASSED: the test does not catch it"
    [ "$2" = UNBOUNDED ] && [ "$code" = 139 ] && echo "a read past the memory (SIGSEGV)" >> "$out/sab_$2.log" || # what it is there to do
        grep -q 'raster2d_test: FAIL' "$out/sab_$2.log" || fail "the $2 sabotage did not run to its verdict (killed, or not started)"
    echo "raster2d_test.sh: sabotage $2 caught ($(grep -c . "$out/sab_$2.log") lines of failure)"
    exit 0
fi
build raster2d_test -fsanitize=address,undefined -fno-sanitize-recover=all
"$out/raster2d_test" > "$out/plain.log" 2>&1 &
plain=$!
printf '%s\n' KEEPALL CAUSES BINLAST BINORDER PRIORITY WINDOW BLEND MARK FLIP ELORDER LEFTOUT ELTEXEL FINER FINER2 SEMI BLEND5 BLENDBACK DIRECT BRIGHT EFFWIN EFFTARGET FINE5 EVY MASTER PACKED RGB16 UNBOUNDED AREAS 3DBEHIND 3DBACKDROP FOLDMIX DIRECT2 DIRECT3D 3DMARK 3DBLEND 3DFINE EMPTYBIN B3MARK B3MOVED B3SECOND B3CLEAR B3SHARE G9SEEN G9FLIP G9SPRITE G9MIX G9ENOUGH G9BLANK G9CELLS TILEBLANK G9PIECE SIGFILL SIGELPAL SIGTILE SIGPAL SIGGLOBAL SIGWIN SIG3D |
    xargs -P "${JOBS:-$(getconf _NPROCESSORS_ONLN)}" -n 1 bash "$0" --sabotage || fail "a sabotage was not caught (above)"
wait "$plain" || { tail -20 "$out/plain.log"; fail "the raster does not match the oracle"; }
cat "$out/plain.log"

# (3) settings wiring
grep -qE '^    int raster2d;' "$sw/include/switch_sys.h" || fail "raster2d is not in the struct"
awk '/int hd_3d_once_skin;/{h=1} h&&/^    int raster2d;/{ok=1} /^} KhdaysSwitchSettings;/{exit} END{exit !ok}' \
    "$sw/include/switch_sys.h" || fail "raster2d is not appended after hd_3d_once_skin in the struct"
python3 "$root/tools/tests/settings_order.py" "$root" || fail "the initializer is out of step with the struct"
grep -q 'strcasecmp(key, "raster2d") == 0' "$sw/profile_switch.c" || fail "raster2d is not parsed"
awk '/"hd_3d_once_skin = /{h=1;next} h&&/"raster2d = /{ok=1} END{exit !ok}' "$sw/profile_switch.c" \
    || fail "the ini template's raster2d line does not follow hd_3d_once_skin's"
awk '/settings: hd_3d_once_skin=/{h=1;next} h&&/settings: raster2d=/{ok=1} END{exit !ok}' "$sw/profile_switch.c" \
    || fail "the settings log line does not follow hd_3d_once_skin's"

# raster2d_blend3d (STEP 8): appended last, off by default, handed to the gate only with the 3D's words
awk '/int raster2d_skip_screens;/{h=1} h&&/^    int raster2d_blend3d;/{ok=1} /^} KhdaysSwitchSettings;/{exit} END{exit !ok}' \
    "$sw/include/switch_sys.h" || fail "raster2d_blend3d is not appended after raster2d_skip_screens"
[ "$(grep -c 'raster2d_blend3d' "$sw/profile_switch.c")" = 5 ] || fail "raster2d_blend3d is not wired in the settings' four places"
grep -q 'l3d_flags = l3d_ok ? KHR2D_3D_WORDS' "$sw/raster2d_deko3d.c" || fail "the blend over the 3D is not tied to the 3D's words"

# raster2d_gather (STEP 9): appended last, off by default, never with hd_2d_bilinear (its shader samples the other way)
awk '/int raster2d_blend3d;/{h=1} h&&/^    int raster2d_gather;/{ok=1} /^} KhdaysSwitchSettings;/{exit} END{exit !ok}' \
    "$sw/include/switch_sys.h" || fail "raster2d_gather is not appended after raster2d_blend3d"
[ "$(grep -c 'raster2d_gather' "$sw/profile_switch.c")" = 5 ] || fail "raster2d_gather is not wired in the settings' four places"
grep -q 'raster2d_gather && !khdays_switch_settings()->hd_2d_bilinear' "$sw/raster2d_deko3d.c" || fail "the gather is not kept off hd_2d_bilinear"
# raster2d_cells (PICDIRTY): appended after raster2d_gather, told only by a frame the raster drew, forgotten when another path draws
awk '/int raster2d_gather;/{h=1} h&&/^    int raster2d_cells;/{ok=1} /^} KhdaysSwitchSettings;/{exit} END{exit !ok}' \
    "$sw/include/switch_sys.h" || fail "raster2d_cells is not appended after raster2d_gather"
grep -q 'khdays_switch_settings()->raster2d_cells == 2' "$sw/compose2d_deko3d.c" || fail "raster2d_cells = ab never turns"
[ "$(grep -c 'cells_tell(' "$sw/compose2d_deko3d.c")" = 2 ] || fail "cells_tell has more than one call site"
grep -q '!told_cells\[e\]' "$sw/compose2d_deko3d.c" || fail "another path's frame leaves the cells' signatures"
# raster2d_keep: what the image holds is known only when this frame's raster was the last to write it
grep -q 'kept_was\[e\].ok = kept_now\[e\];' "$sw/compose2d_deko3d.c" || fail "another path's frame leaves cells to keep"
grep -q '(text || quads_made\[e\] == 0u)' "$sw/compose2d_deko3d.c" || fail "cells the quads are blended into are kept"
grep -q 'khdays_switch_settings()->raster2d_keep == 2' "$sw/compose2d_deko3d.c" || fail "raster2d_keep = ab never turns"
g="$sh/raster2d_gather.comp.glsl"
# no integer division by a variable: uam's leaves an IMAD nothing waits for (scripts/check-dksh-imad.py; the 21 Dec ghosts)
grep -vE '^ *(/?\*|//)' "$sh/raster2d.comp.glsl" "$g" | grep -qE '[^*] (/|%) scale\b' && fail "a shader of the raster divides integers by the scale"
grep -q 'raster2d.comp raster2d_gather.comp' "$root/port/switch/CMakeLists.txt" || fail "the gather's shader is not built"
[ "$(grep -c 'fixed_words\._m0\[' "$g")" = 1 ] && [ "$(grep -c 'hd\._m0\[' "$g")" = 1 ] ||
    fail "the gather reads the fixed block or hd outside area_word / hd_word"
for s in "$sh/raster2d.comp.glsl" "$g"; do # the records and lists too (24 Dec): one read, bounded, by the words the CPU wrote
    [ "$(grep -c 'lists\._m0\[' "$s")" = 1 ] && grep -q 'return lists._m0\[min(i, R.d.z - 1u)\];' "$s" || fail "$s reads the lists outside list_word"
done
grep -q 'page\[26\] = BIN_AT / 4u + bin_words;' "$sw/raster2d_deko3d.c" || fail "the lists' bound is not written"
[ "$(grep -c 'gather_dot(' "$g")" = 2 ] && [ "$(grep -c 'split_word(' "$g")" = 2 ] && [ "$(grep -c 'hd_tile_colour(' "$g")" = 2 ] &&
    [ "$(grep -c 'compose_two(' "$g")" = 2 ] || fail "a heavy function of the gather has more than one call site"

# (4) the GPU wiring
c="$sw/compose2d_deko3d.c"
f="$sh/raster2d.comp.glsl"
[ -f "$f" ] || fail "the compute shader is missing"
[ ! -e "$sh/raster2d.vert.glsl" ] && [ ! -e "$sh/raster2d.frag.glsl" ] || fail "the old vertex/fragment shaders are still there (one path only)"
r="$sw/raster2d_deko3d.c"
grep -E 'dkCmdBufDraw|BindRenderTargets|GraphicsMask|BindRasterizerState|BindVtxBuffer' "$r" | grep -v '^[[:space:]]*/\*\|^ \*' | grep -q . && fail "a graphics call in the raster's emitter (it is a compute pass)"
grep -q 'dkCmdBufDispatchCompute(cmdbuf, 256u / 8u, 192u / 8u, 1)' "$r" || fail "the pass is not a thread a DS dot"
grep -q 'dkCmdBufBindImages(cmdbuf, DkStage_Compute, 0, &target, 1)' "$r" || fail "the picture is not bound as the compute image"
grep -q 'khdays_r2d_build3d(' "$r" || fail "the draw does not go through the gate"
grep -q 'khdays_r2d_bin(' "$r" || fail "the records are not binned"
# uam drops the SSBO bounds check: the shader reads desc and hd only through desc_word / hd_word (a read past a
# buffer is a GPU page fault on the Switch -- the Moogle shop's)
[ "$(grep -c 'fixed_words\._m0\[' "$f")" = 1 ] && [ "$(grep -c 'hd\._m0\[' "$f")" = 1 ] ||
    fail "the shader reads the fixed block or hd outside area_word / hd_word"
# the fixed block is ONE binding, uint math only, and area_word is the only way in (20 Dec: five bindings of it lost an address's high half)
grep -qE 'binding = 0, std430\) readonly buffer fixed_block' "$f" || fail "binding 0 is not the whole fixed block"
grep -E 'bg_mem|obj_mem|bgext_mem|objext_mem|type_desc' "$f" | grep -v '^//' | grep -q . && fail "an area is still its own binding"
[ "$(grep -c 'binding = [0-9]*, std430' "$f")" = 3 ] || fail "the shader does not bind exactly three storage buffers"
grep -q 'min(i, size - 1u)' "$f" || fail "area_word does not clamp to the area's size"
grep -q 'khdays_r2d_areas(areas, block.size, page)' "$r" || fail "the draw does not write the areas' words through the checked function"
grep -q 'bufs\[0\] = block;' "$r" || fail "the whole block is not storage slot 0"
# the walk is front to back and stops at the first record that shows a texel
grep -q 'for (uint k = count; k > 0u; --k)' "$f" || fail "the shader does not walk its cell's list from the last record"
grep -q 'if (shade_record())' "$f" || fail "the shader does not stop at the first record that shows"
grep -q 'discard;' "$f" && fail "discard in the compute shader"
grep -q 'page\[21\] > areas->bytes\[KHR2D_AREA_DESC\] / 4u' "$r" || fail "the draw does not check the description's bound"
grep -q 'raster2d: %s, %u engine frames drawn, %u fell back' "$c" || fail "the 300-frame log line is missing"
grep -q 'khdays_raster2d_draw_engine' "$c" || fail "compose2d_deko3d.c does not call the raster"
grep -q 'r2_done\[e\]' "$c" || fail "the raster's engines are not marked done for the compose"
grep -q 'if (!(dispatch & (1u << e)))' "$c" || true
# the draw sits inside the engines the compose was going to run (reuse2d's skip stays): its loop starts with the dispatch bit
grep -B45 'khdays_raster2d_draw_engine(nx.device' "$c" | grep -q 'dispatch & (1u << e)' || fail "the raster is not gated by the dispatch bit (reuse2d's skip)"

# (4b) coexistence (STUDY step 1): the hook's compose-state refusal names this engine's bands and nothing else -- the quads,
# hd_2d_text and the slices are drawn after it / abandoned by the slice machine, so they must not be in the refusal; a
# sabotaged copy (the old, wider refusal) MUST fail the check
hook_ok() { # file: the `++r2d_state_fell` refusal's `if` line
    ln=$(grep -B3 '++r2d_state_fell;' "$1" | grep 'if (' | head -1)
    [ -n "$ln" ] || return 1
    echo "$ln" | grep -q 'band_used\[e\]' || return 1
    echo "$ln" | grep -qE 'text|quads_made|slice_flight|band_used\[[01]\]' && return 1
    return 0
}
hook_ok "$c" || fail "the hook's compose-state refusal is not bands-of-this-engine alone"
sed 's/if (band_used\[e\]) {$/if (text || band_used[0] || band_used[1] || quads_made[e] != 0u || slice_flight[e] != 0) {/' "$c" > "$out/sab_hook.c"
cmp -s "$c" "$out/sab_hook.c" && fail "the hook sabotage did not apply"
hook_ok "$out/sab_hook.c" && fail "the wide-refusal sabotage PASSED: the test does not catch it"
echo "raster2d_test.sh: sabotage HOOK caught"
# the quads' and the text's draws come after the raster's in the command buffer (they blend over / read its image)
ra=$(grep -n 'khdays_raster2d_draw_engine(nx.device' "$c" | head -1 | cut -d: -f1)
qa=$(grep -n 'the quads themselves' "$c" | head -1 | cut -d: -f1)
[ -n "$ra" ] && [ -n "$qa" ] && [ "$ra" -lt "$qa" ] || fail "the quads' draws are not recorded after the raster's"

# (5) the audits
python3 "$root/scripts/check-draw-state.py" "$root" || fail "check-draw-state.py FAILS"
python3 "$root/scripts/check-draw-state.py" --selftest > /dev/null || fail "check-draw-state.py selftest"
grep -q 'raster2d_deko3d.c' "$root/scripts/check-gl2d-bindings.py" || fail "check-gl2d-bindings.py does not name the raster's emitter"
grep -q 'raster2d.comp.glsl' "$root/scripts/check-gl2d-bindings.py" || fail "check-gl2d-bindings.py does not name the raster's shader"
python3 "$root/scripts/check-gl2d-bindings.py" || fail "check-gl2d-bindings.py FAILS"
echo "raster2d_test.sh: PASS"
