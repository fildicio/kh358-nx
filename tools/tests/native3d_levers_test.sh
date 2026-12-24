#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# native3d_levers: the GPU wiring contract of hd_3d_once / cutout / slim / early / cache
# (scripts/check-native3d-levers.py), plus sabotages in a copy of the tree: each must make the check FAIL.
#     tools/tests/native3d_levers_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
check="$root/scripts/check-native3d-levers.py"
python3 "$check" "$root" || { echo "native3d_levers_test.sh: FAIL (clean tree)"; exit 1; }
work=$(mktemp -d) || exit 1
trap 'rm -rf "$work"' EXIT
for f in port/host/switch/native3d_once.h port/host/switch/native3d_deko3d.c port/host/switch/raster3d_deko3d.c port/host/switch/hd_deko3d.c \
         port/host/switch/native3d_sort.h port/switch/CMakeLists.txt; do
    mkdir -p "$work/base/$(dirname "$f")"; cp "$root/$f" "$work/base/$f"
done
mkdir -p "$work/base/port/switch"; cp -R "$root/port/switch/shaders" "$work/base/port/switch/shaders"
bad=0
# sabotage NAME FILE 'python re.sub pattern' 'replacement'
sabotage() {
    name=$1; file=$2; pat=$3; rep=$4
    rm -rf "$work/t"; cp -R "$work/base" "$work/t"
    python3 - "$work/t/$file" "$pat" "$rep" <<'PY'
import re, sys
p, pat, rep = sys.argv[1:4]
s = open(p).read()
n, c = re.subn(pat, rep, s, count=1, flags=re.S)
if c != 1:
    sys.exit("sabotage pattern not found: " + pat)
open(p, "w").write(n)
PY
    [ $? -eq 0 ] || { echo "native3d_levers_test.sh: sabotage $name could not be applied"; bad=1; return; }
    if python3 "$check" "$work/t" >/dev/null 2>&1; then
        echo "native3d_levers_test.sh: sabotage $name was NOT caught"; bad=1
    else
        echo "native3d_levers_test.sh: sabotage $name FAILS as required"
    fi
}
N=port/host/switch/native3d_deko3d.c
R=port/host/switch/raster3d_deko3d.c
S=port/switch/shaders
sabotage cull-default   $N 'raster\.cullMode = DkFace_None;' ''
sabotage depth-unbound  $N 'dkCmdBufClearDepthStencil\(cmd, true,' 'dkCmdBufClearDepthStencil_removed(cmd, true,'
sabotage blend-disabled $N 'for \(int i = 0; i <= 4; \+\+i\) \{(\s*)dkColorStateSetBlendEnable' 'for (int i = 0; i <= 4; ++i) {\1dkColorStateSetBlendEnable_removed'
sabotage early-no-fast  $N 'n3\.early = n3\.fast && ' 'n3.early = '
sabotage slim-no-texels $N 'n3\.slim = n3\.texels && ' 'n3.slim = '
sabotage vram-slot      $N 'DkStage_Fragment, 4, dkMakeTextureHandle\(frame->vram_texels' 'DkStage_Fragment, 6, dkMakeTextureHandle(frame->vram_texels'
sabotage vtx-ssbo-count $N 'DkStage_Vertex, 0, vertex, 5\)' 'DkStage_Vertex, 0, vertex, 4)'
sabotage once-skinned   $N 'if \(once_skin_now\) \{' 'if (1) {'
sabotage once-skin-gate $N 'part, textured,\s*p->replacement >= 0 && opaque_replacement\(p->replacement\)\)' '0, textured, 1)'
sabotage once-skin-frame $N 'once_skin_now = frame->once_skin != 0u;' 'once_skin_now = 1;'
sabotage once-skin-flip $R 'khdays_switch_ab_turn\(\) != 0 : setting != 0;\n\}\n\n/\* hd_3d_slim' '(cache_turn & 1u) != 0u : setting != 0;\n}\n\n/* hd_3d_slim'
sabotage once-skin-getter $R 'frame\.once_skin = once_skin_on\(\) \? 1u : 0u;' 'frame.once_skin = 0u;'
sabotage once-skin-list $N '\} else if \(khdays_switch_settings\(\)->hd_3d_once\) \{' '} else if (1) {'
sabotage cutout-bc3     $N 'khdays_alpha_kind_bc3\(r->rgba, w, h\)' 'khdays_alpha_kind_rgba(r->rgba, (size_t)w * h)'
sabotage descriptor-clash $R '#define VRAM_TEXELS 9' '#define VRAM_TEXELS 8'
sabotage early-vs-cache $R 'frame\.early = early_on\(\) \? 1u : 0u;' 'frame.early = 0u;'
sabotage shader-slot    $S/native3d_early_z.frag.glsl 'binding = 4\) uniform usamplerBuffer vram_texels' 'binding = 7) uniform usamplerBuffer vram_texels'
sabotage early-test     $S/native3d_hd_early.frag.glsl 'layout\(early_fragment_tests\) in;' ''
sabotage params-block   $S/native3d_ds_slim.frag.glsl 'uint fine;' 'uint fine2;'
sabotage key-bit        port/host/switch/native3d_sort.h '#define KEY_SECOND \(1 << 17\)' '#define KEY_SECOND (1 << 16)'
sabotage cmake-shader   port/switch/CMakeLists.txt 'native3d_hd_early\.frag ' ''
[ "$bad" -eq 0 ] || { echo "native3d_levers_test.sh: FAIL"; exit 1; }
echo "native3d_levers_test.sh: PASS (clean tree holds, every sabotage caught)"
