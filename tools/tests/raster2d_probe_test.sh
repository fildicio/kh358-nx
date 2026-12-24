#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# raster2d_probe's host tests (RASTER2DPROBE, docs/STUDY-2D-RASTER's steps 0 and 1):
#  (1) tools/tests/raster2d_probe_test.c: the census counters (khdays_raster2d_census) on synthetic
#      DS register states -- every counter fires for its own feature and nothing else -- and the
#      census's CPU cost under the 0.1 ms a frame budget that keeps it ungated (it runs every
#      engine frame whatever gpu2d_raster is set to).
#  (2) the settings wiring: raster2d_probe appended after fsr_mask in the struct, the initializer,
#      the parse (off|on), the ini template line and the settings log, in that same order.
#  (3) the census wiring in compose2d_deko3d.c: counted per engine beside the gate's own census
#      (not under any gpu2d_raster test), the `raster2d census:` line every 300 composes with the
#      measured cost.
#  (4) the probe's GPU wiring (STUDY section 5's checklist, all of it checked textually):
#      corners from vertex buffers (no gl_VertexID/gl_InstanceID -- the CB1 miscompile), cull
#      explicitly DkFace_None, no depth target with the zeroed depth state, explicit blend state
#      and colour write mask, GPU timestamps around the draw and the pair read a frame or more
#      later (never a CPU wait in the frame), the draw into a throwaway target after the frame's
#      fence signal, and the compose's descriptor sets + viewport resumed after it.
#  (5) the audits: check-gl2d-bindings.py (the new pair in its CONTRACT table) and
#      check-draw-state.py must PASS on the tree.
#  (6) sabotages in copies of the tree must FAIL check-draw-state.py: the probe's cull left at the
#      default (the pic_quads 15 Dec class of silent nothing), and the depth state left defaulted
#      (the LESS test drops every fragment).
#     tools/tests/raster2d_probe_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/raster2d_probe"
sw="$root/port/host/switch"
sh="$root/port/switch/shaders"
mkdir -p "$out"
cc -O2 -std=c11 -Wall -Wno-unused-parameter -I "$root/port/host/switch/include" \
    -o "$out/raster2d_probe_test" "$root/tools/tests/raster2d_probe_test.c" "$sw/raster2d.c" -lm \
    || { echo "raster2d_probe_test.sh: build failed"; exit 1; }
"$out/raster2d_probe_test" || exit 1

fail() { echo "raster2d_probe_test.sh: $1"; exit 1; }

# (2) the settings wiring: the field appended after fsr_mask and the four places in the same order
grep -qE '^    int raster2d_probe;' "$sw/include/switch_sys.h" || fail "raster2d_probe is not in the struct"
awk '/int fsr_mask;/{h=1} h&&/^    int raster2d_probe;/{ok=1} /^} KhdaysSwitchSettings;/{exit} END{exit !ok}' \
    "$sw/include/switch_sys.h" || fail "raster2d_probe is not appended after fsr_mask"
grep -qF '0,   /* raster2d_probe:' "$sw/profile_switch.c" || fail "raster2d_probe's initializer line is missing"
awk '/fsr_mask: the plain grow/{f=NR} /raster2d_probe: no probe/{r=NR} END{exit !(f && r && r > f)}' \
    "$sw/profile_switch.c" || fail "the initializer entry does not follow fsr_mask's"
grep -q 'strcasecmp(key, "raster2d_probe")' "$sw/profile_switch.c" || fail "raster2d_probe is not parsed"
awk '/strcasecmp\(key, "fsr_mask"\)/{f=NR} /strcasecmp\(key, "raster2d_probe"\)/{r=NR} END{exit !(f && r && r > f)}' \
    "$sw/profile_switch.c" || fail "the parse does not follow fsr_mask's"
