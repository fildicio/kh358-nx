#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hd_rgb16 and the 3D's pictures (port/host/switch/hd_pack.h): the HD Shadow was invisible because its picture was packed
# to RGB565 and the shaders' texture-buffer decoder gives a packed texel's alpha in .y, which no caller reads.
# The decoders are taken from the generated shaders themselves and run here on a packed white texel.
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d); trap 'rm -r "$T"' EXIT
python3 - "$T" <<'P'
import re,glob,sys,os
wrong=[]
for p in sorted(glob.glob('port/switch/shaders/native3d*.frag.glsl')):
    m=re.search(r'^(uvec4|uint) nx_texel\(uint slot\)\n\{.*?^\}',open(p).read(),re.M|re.S)
    if m: wrong.append((os.path.basename(p),m.group(1),m.group(0)))
o=open(sys.argv[1]+'/decoders.inc','w')
for i,(n,k,b) in enumerate(wrong):
    b=re.sub(r'hd(_\d+)?\._m0\[(.*?)\]( >>|;)',r'texelFetch(0, int(\2)).x\3',b)
    o.write('namespace d%d {\n%s\nuint x(uint s) { return first(nx_texel(s)); }\n}\n'%(i,b))
o.write('struct { const char *name; uint (*x)(uint); } decoders[] = {%s};\n'%','.join('{"%s", d%d::x}'%(n,i) for i,(n,_,_) in enumerate(wrong)))
P
cat > "$T/t.cpp" <<'C'
#include <cstdint>
#include <cstdio>
extern "C" {
#include "port/host/switch/hd_pack.h"
}
typedef uint32_t uint;
struct uvec4 { uint x, y, z, w; uvec4(uint a, uint b, uint c, uint d) : x(a), y(b), z(c), w(d) {} };
static int hd_texels;
static uvec4 texelFetch(int, int) { return uvec4(0xffffffffu, 0, 0, 0); } // two packed white texels, or one RGBA8
static uint first(uint v) { return v; }
static uint first(const uvec4 &v) { return v.x; }
#include "decoders.inc"
#ifdef SABOTAGE
#define may_pack(i) (((i) & (KHDAYS_REPLACEMENT_INDEXED | KHDAYS_REPLACEMENT_BITMAP)) == 0u)
#else
#define may_pack khdays_hd_may_pack
#endif
int main()
{
    int bad = 0, n = 0, clear = 0;
    const uint model = KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_SMALLER; // model_load.cpp's
    for (const auto &d : decoders) {
        ++n;
        clear += (d.x(1u << 28) >> 24) == 0u; // packed white, drawn clear
        const uint slot = may_pack(model) ? 1u << 28 : 0u;
        if (d.x(slot) != 0xffffffffu) { std::printf("%s: a model's white texel read as %08x\n", d.name, d.x(slot)); ++bad; }
    }
    bad += n < 10 || !may_pack(0u) || may_pack(KHDAYS_REPLACEMENT_INDEXED) || may_pack(KHDAYS_REPLACEMENT_BITMAP);
    std::printf("%d decoders, %d of them give a packed texel no alpha; %d faults\n", n, clear, bad);
    return bad != 0;
}
C
c++ -std=c++17 -w -I. -I"$T" "$T/t.cpp" -o "$T/t"; "$T/t"
c++ -std=c++17 -w -DSABOTAGE -I. -I"$T" "$T/t.cpp" -o "$T/s"
if "$T/s" > /dev/null; then echo "FAIL: the old rule passed"; exit 1; fi
grep -q 'khdays_hd_may_pack(r->info)' port/host/switch/hd_deko3d.c || { echo "FAIL: hd_deko3d.c does not ask"; exit 1; }
echo "hd_pack: PASS"
