// The 3D raster3d.comp drew, finished as gpu3d.c does (port/shaders/compose.hlsl's finished3d:
// edge marking, then fog) and written out in the CPU rasterizer's own format for onescreen_switch.c:
// RGB 6 bits each in bits 0-5/8-13/16-21, alpha 0-31 in bits 24-28, one word per pixel, row by row.
// Written by hand for uam: every division here is by a power of two, so each is a shift (uam's
// own integer division is a float estimate, off by one at times: scripts/spirv-exact-idiv.py).
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0, r32ui) uniform readonly uimage2D color3d;
layout(binding = 1, r32ui) uniform readonly uimage2D attr3d;

layout(binding = 0, std430) writeonly buffer Finished
{
    uint words[];
} finished;

layout(binding = 0, std140) uniform Params
{
    uint width;
    uint height;
    uint disp3dcnt;
    uint swap_params;
    uint clear_color;
    uint clear_depth;
    uint fog_color;
    uint fog_offset;
    uvec4 edge_colors; // EDGE_COLOR, two entries per uint
    uvec4 fog_table[2]; // FOG_TABLE, four entries per uint
} params;

int expand5(int c)
{
    return c != 0 ? c * 2 + 1 : 0;
}

uint edge_color(uint index)
{
    const uint word = params.edge_colors[index >> 1];
    return (index & 1u) != 0u ? word >> 16 : word & 0xffffu;
}

uint fog_density(uint index)
{
    return (params.fog_table[index >> 4][(index >> 2) & 3u] >> ((index & 3u) * 8u)) & 0x7fu;
}

// v / 2^k, rounded toward zero as C's and HLSL's signed division is
int div_pow2(int v, uint k)
{
    return v >= 0 ? v >> k : -((-v) >> k);
}

void main()
{
    const int x = int(gl_GlobalInvocationID.x), y = int(gl_GlobalInvocationID.y);
    if (x >= int(params.width) || y >= int(params.height)) {
        return;
    }
    const uint c = imageLoad(color3d, ivec2(x, y)).x;
    const uint att = imageLoad(attr3d, ivec2(x, y)).x;
    int r = int(c & 63u), g = int((c >> 8) & 63u), b = int((c >> 16) & 63u), a = int((c >> 24) & 31u);
    const uint translucent = c >> 31;
    const uint depth = att & 0xffffffu, id = (att >> 24) & 63u, edge = (att >> 30) & 1u, fog = att >> 31;
    if ((params.disp3dcnt & 0x20u) != 0u && edge != 0u && translucent == 0u) {
        const uint cd = params.clear_depth & 0x7fffu;
        const uint clear_d = cd * 0x200u + ((cd + 1u) >> 15) * 0x1ffu;
        const uint clear_id = (params.clear_color >> 24) & 63u;
        const ivec2 around[4] = ivec2[4](ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1));
        for (int k = 0; k < 4; ++k) {
            const int nx = x + around[k].x, ny = y + around[k].y;
            uint nid, nd;
            if (nx < 0 || nx >= int(params.width) || ny < 0 || ny >= int(params.height)) {
                nid = clear_id;
                nd = clear_d;
            } else {
                const uint natt = imageLoad(attr3d, ivec2(nx, ny)).x;
                nid = (natt >> 24) & 63u;
                nd = natt & 0xffffffu;
            }
            if (nid != id && depth < nd) {
                const uint e = edge_color(id >> 3);
                r = expand5(int(e & 31u));
                g = expand5(int((e >> 5) & 31u));
                b = expand5(int((e >> 10) & 31u));
                break;
            }
        }
    }
    if ((params.disp3dcnt & 0x80u) != 0u && fog != 0u) {
        const uint wbuffer = (params.swap_params >> 1) & 1u;
        const uint offset = params.fog_offset & 0x7fffu;
        const uint shift = (params.disp3dcnt >> 8) & 15u;
        const uint step = 0x400u >> shift; // a power of two: 2^(10 - shift), or 0
        const uint step_log2 = 10u - min(shift, 10u);
        const int fr = expand5(int(params.fog_color & 31u)), fg = expand5(int((params.fog_color >> 5) & 31u)),
                  fb = expand5(int((params.fog_color >> 10) & 31u));
        const int fa = int((params.fog_color >> 16) & 31u);
        const uint d = wbuffer != 0u ? depth : depth >> 9; // the 15-bit scale of FOG_OFFSET
        int density;
        if (step == 0u || d <= offset + step) {
            density = int(fog_density(0u));
        } else if (d >= offset + step * 32u) {
            density = int(fog_density(31u));
        } else {
            const uint n = ((d - offset) >> step_log2) - 1u;
            const uint lo = offset + step * (n + 1u);
            const int d0 = int(fog_density(n)), d1 = int(fog_density(n + 1u));
            density = d0 + div_pow2((d1 - d0) * int(d - lo), step_log2);
        }
        if (density == 127) {
            density = 128;
        }
        // every sum below is >= 0 (density is 0..128): the division by 128 is a shift
        if ((params.disp3dcnt & 0x40u) == 0u) {
            r = (fr * density + r * (128 - density)) >> 7;
            g = (fg * density + g * (128 - density)) >> 7;
            b = (fb * density + b * (128 - density)) >> 7;
        }
        a = (fa * density + a * (128 - density)) >> 7;
    }
    finished.words[uint(y) * params.width + uint(x)] =
        uint(r) | (uint(g) << 8) | (uint(b) << 16) | (uint(a) << 24);
}