grep -q '"raster2d_probe = off' "$sw/profile_switch.c" || fail "no ini template line"
awk '/fsr_mask = off/{f=NR} /raster2d_probe = off/{r=NR} END{exit !(f && r && r > f)}' \
    "$sw/profile_switch.c" || fail "the ini template line does not follow fsr_mask's"
grep -q 'settings: raster2d_probe=%s' "$sw/profile_switch.c" || fail "no settings log line"
awk '/settings: fsr_mask=%s/{f=NR} /settings: raster2d_probe=%s/{r=NR} END{exit !(f && r && r > f)}' \
    "$sw/profile_switch.c" || fail "the settings log line does not follow fsr_mask's"

# (3) the census wiring: per engine beside the gate's census, no gpu2d_raster test around it
grep -q 'khdays_raster2d_census((const uint32_t \*)built' "$sw/compose2d_deko3d.c" || fail "the census is not called on the built desc"
awk '/khdays_raster2d_census\(/{c=NR} /raster2d census:/{l=NR} END{exit !(c && l && l > c)}' \
    "$sw/compose2d_deko3d.c" || fail "the census line is not logged after the count"
grep -q 'census cost %.1f us a frame' "$sw/compose2d_deko3d.c" || fail "the census line does not report its cost"
grep -q 'KhdaysRaster2dCensus r2c\[2\]' "$sw/compose2d_deko3d.c" || fail "the census is not kept per engine"
# the call site's own neighbourhood must not gate on gpu2d_raster (the counts run regardless);
# comment lines don't count -- only code could put it under a test
grep -B4 'khdays_raster2d_census(' "$sw/compose2d_deko3d.c" | grep -v '^\s*[0-9]*-\?\s*\*' | grep -v -- '-\s*/\*' \
    | grep -q 'gpu2d_raster' && fail "the census call sits under a gpu2d_raster test"

# (4) the probe's GPU wiring
probe="$sw/raster2d_probe.c"
grep -q 'khdays_raster2d_probe_record' "$probe" || fail "no probe record function"
grep -q 'khdays_raster2d_probe_collect' "$probe" || fail "no probe collect function"
grep -q 'raster.cullMode = DkFace_None' "$probe" || fail "the probe does not set cull off explicitly"
grep -q 'memset(&depth, 0, sizeof(depth))' "$probe" || fail "the probe's depth state is not the zeroed one"
grep -q 'dkColorStateSetBlendEnable' "$probe" || fail "the probe's blend state is not explicit"
grep -q 'dkColorWriteStateSetMask' "$probe" || fail "the probe's colour write mask is not explicit"
grep -q 'DkVtxAttribType_Uint' "$probe" || fail "the instance records are not vertex-attributed"
! grep -hv '^\s*//' "$sh/raster2d_probe.vert.glsl" "$sh/raster2d_probe.frag.glsl" \
    | grep -q 'gl_VertexID\|gl_InstanceID' \
    || fail "the probe shaders use a builtin ID (the CB1 miscompile's trigger)"
grep -q 'DkCounter_Timestamp, r2p.marks_addr' "$probe" || fail "no begin timestamp around the draw"
grep -q 'DkCounter_Timestamp, r2p.marks_addr + 48u' "$probe" || fail "no end timestamp around the draw"
grep -q 'DkCounter_FragmentShaderInvocations, r2p.marks_addr + 16u' "$probe" && \
    grep -q 'DkCounter_FragmentShaderInvocations, r2p.marks_addr + 64u' "$probe" || \
    fail "the fragment-shader counter is not read before and after the draw (run79's unverifiable number)"
