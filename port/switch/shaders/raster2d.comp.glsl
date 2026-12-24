// RASTER2D's compute pass (raster2d_deko3d.c, raster2d_draw.h): one thread a DS dot, 256 x 192 an engine, each writing its
// scale x scale output pixels (transparent: 0 in every channel, the alpha mark included, so no clear is needed). The CPU
// bins the quads' records per 8 x 8 cell (khdays_r2d_bin, in draw order); the thread walks its cell's list from the LAST
// entry to the first and the first record that shows a texel here wins -- the same picture as drawing them back to front
// with transparent texels discarded. The per-dot logic is the old fragment stage's, line for line: the tile's indexed
// texel through its palette (compose.h's kd_text / kd_sprite_texel without the HD and left-out branches, which the gate has
// refused), WIN0/WIN1 per dot (kd_mask). An element's piece (palette mode 3) reads its record and its image's texel
// instead (kd_element_texel on whole DS pixels, then the colour kd_element_layer_walk / kd_element_sprites give it). The
// colour is kd_fine(BGR555) with the split form's alpha byte 1/255 (a shown 2D pixel; 0: the 3D shows through).
// raster2d_draw.c's khdays_r2d_shade is this stage line for line -- tools/tests/raster2d_test.sh proves THAT one against
// the oracle and the bins' walk against the back-to-front picture. Binding 0 is the compose's whole `fixed' block
// (the description with its palette, the layers' and the sprites' memories, their extended palettes are areas of it, found
// through the page), 1 the HD buffer, 2 the records then the cell lists.
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

/* The compose's whole `fixed' block as ONE storage buffer (one base address): the description, the layers', sprites' and
 * extended-palette memories are areas of it, each at a word offset with a word size in the page (R.e). Five bindings of
 * the one block faulted on hardware with the address's high half lost. Every read goes through area_word (uint math only). */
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

uvec2 tile;  /* the record's character address, flags */
ivec2 origin; /* its top-left, DS dots */
ivec2 loc;    /* the DS dot's texel in the tile, 0..7 */
uvec3 out_rgb; /* the colour a record shows: 8-bit channels (the alpha byte of a shown pixel is 1) */
bool raw_mode; /* the fold's reads of the layer under a direct image: no brightness */
uint fold_t;   /* set to the texel by a direct image in a LAYER's slot (its alpha blends: fold_resolve), else 0 */
uint fold_fx;  /* the effect word its layer has here */
bool marker_hit; /* the 3D layer's marker met where the 3D shows (STEP 6: resolve_3d) */
uint marker_a3;  /* the 3D's alpha there, 1..31 */
uint g_mask;     /* the window mask of the dot, for the record last shaded */
uint place_x, place_y; /* the output place inside the DS dot being walked (0 .. scale - 1) */
bool place_dep;  /* a record read by its place (an element with k == 0) was reached inside its box: the dot's places can differ */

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

/* kd_brighten / kd_darken (5-bit channels: `top' 31) or kd_brighten8 / kd_darken8 (`top' 255) on a whole colour: each channel's result is
 * ORed in at its shift as the compose does, so an EVY past 16 carries into the channel above (a brighten past `top', a darken below 0
 * wraps the unsigned value); the channels are taken from the word after (raster2d_draw.c's lift_acc, line for line) */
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

uvec3 lift(uvec3 v, uint top)
{
    return liftv(v, top, (fx >> 16) & 31u, ((fx >> 8) & 3u) == 2u);
}

/* the colour's 8-bit channels as the output, brightened with the effect's own arithmetic (kd_compose: 5 bits then kd_fine,
 * or 8 bits with KDF_FINE) */
uvec3 shown(uvec3 c, bool wide)
{
    if (fx != 0u && !wide && ((fx >> 24) & 1u) == 0u) {
        c = lift(c, 31u);
    }
    if (!wide) {
        c = (c << 3u) | (c >> 2u);
    }
    if (fx != 0u && ((fx >> 24) & 1u) != 0u) {
        c = lift(c, 255u);
    }
    return c;
}

/* BGR555 as kd_fine gives it */
uvec3 shown555(uint col)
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

