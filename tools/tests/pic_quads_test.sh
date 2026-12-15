#!/bin/sh
# pic_quads' host test (tools/tests/pic_quads_test.c): the quad path's CPU model must PASS against
# port/gfx/onescreen.h's walk, and the -DPIC_QUADS_SABOTAGE build (picquads.h's records forwards
# instead of backwards, picquads_math.glsl's colour keys ignored) must be caught by it -- FAIL, exit 1.
# The GPU draw state contract (scripts/check-quad-state.py, 15 Dec's blank-quads bug) runs here too:
# the pic_quads draw block's cull/depth/blend/write state, and a sabotage copy with those state
# lines deleted must FAIL it -- reintroducing the bug is caught before any hardware run.
# Expects nothing of the environment but cc and python3.
#     tools/tests/pic_quads_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/pic_quads"
mkdir -p "$out"
cc -O2 -std=c11 -I "$root/port" -I "$root/port/host/switch" -o "$out/test" "$root/tools/tests/pic_quads_test.c" -lm || exit 1
cc -O2 -std=c11 -DPIC_QUADS_SABOTAGE -I "$root/port" -I "$root/port/host/switch" -o "$out/sab" \
    "$root/tools/tests/pic_quads_test.c" -lm || exit 1
if ! "$out/test"; then
    echo "pic_quads_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "pic_quads_test.sh: the sabotage build PASSED (the test must catch it)"
    exit 1
fi
if ! python3 "$root/scripts/check-quad-state.py"; then
    echo "pic_quads_test.sh: the GPU draw state check FAILED (it must PASS)"
    exit 1
fi
sed 's/raster\.cullMode = DkFace_None;//; s/memset(&depth, 0, sizeof(depth));/dkDepthStencilStateDefaults(\&depth);/; s/dkColorStateSetBlendEnable(&color, 0, true);//' \
    "$root/port/host/switch/onescreen_deko3d.c" > "$out/sab_state.c"
if python3 "$root/scripts/check-quad-state.py" "$out/sab_state.c" >/dev/null 2>&1; then
    echo "pic_quads_test.sh: the state sabotage PASSED (the check must catch it)"
    exit 1
fi
echo "pic_quads_test.sh: PASS (plain passes, sabotage caught, GPU draw state contract holds)"
