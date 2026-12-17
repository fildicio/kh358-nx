// RASTER2D's fragment stage: the tile's indexed texel through its palette (compose.h's kd_text / kd_sprite_texel
// without the HD and left-out branches, which the gate has refused), WIN0/WIN1 per fragment (kd_mask), transparent
// texels discarded. An element's piece (palette mode 3) reads its record and its image's texel instead
// (kd_element_texel on whole DS pixels, then the colour kd_element_layer_walk / kd_element_sprites give it). The colour is kd_fine(BGR555) with the split form's alpha byte 1/255 (a shown 2D pixel; the
// cleared image is 0: the 3D shows through). raster2d_draw.c's khdays_r2d_shade is this stage line for line --
// tools/tests/raster2d_test.sh proves THAT one against the oracle. Bindings 0-4 are the compose's own inputs[0..4]
// (the description with its palette, the layers' and the sprites' memories, their extended palettes).
#version 460

layout(binding = 0, std430) readonly buffer type_desc
{
    uint _m0[];
} desc;

layout(binding = 1, std430) readonly buffer bg_mem
{
    uint _m0[];
} bg_mem_1;

layout(binding = 2, std430) readonly buffer obj_mem
{
    uint _m0[];
} obj_mem_1;

layout(binding = 3, std430) readonly buffer bgext_mem
{
    uint _m0[];
} bgext_mem_1;

layout(binding = 4, std430) readonly buffer objext_mem
{
    uint _m0[];
} objext_mem_1;

layout(binding = 5, std430) readonly buffer hd_buf
{
    uint _m0[];
} hd;

layout(binding = 0, std140) uniform type_R2d
{
    uvec4 a;     /* bg mask, sprite memory mask, the palette's first word in the description, the windows' bits */
    uvec4 b;     /* WININ, WINOUT, WIN0X, WIN1X */
    uvec4 wy[3]; /* the windows' line bits: window 0's six words, then window 1's */
    uvec4 c;     /* x: the brightness effect (first targets, effect 2/3 << 8, EVY << 16, 8-bit arithmetic bit 24; 0 none);
                  * y, z: the description's and the HD buffer's words the reads stay under */
} R;

layout(location = 0) flat in uvec2 tile;
layout(location = 1) flat in ivec2 origin;
layout(location = 2) in vec2 loc;

layout(location = 0) out vec4 out_color;

uint fx; /* the effect word that applies to this fragment's layer under its window mask, else 0 */

uint win_x(uint win, int x)
{
    if ((win & 0x80000000u) != 0u) {
        return 0u;
    }
    const uint x1 = win & 0x1ffu;
    const uint x2 = (win >> 16) & 0x1ffu;
    if ((win & 0x40000000u) != 0u) {
        return (uint(x) >= x1 || uint(x) < x2) ? 1u : 0u;
    }
    return (uint(x) >= x1 && uint(x) < x2) ? 1u : 0u;
}

uint win_y(uint window, int row)
{
    const uint i = window * 6u + (uint(row) >> 5);
    return (R.wy[i >> 2][i & 3u] >> (uint(row) & 31u)) & 1u;
}

/* a word of the description or the HD buffer, 0 past its bound (R.c.y / R.c.z): uam drops the SSBO bounds check, so
 * a read past a buffer would be a GPU page fault -- these two are the only reads of desc and hd (raster2d_test.sh) */
uint desc_word(uint i)
{
    if (i < R.c.y) {
        return desc._m0[i];
    }
    return 0u;
}

uint hd_word(uint i)
{
    if (i < R.c.z) {
        return hd._m0[i];
    }
    return 0u;
}

/* the 32-bit word of the layers' or the sprites' memory: an if, never a ?: over two buffers (only the bound one may be read) */
uint mem_word(bool obj, uint a)
{
    if (obj) {
        return obj_mem_1._m0[a >> 2];
    }
    return bg_mem_1._m0[a >> 2];
}

/* kd_brighten / kd_darken on a channel of full value `top' */
uvec3 lift(uvec3 v, uint top)
{
    const uint evy = (fx >> 16) & 31u;
    if (((fx >> 8) & 3u) == 2u) {
        return v + (((uvec3(top) - v) * evy) >> 4u);
    }
    return v - ((v * evy) >> 4u);
}

/* the colour's 8-bit channels as the output: the alpha byte of a shown pixel, brightened with the effect's own
 * arithmetic (kd_compose: 5 bits then kd_fine, or 8 bits with KDF_FINE) */
vec4 shown(uvec3 c, bool wide)
{
    if (fx != 0u && !wide && (fx >> 24) == 0u) {
        c = lift(c, 31u);
    }
    if (!wide) {
        c = (c << 3u) | (c >> 2u);
    }
    if (fx != 0u && (fx >> 24) != 0u) {
        c = lift(c, 255u);
    }
    return vec4(vec3(c) / 255.0, 1.0 / 255.0);
}

/* BGR555 as kd_fine gives it, with the split form's alpha byte of a shown pixel */
vec4 shown555(uint col)
{
    return shown(uvec3(col & 31u, (col >> 5) & 31u, (col >> 10) & 31u), false);
}

uint pal16(uint i)
{
    return (desc_word(R.a.z + (i >> 1)) >> ((i & 1u) * 16u)) & 0x7fffu;
}