/* the 3D layer's marker (an element piece whose record index is 0xfff): the 3D shows at the dot where its alpha (bits 24-28 of the
 * layer3d word, kd_alpha3d) is not 0 and the word's moved bit 29 (kd_moved3d) is clear; past the 3D's 256 columns (its scroll
 * KD_HOFS3D = word 11) it is opaque */
bool marker_piece()
{
    const ivec2 dot = origin + loc;
    const uint sx = (uint(dot.x) + desc_word(11u)) & 511u;
    uint a3 = 31u;
    if (sx < 256u) {
        const uint w = area_word(5u, uint(dot.y) * 256u + sx);
        a3 = ((w >> 29) & 1u) != 0u ? 0u : (w >> 24) & 31u;
    }
    if (a3 == 0u) {
        return false;
    }
    marker_hit = true;
    marker_a3 = a3;
    return true;
}

/* an element's piece: the record's box clips it, the image's texel is k texels a DS pixel in (a BLOCKY image's block) */
bool element_piece(uint flags)
{
    if (((flags >> 9) & 0xfffu) == 0xfffu) {
        return marker_piece();
    }
    const uint k = flags >> 24;
    const uint rec = R.a.z + 256u + ((flags >> 9) & 0xfffu) * 8u;
    const ivec2 rel = ivec2(int(tile.x & 0xffffu), int(tile.x >> 16)) + loc;
    const ivec2 box = ivec2(int(uintBitsToFloat(desc_word(rec + 3u))), int(uintBitsToFloat(desc_word(rec + 4u))));
    if (rel.x >= box.x || rel.y >= box.y) {
        return false;
    }
    const uint slot = desc_word(rec);
    uint t;
    if (k == 0u) {
        /* kd_element_texel's own nearest read at the output place: the place test, u = (fx - ex) * iw / ew (raster2d_draw.c's
         * shade_element line for line) */
        const uint iw = desc_word(rec + 6u), ih = desc_word(rec + 7u);
        const float ex = uintBitsToFloat(desc_word(rec + 1u)), ey = uintBitsToFloat(desc_word(rec + 2u));
        const float ew = uintBitsToFloat(desc_word(rec + 3u)), eh = uintBitsToFloat(desc_word(rec + 4u));
        const float sc = float(R.d.x);
        const ivec2 dot = origin + loc;
        const float pfx = float(dot.x) + (float(place_x) + 0.5) / sc;
        const float pfy = float(dot.y) + (float(place_y) + 0.5) / sc;
        place_dep = true;
        if (pfx < ex || pfy < ey || pfx >= ex + ew || pfy >= ey + eh || iw == 0u || ih == 0u) {
            return false;
        }
        uint u = uint((pfx - ex) * float(iw) / ew);
        uint v = uint((pfy - ey) * float(ih) / eh);
        u = u < iw ? u : iw - 1u;
        v = v < ih ? v : ih - 1u;
        t = hd_texel(hd_word(desc_word(rec + 5u) * 4u) + v * iw + u);
    } else {
        t = hd_texel(hd_word(desc_word(rec + 5u) * 4u) + uint(rel.y) * k * desc_word(rec + 6u) + uint(rel.x) * k);
    }
    const bool sprites = (flags & 8u) != 0u;
    if ((slot & 8u) != 0u) {
        if (!sprites) { /* a layer's slot: the alpha blends over the layer's own colour and shows what is under it */
            if ((t >> 24) == 0u) {
                return false;
            }
            fold_t = t;
            fold_fx = fx;
            return true;
        }
        if ((t >> 24) < 128u) {
            return false;
        }
        out_rgb = shown(uvec3(t & 255u, (t >> 8) & 255u, (t >> 16) & 255u), true);
        return true;
    }
    if ((t & 0x100u) == 0u) {
        return false;
    }
    const uint ext = (flags >> 21) & 7u;
    if (!sprites && (t & 0x200u) != 0u && ext != 0u) {
        const uint a = ((ext - 1u) * 0x2000u + ((t >> 12) & 15u) * 512u + (t & 255u) * 2u) & 0x7ffeu;
        out_rgb = shown555((area_word(3u, a >> 2) >> ((a & 2u) * 8u)) & 0x7fffu);
        return true;
    }
    out_rgb = shown555(pal16((sprites ? 256u : 0u) + (t & 255u)));
    return true;
}

