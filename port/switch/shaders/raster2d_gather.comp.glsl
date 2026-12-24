// RASTER2D's second compute pass, STEP 9 (raster2d_gather; raster2d_deko3d.c, raster2d_draw.h): the frames raster2d.comp.glsl's
// front-to-back walk cannot make -- a replaced (HD) tile of a layer or a sprite, direct images in a layer's slot over the 3D, in two
// layers' slots, or under a blend. Same bindings, same page, same records and cell lists. A thread a DS dot, a walk of its cell's list
// per output place: each layer's colour and the topmost sprite are gathered (compose.h's kd_layer, kd_element_layer_walk, kd_sprites,
// kd_element_sprites), then kd_pixel's own end runs on them (kd_through, kd_split with and without what lets the pixel under it show,
// kd_mix_split). raster2d_draw.c's khdays_r2d_gather is this file line for line: raster2d_test.sh proves THAT one against the oracle,
// raster2d_metal_test.sh runs THIS one against it. One call site for every heavy function, no array a loop indexes.
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

/* the compose's whole `fixed' block as ONE storage buffer, its areas through area_word (raster2d.comp.glsl) */
layout(binding = 0, std430) readonly buffer fixed_block
{
    uint _m0[];
} fixed_words;

layout(binding = 1, std430) readonly buffer hd_buf
{
    uint _m0[];
} hd;

layout(binding = 2, std430) readonly buffer inst_buf
{
    uint _m0[];
} lists;

layout(binding = 0, rgba8) uniform writeonly image2D out_image;

layout(binding = 0, std140) uniform type_R2d
{
    uvec4 a;     /* bg mask, sprite memory mask, the palette's first word in the description, the windows' bits */
    uvec4 b;     /* WININ, WINOUT, WIN0X, WIN1X */
    uvec4 wy[3]; /* the windows' line bits: window 0's six words, then window 1's */
    uvec4 c;     /* x: the brightness effect (first targets, effect 2/3 << 8, EVY << 16, 8-bit arithmetic bit 24; 0 none; bit 25: a blend frame,
                  * blend_tail runs for the first thing that shows -- bit 24 then says KDF_FINE too);
                  * y, z: the description's and the HD buffer's words the reads stay under; w: the BLEND word (the 3D's marker, blend_tail) */
    uvec4 d;     /* x: the picture's scale (1..4), y: the word where the cell lists start in the records' buffer, z: that buffer's words */
    uvec4 e[3];  /* the areas in the block: [k] the word offset, [6 + k] the word size, k = description, layers, sprites,
                  * layers' ext. palettes, sprites' ext. palettes, the 3D layer's words (raster2d_draw.h's KhR2dAreas) */
} R;

uint place_x, place_y; /* the output place inside the DS dot being walked (0 .. scale - 1) */
bool place_dep;  /* a record read by its place was reached inside its box: the dot's places can differ */

/* what the walk gathers: bits 0-23 the colour (8 bits a channel), 24-30 how much shows through it (0-127), 31 shown */
uint g_c0, g_c1, g_c2, g_c3, g_sprite, g_sprite_prio;
bool g_sprite_semi, g_is3d, g_fine;
uint g_mask, g_a3, g_blendw, g_coef;
/* the record last read: its colour as above (0: nothing here), or its direct texel in a layer's slot */
uint rec_c, rec_t;
/* the two things in front (0-3 the layers, 4 the sprite, 5 the backdrop) */
uint top0, top1;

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

/* word i of the records and lists, the last word of them when i is past them: the only read of that buffer. uam drops the SSBO bounds
 * check, and a read past a buffer is a page fault: this was the one buffer whose index had no bound (24 Dec) */
uint list_word(uint i)
{
    return lists._m0[min(i, R.d.z - 1u)];
}

/* word i of area k, the last word of it when i is past it (0 for an empty area): the only read of the block */
uint area_word(uint k, uint i)
{
    const uint size = R.e[(k + 6u) >> 2][(k + 6u) & 3u];
    if (size == 0u) {
        return 0u;
    }
    return fixed_words._m0[R.e[k >> 2][k & 3u] + min(i, size - 1u)];
}