/* an element's texel at `slot': the compose's nx_texel (gen-switch-compute.py's word form) -- format 0 the word itself,
 * hd_rgb16's format 1 two RGB565 halves a word, opaque; the gate refuses any other format */
uint hd_texel(uint slot)
{
    if ((slot >> 28) == 0u) {
        return hd_word(slot);
    }
    const uint h = (hd_word((slot & 268435455u) >> 1) >> ((slot & 1u) << 4)) & 65535u;
    const uint r = (h >> 11u) & 31u;
    const uint g = (h >> 5u) & 63u;
    const uint b = h & 31u;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 4278190080u;
}

/* an element's piece: the record's box clips it, the image's texel is k texels a DS pixel in (a BLOCKY image's block) */
void element_piece(uint flags)
{
    const uint k = flags >> 24;
    const uint rec = R.a.z + 256u + ((flags >> 9) & 0xfffu) * 8u;
    const ivec2 rel = ivec2(int(tile.x & 0xffffu), int(tile.x >> 16)) + clamp(ivec2(floor(loc)), ivec2(0), ivec2(7));
    const ivec2 box = ivec2(int(uintBitsToFloat(desc_word(rec + 3u))), int(uintBitsToFloat(desc_word(rec + 4u))));
    if (rel.x >= box.x || rel.y >= box.y) {
        discard;
    }
    const uint slot = desc_word(rec);
    const uint t = hd_texel(hd_word(desc_word(rec + 5u) * 4u) + uint(rel.y) * k * desc_word(rec + 6u) + uint(rel.x) * k);
    const bool sprites = (flags & 8u) != 0u;
    if ((slot & 8u) != 0u) {
        if ((t >> 24) < 128u) {
            discard;
        }
        out_color = shown(uvec3(t & 255u, (t >> 8) & 255u, (t >> 16) & 255u), true);
        return;
    }
    if ((t & 0x100u) == 0u) {
        discard;
    }
    const uint ext = (flags >> 21) & 7u;
    if (!sprites && (t & 0x200u) != 0u && ext != 0u) {
        const uint a = ((ext - 1u) * 0x2000u + ((t >> 12) & 15u) * 512u + (t & 255u) * 2u) & 0x7ffeu;
        out_color = shown555((bgext_mem_1._m0[a >> 2] >> ((a & 2u) * 8u)) & 0x7fffu);
        return;
    }
    out_color = shown555(pal16((sprites ? 256u : 0u) + (t & 255u)));
}

void main()
{
    const uint flags = tile.y;
    const ivec2 t = clamp(ivec2(floor(loc)), ivec2(0), ivec2(7)); /* the DS dot's texel in the tile */
    const ivec2 dot = origin + t;                                 /* the DS dot it lands on */
    const uint windows = R.a.w;
    uint mask = 0x3fu;
    if (windows != 0u) {
        mask = R.b.y & 0x3fu;
        if ((windows & 2u) != 0u && win_y(1u, dot.y) != 0u && win_x(R.b.w, dot.x) != 0u) {
            mask = (R.b.x >> 8) & 0x3fu;
        }
        if ((windows & 1u) != 0u && win_y(0u, dot.y) != 0u && win_x(R.b.z, dot.x) != 0u) {
            mask = R.b.x & 0x3fu;
        }
        if (((mask >> ((flags >> 6) & 7u)) & 1u) == 0u) {
            discard;
        }
    }
    fx = (((R.c.x >> 8) & 3u) != 0u && ((mask >> 5) & 1u) != 0u && ((R.c.x >> ((flags >> 6) & 7u)) & 1u) != 0u) ? R.c.x : 0u;
    if (((flags >> 4) & 3u) == 3u) {
        element_piece(flags);
        return;
    }
    const uint px = (flags & 2u) != 0u ? 7u - uint(t.x) : uint(t.x);
    const uint py = (flags & 4u) != 0u ? 7u - uint(t.y) : uint(t.y);
    const bool obj = (flags & 8u) != 0u;
    uint index;
    if ((flags & 1u) != 0u) {
        const uint a = (tile.x + py * 8u + px) & (obj ? R.a.y : R.a.x);
        index = (mem_word(obj, a) >> ((a & 3u) * 8u)) & 255u;
    } else {
        const uint a = (tile.x + py * 4u + (px >> 1)) & (obj ? R.a.y : R.a.x);
        const uint pair = (mem_word(obj, a) >> ((a & 3u) * 8u)) & 255u;
        index = (px & 1u) != 0u ? pair >> 4 : pair & 15u;
    }
    if (index == 0u) {
        discard;
    }
    const uint pm = (flags >> 4) & 3u;
    const uint param = flags >> 9;
    uint col;
    if (pm == 1u) {
        const uint a = (param + index * 2u) & 0x7ffeu;
        col = (bgext_mem_1._m0[a >> 2] >> ((a & 2u) * 8u)) & 0xffffu;
    } else if (pm == 2u) {
        const uint a = (param + index * 2u) & 0x1ffeu;
        col = (objext_mem_1._m0[a >> 2] >> ((a & 2u) * 8u)) & 0xffffu;
    } else {
        const uint i = param + index;
        col = (desc_word(R.a.z + (i >> 1)) >> ((i & 1u) * 16u)) & 0xffffu;
    }
    col &= 0x7fffu;
    out_color = shown555(col);
}