# every report lies inside MARK_BYTES (the heap layout check below covers the block)
mx=$(grep -oE 'r2p\.marks_addr \+ [0-9]+u' "$probe" | grep -oE '[0-9]+' | sort -n | tail -1)
mb=$(grep -oE '^#define MARK_BYTES [0-9]+u' "$probe" | grep -oE '[0-9]+' | head -1)
[ $((mx + 16)) -le "$mb" ] || fail "a counter report at +$mx runs past MARK_BYTES ($mb)"
grep -q 'r2p.marks\[1\] == 0u || r2p.marks\[3\] == 0u' "$probe" || fail "the collect does not wait for both stamps"
grep -q 'r2p.frames < 300u' "$probe" || fail "no 300-frame cadence"
grep -q 'dkCmdBufBindImageDescriptorSet(r2p.cmdbuf, desc_set' "$probe" || fail "the image descriptor set is not resumed"
grep -q 'dkCmdBufBindSamplerDescriptorSet(r2p.cmdbuf, smp_set' "$probe" || fail "the sampler descriptor set is not resumed"
grep -q 'dkCmdBufSetViewports(r2p.cmdbuf, 0, &viewport, 1)' "$probe" || fail "the viewport is not set (and resumed)"
grep -q 'dkCmdBufSetScissors(r2p.cmdbuf, 0, &scissor, 1)' "$probe" || fail "the scissor is not set (and resumed)"
grep -q 'dkCmdBufBarrier(r2p.cmdbuf, DkBarrier_Full' "$probe" || fail "no barrier bracketing the throwaway target"
# the draw AFTER the frame's fence signal (the frame never waits on the probe), the collect at the wait
awk '/dkQueueSignalFence\(nx\.queue, &nx\.fence, true\)/{f=NR} /khdays_raster2d_probe_record\(/{c=NR} END{exit !(f && c && c > f)}' \
    "$sw/compose2d_deko3d.c" || fail "the probe is not recorded after the frame's fence signal"
grep -B3 'khdays_raster2d_probe_collect();' "$sw/compose2d_deko3d.c" | grep -q 'raster2d_probe' \
    || fail "the collect is not gated on the setting at the wait"
awk '/dkFenceWait\(&nx\.fence/{w=NR} /khdays_raster2d_probe_collect\(/{c=NR} END{exit !(w && c && c > w)}' \
    "$sw/compose2d_deko3d.c" || fail "the stamps are not read after the fence (no hot-path wait)"
grep -q 'raster2d_probe = off   # on' "$sw/profile_switch.c" || fail "the ini line lost its help text"
# the shaders' own shape: the map decode in the vertex stage, the indexed-texel + palette in the fragment
grep -q 'raster2d_probe_vert_dksh' "$probe" || fail "the vertex module is not loaded"
grep -q 'raster2d_probe_frag_dksh' "$probe" || fail "the fragment module is not loaded"
grep -q 'raster2d_probe.vert raster2d_probe.frag' "$root/port/switch/CMakeLists.txt" || fail "no dksh rule for the probe pair"
grep -q '../host/switch/raster2d_probe.c' "$root/port/switch/CMakeLists.txt" || fail "raster2d_probe.c is not in the build"
grep -q 'tiles\._m0\[' "$sh/raster2d_probe.frag.glsl" || fail "the fragment does not do the indexed-texel lookup"
grep -q 'palette\._m0\[' "$sh/raster2d_probe.frag.glsl" || fail "the fragment does not do the palette lookup"
grep -q 'entry' "$sh/raster2d_probe.vert.glsl" || fail "the vertex does not decode the map entry"

# (5) the audits on the real tree
python3 "$root/scripts/check-gl2d-bindings.py" --only raster2d_probe.vert.glsl raster2d_probe.frag.glsl \
    | grep -q 'bindings-check: PASS' || fail "the bindings audit does not pass for the probe pair"
python3 "$root/scripts/check-gl2d-bindings.py" | grep -q 'bindings-check: PASS' || fail "the bindings audit broke overall"
python3 "$root/scripts/check-draw-state.py" | grep -q 'draw-state-check: PASS' || fail "the draw-state audit does not pass"