/* whether this record shows a texel at the dot (then out_rgb is its colour, or fold_t its direct texel): the old fragment stage's main */
bool shade_record()
{
    const uint flags = tile.y;
    const ivec2 t = loc;           /* the DS dot's texel in the tile */
    const ivec2 dot = origin + t; /* the DS dot it lands on */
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
            return false;
        }
    }
    g_mask = mask;
    fx = (!raw_mode && ((R.c.x >> 8) & 3u) != 0u && ((mask >> 5) & 1u) != 0u && ((R.c.x >> ((flags >> 6) & 7u)) & 1u) != 0u) ? R.c.x : 0u;
    if (((flags >> 4) & 3u) == 3u) {
        return element_piece(flags);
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
        return false;
    }
    const uint pm = (flags >> 4) & 3u;
    const uint param = flags >> 9;
    uint col;
    if (pm == 1u) {
        const uint a = (param + index * 2u) & 0x7ffeu;
        col = (area_word(3u, a >> 2) >> ((a & 2u) * 8u)) & 0xffffu;
    } else if (pm == 2u) {
        const uint a = (param + index * 2u) & 0x1ffeu;
        col = (area_word(4u, a >> 2) >> ((a & 2u) * 8u)) & 0xffffu;
    } else {
        const uint i = param + index;
        col = (desc_word(R.a.z + (i >> 1)) >> ((i & 1u) * 16u)) & 0xffffu;
    }
    col &= 0x7fffu;
    out_rgb = shown555(col);
    return true;
}

/* the record `idx' (an index into the records) at the DS dot: whether it shows a texel there (then out_rgb, or fold_t) */
bool eval_record(uint idx, ivec2 dot, bool raw)
{
    const uint b = idx * 4u;
    const ivec2 o = ivec2(int(list_word(b)) - 8, int(list_word(b + 1u)) - 8);
    const ivec2 rel = dot - o;
    if (rel.x < 0 || rel.x > 7 || rel.y < 0 || rel.y > 7) {
        return false;
    }
    tile = uvec2(list_word(b + 2u), list_word(b + 3u));
    origin = o;
    loc = rel;
    raw_mode = raw;
    fold_t = 0u;
    marker_hit = false;
    return shade_record();
}

uint layer_of(uint idx)
{
    return (list_word(idx * 4u + 3u) >> 6u) & 7u;
}

uvec3 lift8(uvec3 c, uint fxw)
{
    fx = fxw;
    return fxw != 0u ? lift(c, 255u) : c;
}

/* kd_element_layer_walk's walk of a layer's slot from the record at list position `kk' (a direct texel fold_t), then what kd_pixel
 * makes of a layer that lets what is under it show (kd_through, kd_mix_split): the colour in res_rgb, the alpha byte in res_a8.
 * raster2d_draw.c's fold_layer is this function line for line. */