/* a word of the description or the HD buffer, 0 past its bound (R.c.y / R.c.z): uam drops the SSBO bounds check, so
 * a read past a buffer would be a GPU page fault -- these two are the only reads of desc and hd (raster2d_test.sh) */
uint desc_word(uint i)
{
    if (i < R.c.y) {
        return area_word(0u, i);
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
        return area_word(2u, a >> 2);
    }
    return area_word(1u, a >> 2);
}

uint lift1(uint v, uint top, uint evy, bool up)
{
    return up ? v + (((top - v) * evy) >> 4u) : v - ((v * evy) >> 4u);
}

uvec3 liftv(uvec3 v, uint top, uint evy, bool up)
{
    const uint bits = top == 31u ? 5u : 8u;
    const uint acc = lift1(v.x, top, evy, up) | (lift1(v.y, top, evy, up) << bits) | (lift1(v.z, top, evy, up) << (2u * bits));
    return uvec3(acc & top, (acc >> bits) & top, (acc >> (2u * bits)) & top);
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

uint word_of(uvec3 c)
{
    return c.x | (c.y << 8u) | (c.z << 16u);
}

uvec3 rgb_of(uint c)
{
    return uvec3(c & 255u, (c >> 8u) & 255u, (c >> 16u) & 255u);
}

/* kd_fine */
uint expand555(uint col)
{
    const uvec3 c = uvec3(col & 31u, (col >> 5u) & 31u, (col >> 10u) & 31u);
    return word_of((c << 3u) | (c >> 2u));
}

/* v / 255 for v < 65535 without a division: khdays_r2d_div255 */
uint div255(uint v)
{
    return (v + 1u + (v >> 8u)) >> 8u;
}

float cubic(float d)
{
    const float x = abs(d);
    return x < 1.0 ? (1.5 * x - 2.5) * x * x + 1.0 : (x < 2.0 ? ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0 : 0.0);
}

/* the tile's column and row in its sheet: tile / columns made exact (uam's integer division is an estimate) */
uvec2 sheet_place(uint tile, uint columns)
{
    int q = int(float(tile) / float(columns));
    int r = int(tile) - q * int(columns);
    if (r < 0) {
        --q;
        r += int(columns);
    } else if (r >= int(columns)) {
        ++q;
        r -= int(columns);
    }
    return uvec2(uint(r), uint(q));
}

/* kd_hd_colour (hd_2d_bilinear off): the sheet's colour under the output pixel at (u, v) of the tile */
uint hd_tile_colour(uint id, uvec2 cell, float u, float v, float reach, uint scale, uint info)
{
    uint first = hd_word(id * 4u), width = hd_word(id * 4u + 1u), height = hd_word(id * 4u + 2u), side = 8u * scale;
    float texels = reach * float(scale);
    if ((info & 8u) != 0u) { /* the next smaller copy while its texels still come from one tile each */
        for (uint guard = 0u; guard < 8u && texels >= 2.0 && (side & 1u) == 0u; ++guard) {
            first += width * height;
            width = width > 1u ? width >> 1u : 1u;
            height = height > 1u ? height >> 1u : 1u;
            side >>= 1u;
            texels *= 0.5;
        }
    }
    const float k = float(side) / 8.0;
    const uint ox = cell.x * side, oy = cell.y * side;
    const int last = int(side) - 1;
    const bool sharp = texels < 1.0 && scale == 1u, smooth_ = texels < 1.0 && !sharp;
    const float fx = u * k - 0.5, fy = v * k - 0.5;
    const float x0 = max((u - 0.5 * reach) * k, 0.0), x1 = min((u + 0.5 * reach) * k, float(side));
    const float y0 = max((v - 0.5 * reach) * k, 0.0), y1 = min((v + 0.5 * reach) * k, float(side));
    int bx, by, ex, ey; /* the texels read: [bx, ex) x [by, ey) */
    if (sharp) {
        bx = clamp(int(u), 0, 7);
        by = clamp(int(v), 0, 7);
        ex = bx + 1;
        ey = by + 1;
    } else if (smooth_) {
        bx = int(floor(fx)) - 1;
        by = int(floor(fy)) - 1;
        ex = bx + 4;
        ey = by + 4;
    } else {
        bx = int(x0);
        by = int(y0);
        ex = int(ceil(x1));
        ey = int(ceil(y1));
    }
    float r = 0.0, g = 0.0, b = 0.0, a = 0.0, area = 0.0;
    int px = bx, py = by;
    uint t = 0u;
    for (uint guard = 0u; guard < 1024u && py < ey && px < ex; ++guard) {
        float w = 1.0;
        uint tx = uint(px), ty = uint(py);
        if (smooth_) {
            w = cubic(fy - float(py)) * cubic(fx - float(px));
            tx = uint(clamp(px, 0, last));
            ty = uint(clamp(py, 0, last));
        } else if (!sharp) {
            w = (min(float(py + 1), y1) - max(float(py), y0)) * (min(float(px + 1), x1) - max(float(px), x0));
        }
        t = 0u;
        if (ox + tx < width && oy + ty < height) { /* past the picture: clear */
            t = hd_texel(first + (oy + ty) * width + ox + tx);
        }
        area += w;
        const float ta = w * float(t >> 24u);
        r += ta * float(t & 255u);
        g += ta * float((t >> 8u) & 255u);
        b += ta * float((t >> 16u) & 255u);
        a += ta;
        ++px;
        if (px >= ex) {
            px = bx;
            ++py;
        }
    }
    if (sharp) {
        const uint s = uint((1.0 - float(t >> 24u) / 255.0) * 127.0 + 0.5);
        return s >= 127u ? 0u : 0x80000000u | (s << 24u) | (t & 0xffffffu);
    }
    if (a <= 0.0 || area <= 0.0) {
        return 0u;
    }
    const uint seen = uint((1.0 - min(a / (area * 255.0), 1.0)) * 127.0 + 0.5);
    if (seen >= 127u) {
        return 0u;
    }
    return 0x80000000u | (seen << 24u) | uint(clamp(r / a, 0.0, 255.0) + 0.5) | (uint(clamp(g / a, 0.0, 255.0) + 0.5) << 8u) |
           (uint(clamp(b / a, 0.0, 255.0) + 0.5) << 16u);
}

/* an index (not 0) of a tile through its palette (flags bits 4-5 the mode, 9-23 the parameter) */
uint palette_colour(uint flags, uint index)
{
    const uint pm = (flags >> 4u) & 3u, param = (flags >> 9u) & 0x7fffu;
    uint col;
    if (pm == 1u) {
        const uint a = (param + index * 2u) & 0x7ffeu;
        col = area_word(3u, a >> 2u) >> ((a & 2u) * 8u);
    } else if (pm == 2u) {
        const uint a = (param + index * 2u) & 0x1ffeu;
        col = area_word(4u, a >> 2u) >> ((a & 2u) * 8u);
    } else {
        col = pal16(param + index);
    }
    return 0x80000000u | expand555(col & 0x7fffu);
}

/* a tile's colour at the dot's texel `t' */
uint tile_colour(uint at, uint flags, ivec2 t)
{
    const bool obj = (flags & 8u) != 0u, wide = (flags & 1u) != 0u;
    const uint mask = obj ? R.a.y : R.a.x;
    const uint px = (flags & 2u) != 0u ? 7u - uint(t.x) : uint(t.x);
    const uint py = (flags & 4u) != 0u ? 7u - uint(t.y) : uint(t.y);
    uint index;
    if ((at & 0x80000000u) != 0u) { /* a replaced tile: the map past the memory's pages names its sheet (kd_hd) */
        const uint entry = mem_word(obj, mask + 1u + ((at & mask) >> 5u) * 4u);
        const uint id = (entry >> 20u) - 1u, info = hd_word(id * 4u + 3u), scale = (info >> 8u) & 255u, columns = info >> 16u;
        const float sc = float(R.d.x);
        const float sx = (float(place_x) + 0.5) / sc, sy = (float(place_y) + 0.5) / sc;
        const float u = float(px) + ((flags & 2u) != 0u ? 1.0 - sx : sx), v = float(py) + ((flags & 4u) != 0u ? 1.0 - sy : sy);
        place_dep = true;
        if ((info & 4u) != 0u || columns == 0u || scale == 0u) {
            return 0u;
        }
        const uvec2 cell = sheet_place(entry & 0xfffffu, columns);
        if ((info & 1u) == 0u) {
            return hd_tile_colour(id, cell, u, v, 1.0 / sc, scale, info);
        }
        const uint side = 8u * scale, width = hd_word(id * 4u + 1u);
        const uint x = min(uint(u * float(scale)), side - 1u) + cell.x * side;
        const uint y = min(uint(v * float(scale)), side - 1u) + cell.y * side;
        if (x >= width || y >= hd_word(id * 4u + 2u)) {
            return 0u;
        }
        index = hd_texel(hd_word(id * 4u) + y * width + x) & 255u;
        if (index == 0u) {
            return 0u;
        }
        if (!wide) {
            index &= 15u;
            if (index == 0u && obj) { /* a sprite cuts the index before it looks, a layer after */
                return 0u;
            }
        }
        return palette_colour(flags, index);
    }
    if (wide) {
        const uint a = (at + py * 8u + px) & mask;
        index = (mem_word(obj, a) >> ((a & 3u) * 8u)) & 255u;
    } else {
        const uint a = (at + py * 4u + (px >> 1u)) & mask;
        const uint pair = (mem_word(obj, a) >> ((a & 3u) * 8u)) & 255u;
        index = (px & 1u) != 0u ? pair >> 4u : pair & 15u;
    }
    return index == 0u ? 0u : palette_colour(flags, index);
}

/* an element's piece (raster2d.comp.glsl's element_piece): rec_c its colour, or rec_t its direct texel in a layer's slot */
void element_colour(uint at, uint flags, ivec2 dot, ivec2 loc)
{
    const uint k = flags >> 24u;
    const uint rec = R.a.z + 256u + ((flags >> 9u) & 0xfffu) * 8u;
    const ivec2 rel = ivec2(int(at & 0xffffu), int(at >> 16u)) + loc;
    const float ew = uintBitsToFloat(desc_word(rec + 3u)), eh = uintBitsToFloat(desc_word(rec + 4u));
    if (rel.x >= int(ew) || rel.y >= int(eh)) {
        return;
    }
    const uint slot = desc_word(rec), iw = desc_word(rec + 6u);
    uint i;
    if (k == 0u) { /* kd_element_texel's own nearest read at the output place */
        const uint ih = desc_word(rec + 7u);
        const float ex = uintBitsToFloat(desc_word(rec + 1u)), ey = uintBitsToFloat(desc_word(rec + 2u)), sc = float(R.d.x);
        const float pfx = float(dot.x) + (float(place_x) + 0.5) / sc, pfy = float(dot.y) + (float(place_y) + 0.5) / sc;
        place_dep = true;
        if (pfx < ex || pfy < ey || pfx >= ex + ew || pfy >= ey + eh || iw == 0u || ih == 0u) {
            return;
        }
        const uint u = uint((pfx - ex) * float(iw) / ew), v = uint((pfy - ey) * float(ih) / eh);
        i = min(v, ih - 1u) * iw + min(u, iw - 1u);
    } else {
        i = uint(rel.y) * k * iw + uint(rel.x) * k;
    }
    const uint t = hd_texel(hd_word(desc_word(rec + 5u) * 4u) + i);
    const bool sprites = (flags & 8u) != 0u;
    if ((slot & 8u) != 0u) {
        if (!sprites) {
            rec_t = (t >> 24u) != 0u ? t : 0u;
        } else if ((t >> 24u) >= 128u) {
            rec_c = 0x80000000u | (t & 0xffffffu);
        }
        return;
    }
    if ((t & 0x100u) == 0u) {
        return;
    }
    const uint ext = (flags >> 21u) & 7u;
    uint col;
    if (!sprites && (t & 0x200u) != 0u && ext != 0u) {
        const uint a = ((ext - 1u) * 0x2000u + ((t >> 12u) & 15u) * 512u + (t & 255u) * 2u) & 0x7ffeu;
        col = (area_word(3u, a >> 2u) >> ((a & 2u) * 8u)) & 0x7fffu;
    } else {
        col = pal16((sprites ? 256u : 0u) + (t & 255u));
    }
    rec_c = 0x80000000u | expand555(col);
}

uint colour_of(uint b)
{
    if (b == 0u) {
        return g_c0;
    }
    if (b == 1u) {
        return g_c1;
    }
    if (b == 2u) {
        return g_c2;
    }
    if (b == 3u) {
        return g_c3;
    }
    return g_sprite;
}

void set_colour(uint b, uint c)
{
    if (b == 0u) {
        g_c0 = c;
    } else if (b == 1u) {
        g_c1 = c;
    } else if (b == 2u) {
        g_c2 = c;
    } else {
        g_c3 = c;
    }
}

/* kd_top's pick, `skip' (5 none) taken out: a priority's sprite, then its layers */
void top_two(uint skip)
{
    uint found = 0u, p = 0u, n = 0u;
    top0 = 5u;
    top1 = 5u;
    for (uint i = 0u; i < 20u && found < 2u; ++i) {
        const uint b = n == 0u ? 4u : n - 1u;
        const uint prio = b == 4u ? g_sprite_prio : (desc_word(16u + b * 12u) >> 8u) & 3u;
        if (b != skip && prio == p && (colour_of(b) & 0x80000000u) != 0u && ((g_mask >> b) & 1u) != 0u) {
            if (found == 0u) {
                top0 = b;
            } else {
                top1 = b;
            }
            ++found;
        }
        ++n;
        if (n == 5u) {
            n = 0u;
            ++p;
        }
    }
}

/* kd_blend8, or on 5 bits kd_blend then kd_fine */
uvec3 blend_mix(uvec3 a, uvec3 b, uint eva, uint evb)
{
    if (g_fine) {
        return min((a * eva + b * evb) >> 4u, uvec3(255u));
    }
    const uvec3 v = min(((a >> 3u) * eva + (b >> 3u) * evb) >> 4u, uvec3(31u));
    return (v << 3u) | (v >> 2u);
}

uint thing_colour(uint l, uint x3d)
{
    if (l == 5u) {
        return expand555(desc_word(2u) & 0x7fffu);
    }
    if (l == 0u && g_is3d) {
        return x3d;
    }
    return colour_of(l) & 0xffffffu;
}

/* kd_compose on the two things picked, the 3D's colour `x3d' */
uvec3 compose_two(uint x3d)
{
    const uvec3 a = rgb_of(thing_colour(top0, x3d)), b = rgb_of(thing_colour(top1, x3d));
    const uint effect = (g_blendw >> 16u) & 3u, evy = (g_coef >> 16u) & 31u;
    const bool second = ((g_blendw >> (8u + top1)) & 1u) != 0u, first = ((g_blendw >> top0) & 1u) != 0u;
    uint eva = 0u, evb = 0u;
    bool mixes = false;
    if (g_is3d && top0 == 0u && second && (g_a3 < 31u || (effect == 1u && (g_blendw & 1u) != 0u))) {
        if (g_a3 >= 31u) {
            return a;
        }
        mixes = true;
        eva = g_a3 / 2u;
        evb = 16u - g_a3 / 2u;
    } else if ((g_mask & 32u) != 0u) {
        if (second && ((top0 == 4u && g_sprite_semi) || (first && effect == 1u))) {
            mixes = true;
            eva = g_coef & 31u;
            evb = (g_coef >> 8u) & 31u;
        } else if (first && effect >= 2u) {
            const uint top = g_fine ? 255u : 31u;
            const uvec3 v = liftv(g_fine ? a : a >> 3u, top, evy, effect == 2u);
            return g_fine ? v : (v << 3u) | (v >> 2u);
        }
    }
    if (mixes) {
        return blend_mix(a, b, eva, evb);
    }
    if (!g_fine) {
        const uvec3 v = a >> 3u;
        return (v << 3u) | (v >> 2u);
    }
    return a;
}

/* kd_split: the word with the 3D's colour left out, `skip' taken out of the dot */
uint split_word(uint skip)
{
    top_two(skip);
    if (g_is3d && top0 == 0u && top1 == 5u && g_a3 < 31u && ((g_blendw >> 13u) & 1u) != 0u) {
        const uint eva = g_a3 / 2u;
        const uvec3 bd = rgb_of(expand555(desc_word(2u) & 0x7fffu));
        return word_of((bd * (16u - eva)) >> 4u) | ((1u + ((eva * 254u + 8u) >> 4u)) << 24u);
    }
    if (top0 == 5u || (g_is3d && top0 == 0u && (g_a3 >= 31u || top1 == 5u))) {
        return 0u;
    }
    if (g_is3d && top1 == 0u && (g_mask & 32u) != 0u && ((g_blendw >> 8u) & 1u) != 0u) {
        const bool semi = top0 == 4u && g_sprite_semi, alpha = ((g_blendw >> top0) & 1u) != 0u && ((g_blendw >> 16u) & 3u) == 1u;
        if ((semi || alpha) && (g_coef & 31u) == 0u && ((g_coef >> 8u) & 31u) >= 16u) {
            return 0u;
        }
    }
    uvec3 k = uvec3(0u), w = uvec3(0u);
    for (uint n = 0u; n < 2u; ++n) { /* the 3D black, then white */
        const uvec3 c = compose_two(n == 0u ? 0u : 0xffffffu);
        if (n == 0u) {
            k = c;
        } else {
            w = c;
        }
    }
    const uint f = w.y > k.y ? w.y - k.y : 0u;
    return word_of(k) | ((1u + div255(f * 254u + 127u)) << 24u);
}

/* whether nothing further back can change the dot (raster2d_draw.c's gather_enough) */
bool gather_enough(bool any_seen, uint solid, uint l)
{
    if (any_seen || solid == 0u || ((g_mask >> l) & 1u) == 0u) {
        return false;
    }
    if (solid >= 2u) {
        return true;
    }
    return !(g_is3d && g_a3 != 0u && g_a3 != 31u) &&
           ((g_mask & 32u) == 0u || (!(l == 4u && g_sprite_semi) && !(((g_blendw >> l) & 1u) != 0u && ((g_blendw >> 16u) & 3u) == 1u)));
}

uint window_mask(ivec2 dot)
{
    const uint windows = R.a.w;
    uint mask = 0x3fu;
    if (windows != 0u) {
        mask = R.b.y & 0x3fu;
        if ((windows & 2u) != 0u && win_y(1u, dot.y) != 0u && win_x(R.b.w, dot.x) != 0u) {
            mask = (R.b.x >> 8u) & 0x3fu;
        }
        if ((windows & 1u) != 0u && win_y(0u, dot.y) != 0u && win_x(R.b.z, dot.x) != 0u) {
            mask = R.b.x & 0x3fu;
        }
    }
    return mask;
}

/* the word of the dot at the place (place_x, place_y): khdays_r2d_gather */
uint gather_dot(ivec2 dot, uint first, uint count)
{
    uint cur = 5u, w3d = 0u, solid = 0u;
    bool done = false, any_seen = false;
    float r = 0.0, g = 0.0, bl = 0.0, left = 1.0;
    g_c0 = 0u;
    g_c1 = 0u;
    g_c2 = 0u;
    g_c3 = 0u;
    g_sprite = 0u;
    g_sprite_prio = 0u;
    g_sprite_semi = false;
    g_a3 = 31u;
    if (g_is3d) {
        const uint sx = (uint(dot.x) + desc_word(11u)) & 511u;
        if (sx < 256u) {
            w3d = area_word(5u, uint(dot.y) * 256u + sx);
            g_a3 = ((w3d >> 29u) & 1u) != 0u ? 0u : (w3d >> 24u) & 31u;
        }
    }
    for (uint k = count + 1u; k > 0u; --k) { /* the last turn only closes the last layer */
        uint l = 5u, at = 0u, flags = 0u;
        ivec2 loc = ivec2(0);
        if (k > 1u) {
            const uint b = list_word(R.d.y + first + k - 2u) * 4u;
            loc = dot - ivec2(int(list_word(b)) - 8, int(list_word(b + 1u)) - 8);
            at = list_word(b + 2u);
            flags = list_word(b + 3u);
            l = (flags >> 6u) & 7u;
        }
        const bool element = ((flags >> 4u) & 3u) == 3u;
        if (k > 1u && element && ((flags >> 9u) & 0xfffu) == 0xfffu) {
            continue; /* the 3D's marker: its words are read above */
        }
        if (l != cur) {
            if (cur < 4u && left < 1.0) { /* direct images with nothing of the layer under them */
                if (!(left > 0.0)) {
                    set_colour(cur, 0x80000000u | uint(r + 0.5) | (uint(g + 0.5) << 8u) | (uint(bl + 0.5) << 16u));
                } else {
                    const float kf = 1.0 / (1.0 - left);
                    const uint seen = min(uint(left * 127.0 + 0.5), 127u);
                    set_colour(cur, 0x80000000u | (seen << 24u) | uint(r * kf + 0.5) | (uint(g * kf + 0.5) << 8u) | (uint(bl * kf + 0.5) << 16u));
                    any_seen = any_seen || seen != 0u;
                }
            }
            cur = l;
            done = l == 4u && g_sprite != 0u;
            r = 0.0;
            g = 0.0;
            bl = 0.0;
            left = 1.0;
        }
        if (k == 1u || done || loc.x < 0 || loc.x > 7 || loc.y < 0 || loc.y > 7) {
            continue;
        }
        rec_c = 0u;
        rec_t = 0u;
        if (element) {
            element_colour(at, flags, dot, loc);
        } else {
            rec_c = tile_colour(at, flags, loc);
        }
        if (rec_t != 0u) { /* a direct image in the layer's slot */
            const float a = float(rec_t >> 24u) / 255.0;
            if ((rec_t >> 24u) != 255u || left < 1.0) {
                r += left * a * float(rec_t & 255u);
                g += left * a * float((rec_t >> 8u) & 255u);
                bl += left * a * float((rec_t >> 16u) & 255u);
                left *= (rec_t >> 24u) == 255u ? 0.0 : 1.0 - a;
                done = !(left > 0.0);
                continue;
            }
            rec_c = 0x80000000u | (rec_t & 0xffffffu);
        }
        if (rec_c == 0u) {
            continue;
        }
        if (l == 4u) { /* the first sprite that shows is the topmost */
            g_sprite = rec_c;
            if (element) {
                const uint slot = desc_word(R.a.z + 256u + ((flags >> 9u) & 0xfffu) * 8u);
                g_sprite_prio = slot & 3u;
                g_sprite_semi = ((slot >> 4u) & 1u) != 0u;
            } else {
                g_sprite_prio = (at >> 28u) & 3u;
            }
        } else {
            if (left < 1.0) { /* the layer's own colour under them: it covers the rest */
                r += left * float(rec_c & 255u);
                g += left * float((rec_c >> 8u) & 255u);
                bl += left * float((rec_c >> 16u) & 255u);
                rec_c = 0x80000000u | uint(r + 0.5) | (uint(g + 0.5) << 8u) | (uint(bl + 0.5) << 16u);
                left = 1.0;
            }
            set_colour(l, rec_c);
        }
        done = true;
        any_seen = any_seen || (rec_c & 0x7f000000u) != 0u;
        solid += (g_mask >> l) & 1u;
        if (gather_enough(any_seen, solid, l)) {
            break;
        }
    }
    if (g_is3d) {
        g_c0 = ((w3d >> 24u) & 31u) != 0u ? 0x80000000u : 0u; /* kd_layer's 3D, for kd_through alone */
    }
    uint through = 5u; /* kd_through: the lowest layer that lets what is under it show, or the sprite in front */
    if ((g_c3 & 0x7f000000u) != 0u) {
        through = 3u;
    }
    if ((g_c2 & 0x7f000000u) != 0u) {
        through = 2u;
    }
    if ((g_c1 & 0x7f000000u) != 0u) {
        through = 1u;
    }
    if ((g_c0 & 0x7f000000u) != 0u) {
        through = 0u;
    }
    if ((g_sprite & 0x7f000000u) != 0u) {
        top_two(5u);
        if (through == 5u || top0 == 4u) {
            through = 4u;
        }
    }
    if (g_is3d) {
        g_c0 = g_a3 != 0u ? 0x80000000u : 0u;
    }
    uint with_ = 0u, without = 0u;
    for (uint n = 0u; n < 2u; ++n) { /* the dot, then the dot with that colour taken out */
        const uint word = split_word(n == 0u ? 5u : through);
        if (n == 0u) {
            with_ = word;
        } else {
            without = word;
        }
        if (through == 5u) {
            break;
        }
    }
    if (through == 5u || (with_ >> 24u) + (without >> 24u) == 0u) {
        return with_;
    }
    /* kd_mix_split: t of the first, 1 - t of the second */
    const float t = 1.0 - float((colour_of(through) >> 24u) & 127u) / 127.0;
    const float fa = (with_ >> 24u) == 0u ? 1.0 : float((with_ >> 24u) - 1u) / 254.0;
    const float fb = (without >> 24u) == 0u ? 1.0 : float((without >> 24u) - 1u) / 254.0;
    const vec3 ka = vec3((with_ >> 24u) == 0u ? uvec3(0u) : rgb_of(with_)), kb = vec3((without >> 24u) == 0u ? uvec3(0u) : rgb_of(without));
    const float f = fa * t + fb * (1.0 - t);
    return word_of(uvec3(ka * t + kb * (1.0 - t) + 0.5)) | ((1u + uint(f * 254.0 + 0.5)) << 24u);
}

void main()
{
    const ivec2 dot = ivec2(gl_GlobalInvocationID.xy);
    const uint cell = (uint(dot.y) >> 3) * 32u + (uint(dot.x) >> 3);
    const uint first = list_word(R.d.y + cell * 2u);
    const uint word_ = list_word(R.d.y + cell * 2u + 1u);
    if (word_ < 0x80000000u) {
        return; /* raster2d.comp.glsl's cell */
    }
    if (word_ == 0xffffffffu) {
        return; /* nothing it shows changed: the image keeps the cell (KHR2D_CELL_KEPT; raster2d.comp.glsl leaves it as a gather's) */
    }
    const uint count = word_ & 0x7fffffffu;
    const int scale = int(R.d.x);
    const uint flags = desc_word(0u);
    g_blendw = R.c.w;
    g_coef = desc_word(5u);
    g_fine = ((R.c.x >> 24u) & 1u) != 0u;
    g_is3d = (flags & 0x8u) != 0u && ((flags >> 8u) & 1u) != 0u;
    g_mask = window_mask(dot);
    /* ONE call site, ONE flat loop over the places (raster2d.comp.glsl's main): place 0's colour fills the dot when nothing read the place */
    const int places = scale * scale;
    bool same = false;
    uint word = 0u;
    ivec2 place = ivec2(0);
    for (int p = 0; p < places; ++p) {
        if (!same) {
            place_x = uint(place.x);
            place_y = uint(place.y);
            place_dep = false;
            word = gather_dot(dot, first, count);
            same = p == 0 && !place_dep;
        }
        imageStore(out_image, dot * scale + place, vec4(vec3(rgb_of(word)) / 255.0, float(word >> 24u) / 255.0));
        ++place.x;
        if (place.x == scale) {
            place.x = 0;
            ++place.y;
        }
    }
}