# (6) sabotages: copies of the tree with the probe's state fix removed must FAIL draw-state-check
sab="$out/sab"
rm -rf "$sab"; mkdir -p "$sab/port/host/switch"
cp "$root"/port/host/switch/*.c "$root"/port/host/switch/*.cpp "$sab/port/host/switch/" 2>/dev/null
sed -i.bak '/raster.cullMode = DkFace_None;/d' "$sab/port/host/switch/raster2d_probe.c"
if python3 "$root/scripts/check-draw-state.py" "$sab" >/dev/null 2>&1; then
    fail "SABOTAGE (the probe's cull left default) NOT caught"
fi
echo "raster2d_probe_test.sh: cull sabotage caught"
cp "$root/port/host/switch/raster2d_probe.c" "$sab/port/host/switch/"
sed -i.bak 's/memset(&depth, 0, sizeof(depth));/dkDepthStencilStateDefaults(\&depth);/' "$sab/port/host/switch/raster2d_probe.c"
if python3 "$root/scripts/check-draw-state.py" "$sab" >/dev/null 2>&1; then
    fail "SABOTAGE (the probe's depth left default) NOT caught"
fi
echo "raster2d_probe_test.sh: depth sabotage caught"
echo "raster2d_probe_test.sh: PASS"

# 15 Dec run77: the probe's heap layout -- every piece the CPU writes must lie inside the block it
# allocates (the offsets were shifted and the writes ran ~0.5 MB into the process heap: a crash in
# mallinfo). The layout macros are taken from raster2d_probe.c itself and checked on the host; a
# sabotaged copy (the old shifted records offset) must FAIL.
layout_check() {
    src="$1"
    grep -E '^#define (UNIFORMS|CORNERS|RT_W|RT_H|TILE_OUT|TILES_X|TILES_Y|INSTANCES|VERT_BYTES|SHEET_BYTES|PAL_BYTES|MARK_BYTES|OFF_[A-Z]+|HEAP_BYTES) ' "$src" > "$out/layout.h"
    cat > "$out/layout.c" <<'C'
#include <stdio.h>
#include "layout.h"
int main(void)
{
    struct { const char *name; unsigned at, bytes; } p[] = {
        {"uniforms", 0u, UNIFORMS}, {"corners", OFF_CORNERS, CORNERS * 2u * 4u},
        {"records", OFF_RECORDS, INSTANCES * 4u * 4u}, {"sheet", OFF_SHEET, SHEET_BYTES},
        {"pal", OFF_PAL, PAL_BYTES}, {"marks", OFF_MARKS, MARK_BYTES}};
    int bad = 0;
    for (unsigned i = 0; i < sizeof p / sizeof p[0]; ++i) {
        if (p[i].at + p[i].bytes > HEAP_BYTES) { printf("layout: %s ends past the block\n", p[i].name); bad = 1; }
        for (unsigned j = 0; j < i; ++j)
            if (p[i].at < p[j].at + p[j].bytes && p[j].at < p[i].at + p[i].bytes) {
                printf("layout: %s overlaps %s\n", p[i].name, p[j].name); bad = 1; }
    }
    return bad;
}
C
    cc -O0 -I "$out" -o "$out/layout" "$out/layout.c" && "$out/layout"
}
mkdir -p "$out"
if ! layout_check "$root/port/host/switch/raster2d_probe.c"; then
    echo "raster2d_probe_test.sh: the probe's heap layout FAILED (pieces past the block or overlapping)"
    exit 1
fi
sed 's/^#define OFF_RECORDS .*/#define OFF_RECORDS (UNIFORMS + VERT_BYTES)/' "$root/port/host/switch/raster2d_probe.c" > "$out/sab_layout.c"
if layout_check "$out/sab_layout.c" >/dev/null 2>&1; then
    echo "raster2d_probe_test.sh: the shifted-layout sabotage PASSED (the layout check must catch it)"
    exit 1
fi
echo "raster2d_probe_test.sh: heap layout PASS (every piece inside the block, the run77 sabotage caught)"