uvec3 res_rgb;
uint res_a8;
void fold_resolve(ivec2 dot, uint lbase, uint kk)
{
    const uint layer = layer_of(list_word(lbase + kk));
    const uint fxl = fold_fx;
    uint t = fold_t;
    float r = 0.0, g = 0.0, bl = 0.0, through = 1.0;
    uint k = kk, under = 0u, seen = 0u;
    uvec3 rgb = uvec3(0u);
    bool have_under = false, solid = false;
    for (uint guard = 0u; guard < 4096u; ++guard) {
        bool found = false;
        if ((t >> 24) == 255u && through >= 1.0) {
            rgb = uvec3(t & 255u, (t >> 8) & 255u, (t >> 16) & 255u);
            solid = true;
            break;
        }
        const float a = float(t >> 24) / 255.0;
        r += through * a * float(t & 255u);
        g += through * a * float((t >> 8) & 255u);
        bl += through * a * float((t >> 16) & 255u);
        through *= 1.0 - a;
        if (!(through > 0.0)) {
            break;
        }
        while (k > 0u) {
            --k;
            const uint idx = list_word(lbase + k);
            if (layer_of(idx) != layer) {
                continue;
            }
            if (eval_record(idx, dot, true)) {
                found = true;
                break;
            }
        }
        if (!found) {
            break;
        }
        if (fold_t != 0u) {
            t = fold_t;
            continue;
        }
        under = out_rgb.x | (out_rgb.y << 8) | (out_rgb.z << 16);
        have_under = true;
        break;
    }
    if (!solid) {
        if (have_under || !(through > 0.0)) {
            r += through * float(under & 255u);
            g += through * float((under >> 8) & 255u);
            bl += through * float((under >> 16) & 255u);
            rgb = uvec3(uint(r + 0.5), uint(g + 0.5), uint(bl + 0.5));
        } else {
            const float kf = 1.0 / (1.0 - through);
            seen = uint(through * 127.0 + 0.5);
            seen = seen < 1u ? 0u : (seen > 127u ? 127u : seen);
            rgb = uvec3(uint(r * kf + 0.5), uint(g * kf + 0.5), uint(bl * kf + 0.5));
        }
    }
    rgb = lift8(rgb, fxl);
    res_rgb = rgb;
    res_a8 = 1u;
    if (seen == 0u) {
        return;
    }
    /* the pixel with the layer taken out: the next record of any other layer or the sprites that shows */
    bool n_found = false;
    uvec3 nrgb = uvec3(0u);
    k = kk;
    while (k > 0u) {
        --k;
        const uint idx = list_word(lbase + k);
        if (layer_of(idx) == layer) {
            continue;
        }
        if (eval_record(idx, dot, false)) {
            nrgb = out_rgb;
            n_found = true;
            break;
        }
    }
    /* kd_mix_split(with, without, t): t of the layer's colour, 1 - t of the rest; with has no 3D share (fa 0), the rest has all of it
     * when nothing shows (fb 1) */
    const float t3 = 1.0 - float(seen) / 127.0;
    const float f = n_found ? 0.0 * t3 + 0.0 * (1.0 - t3) : 0.0 * t3 + 1.0 * (1.0 - t3);
    uvec3 mixed = uvec3(0u);
    for (uint c = 0u; c < 3u; ++c) {
        const float v = float(rgb[c]) * t3 + float(n_found ? nrgb[c] : 0u) * (1.0 - t3);
        mixed[c] = uint(v + 0.5);
    }
    res_rgb = mixed;
    res_a8 = 1u + uint(f * 254.0 + 0.5);
}

/* STEP 6: kd_split where the 3D layer is the front-most thing that shows (the marker's dot, its alpha marker_a3): res_rgb / res_a8
 * the picture's word. raster2d_draw.c's split_3d is this function line for line. */
uvec3 blend8(uvec3 a, uvec3 b, uint eva, uint evb)
{
    return min((a * eva + b * evb) >> 4u, uvec3(255u));
}

uvec3 brighten8(uvec3 a, uint evy)
{
    return liftv(a, 255u, evy, true);
}

uvec3 darken8(uvec3 a, uint evy)
{
    return liftv(a, 255u, evy, false);
}

void resolve_3d(ivec2 dot, uint lbase, uint kk)
{
    const uint a3 = marker_a3, mask = g_mask, blendw = R.c.w;
    const uint effect = (blendw >> 16u) & 3u;
    const uint evy = (desc_word(5u) >> 16u) & 31u;
    bool found = false;
    uint l1 = 5u;
    uvec3 c1 = uvec3(0u);
    res_rgb = uvec3(0u);
    res_a8 = 0u;
    if (a3 >= 31u) {
        return;
    }
    uint k = kk;
    while (k > 0u) {
        --k;
        const uint idx = list_word(lbase + k);
        if (eval_record(idx, dot, true)) {
            found = true;
            l1 = layer_of(idx);
            c1 = out_rgb;
            break;
        }
    }
    if (!found) {
        if (((blendw >> 8u) & 32u) == 0u) {
            return;
        }
        const uint eva = a3 / 2u;
        const uint bd = desc_word(2u) & 0x7fffu;
        uvec3 kb;
        for (uint c = 0u; c < 3u; ++c) {
            const uint c5 = (bd >> (c * 5u)) & 31u;
            const uint c8 = (c5 << 3u) | (c5 >> 2u);
            kb[c] = c8 * (16u - eva) / 16u;
        }
        res_rgb = kb;
        res_a8 = 1u + (eva * 254u + 8u) / 16u;
        return;
    }
    uvec3 kw[2];
    for (uint pass = 0u; pass < 2u; ++pass) {
        const uvec3 f0 = pass == 0u ? uvec3(0u) : uvec3(255u);
        uvec3 r = f0;
        if (((blendw >> 8u) & (1u << l1)) != 0u) {
            r = blend8(f0, c1, a3 / 2u, 16u - a3 / 2u);
        } else if ((mask & 32u) != 0u && (blendw & 1u) != 0u) {
            if (effect == 2u) {
                r = brighten8(f0, evy);
            } else if (effect == 3u) {
                r = darken8(f0, evy);
            }
        }
        kw[pass] = r;
    }
    const uint f = kw[1].y > kw[0].y ? kw[1].y - kw[0].y : 0u;
    res_rgb = kw[0];
    res_a8 = 1u + (f * 254u + 127u) / 255u;
}

/* whether the record whose flags word is `flags' is a semi-transparent sprites' element (KES_SEMI_SHIFT 4 of its slot word) */
bool record_is_semi(uint flags)
{
    const uint e = (flags >> 9) & 0xfffu;
    if (((flags >> 4) & 3u) != 3u || (flags & 8u) == 0u || e == 0xfffu) {
        return false;
    }
    return ((desc_word(R.a.z + 256u + e * 8u) >> 4u) & 1u) != 0u;
}

/* kd_compose's arithmetic: kd_blend8 with KDF_FINE (R.c.x bit 24), else kd_blend on 5 bits then kd_fine (raster2d_draw.c's blend_mix) */
uvec3 blend_mix(uvec3 a, uvec3 b, uint eva, uint evb)
{
    if (((R.c.x >> 24u) & 1u) != 0u) {
        return blend8(a, b, eva, evb);
    }
    const uvec3 v = min(((a >> 3u) * eva + (b >> 3u) * evb) >> 4u, uvec3(31u));
    return (v << 3u) | (v >> 2u);
}

/* v / 255 for v < 65535 without a division (uam's integer division is an estimate): khdays_r2d_div255 */
uint div255(uint v)
{
    return (v + 1u + (v >> 8u)) >> 8u;
}

/* kd_compose's blend (kd_blend on 5 bits, kd_blend8 with KDF_FINE) of the first thing that shows (the record at list position `kk', the
 * colour `plain' as it was shaded) with the second: taken when the window lets the effects show (mask bit 5) and the
 * first is a semi-transparent sprites' element, or BLDCNT's effect is 1 and its layer a first target -- and the next record of another
 * layer (the sprites are one) that shows, else the backdrop (layer 5), is a second target. STEP 8: that second thing can be the 3D (its
 * marker): the word is then kd_split's K + F x X, from the blend with the 3D black and with it white, and 0 (the 3D alone) for a
 * blend that leaves the 3D whole. raster2d_draw.c's blend_tail line for line. */
vec4 blend_tail(ivec2 dot, uint lbase, uint kk, vec4 plain)
{
    const uint first_idx = list_word(lbase + kk);
    const uint layer0 = layer_of(first_idx);
    const uint mask = g_mask, blendw = R.c.w, effect = (blendw >> 16u) & 3u;
    if ((mask & 32u) == 0u) {
        return plain;
    }
    if (!record_is_semi(list_word(first_idx * 4u + 3u)) && !(effect == 1u && ((blendw >> layer0) & 1u) != 0u)) {
        return plain;
    }
    bool found = false, under3d = false;
    uint l1 = 5u, k = kk;
    uvec3 c1 = uvec3(0u);
    while (k > 0u) {
        --k;
        const uint idx = list_word(lbase + k);
        if (layer_of(idx) == layer0) {
            continue;
        }
        if (eval_record(idx, dot, true)) {
            found = true;
            under3d = marker_hit; /* the 3D's marker, layer 0: out_rgb is not its colour */
            l1 = layer_of(idx);
            c1 = out_rgb;
            break;
        }
    }
    if (!found) {
        const uint bd = desc_word(2u) & 0x7fffu;
        for (uint c = 0u; c < 3u; ++c) {
            const uint c5 = (bd >> (c * 5u)) & 31u;
            c1[c] = (c5 << 3u) | (c5 >> 2u);
        }
    }
    if (((blendw >> 8u) & (1u << l1)) == 0u) {
        return plain;
    }
    const uint coef = desc_word(5u), eva = coef & 31u, evb = (coef >> 8u) & 31u;
    if (under3d && eva == 0u && evb >= 16u) {
        return vec4(0.0);
    }
    if (!eval_record(first_idx, dot, true)) {
        return plain;
    }
    const uvec3 c0 = out_rgb;
    if (under3d) {
        c1 = uvec3(0u);
    }
    const uvec3 rgb = blend_mix(c0, c1, eva, evb);
    uint a8 = 1u;
    if (under3d) {
        const uint wg = blend_mix(c0, uvec3(255u), eva, evb).y;
        const uint f = wg > rgb.y ? wg - rgb.y : 0u;
        a8 = 1u + div255(f * 254u + 127u);
    }
    return vec4(vec3(rgb) / 255.0, float(a8) / 255.0);
}

/* the colour of the DS dot `dot' at the place (place_x, place_y): the walk of its cell's list */
vec4 walk_dot(ivec2 dot, uint first, uint count)
{
    vec4 colour = vec4(0.0);
    raw_mode = false;
    /* the front-most record first: the first that shows a texel is what the last quad drawn would have left */
    for (uint k = count; k > 0u; --k) {
        const uint b = list_word(R.d.y + first + k - 1u) * 4u;
        const ivec2 o = ivec2(int(list_word(b)) - 8, int(list_word(b + 1u)) - 8);
        const ivec2 rel = dot - o;
        if (rel.x < 0 || rel.x > 7 || rel.y < 0 || rel.y > 7) {
            continue;
        }
        tile = uvec2(list_word(b + 2u), list_word(b + 3u));
        origin = o;
        loc = rel;
        fold_t = 0u;
        marker_hit = false;
        if (shade_record()) {
            if (marker_hit) {
                resolve_3d(dot, R.d.y + first, k - 1u);
                colour = vec4(vec3(res_rgb) / 255.0, float(res_a8) / 255.0);
            } else if (fold_t != 0u) {
                fold_resolve(dot, R.d.y + first, k - 1u);
                colour = vec4(vec3(res_rgb) / 255.0, float(res_a8) / 255.0);
            } else {
                colour = vec4(vec3(out_rgb) / 255.0, 1.0 / 255.0);
                if (((R.c.x >> 25u) & 1u) != 0u) { /* a blend frame: the first thing with the second (blend_tail) */
                    colour = blend_tail(dot, R.d.y + first, k - 1u, colour);
                }
            }
            break;
        }
    }
    return colour;
}

void main()
{
    const ivec2 dot = ivec2(gl_GlobalInvocationID.xy);
    const uint cell = (uint(dot.y) >> 3) * 32u + (uint(dot.x) >> 3);
    const uint first = list_word(R.d.y + cell * 2u);
    const uint count = list_word(R.d.y + cell * 2u + 1u);
    if (count >= 0x80000000u) {
        return; /* the gather's cell (raster2d_gather.comp.glsl, KHR2D_CELL_GATHER) */
    }
    const int scale = int(R.d.x);
    /* 20 Dec, hardware: two call sites of walk_dot (one of them two loops deep) faulted the GPU on the first frame,
     * step 6's single walk did not. ONE call site, ONE flat loop over the places: the dot is walked at place 0;
     * if nothing read the place, its colour fills every place and the loop ends; else each place is walked. */
    const int places = scale * scale;
    bool same = false;
    vec4 colour = vec4(0.0);
    ivec2 place = ivec2(0);
    for (int p = 0; p < places; ++p) {
        if (!same) {
            place_x = uint(place.x);
            place_y = uint(place.y);
            place_dep = false;
            colour = walk_dot(dot, first, count);
            same = p == 0 && !place_dep; /* nothing in the walk reads the place: every output pixel is this colour */
        }
        imageStore(out_image, dot * scale + place, colour);
        /* counted, never p % scale and p / scale: uam makes the division's last step an IMAD nothing waits for, so a warp's place was
         * now and then wrong and the pixel kept the image before (21 Dec, hardware: dotted ghosts of the menus) */
        ++place.x;
        if (place.x == scale) {
            place.x = 0;
            ++place.y;
        }
    }
}
