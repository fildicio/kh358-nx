#ifndef BC_DECODE_HLSLI
#define BC_DECODE_HLSLI

// The BC1 and BC3 blocks' decode, shared by the shaders that read a replacement's texels
// (g3d_polygon.hlsli's hd_at and effect_texel, shadow_mask.hlsl) and by the offline test
// (tools/tests/bc_decode_exactness.c): this one source is compiled as HLSL and included as C, so the
// shader's answer and the test's cannot drift apart. Pure integer maths with plain C syntax -- the
// caller fetches the block's words from the HD buffer (HD_WORD, defined by the includer) and asks for
// the texel (x, y) within its 4x4 block. scripts/bc_encode.py writes these blocks and decodes them
// the same way for its own tests.
//
// A decoded texel is one RGBA8 word, red in the low byte (the HD buffer's own order). The rules
// (BC1/BC3's spec, every division truncating as C's and HLSL's own integer division):
// - a 565 colour expands as (c << 3) | (c >> 2) per channel (nx_texel's own expansion);
// - BC1's block is two words: c0 | c1 << 16, then 16 two-bit indices (texel (x, y) at
//   2 * (y * 4 + x)). Its four colours are p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3 when
//   c0 > c1, else p0, p1, (p0 + p1) / 2 and clear (0: the only texel here with alpha);
// - BC3's block is four words: the alpha block's a0 | a1 << 8 | the first 16 index bits << 16 and the
//   other 32 (texel (x, y) at 3 * (y * 4 + x) of the 48), then the colour block's two words. Its
//   alpha values are a0, ((7 - i) * a0 + i * a1) / 7 for i 1..6, then a1 when a0 > a1, else a0,
//   ((5 - i) * a0 + i * a1) / 5 for i 1..4, then a1, 0 and 255. Its colour block always takes the
//   four colours above whatever c0 and c1 are.

// A 565 halfword as an 8-bit RGB word (no alpha).
uint bc_expand565(uint h)
{
    uint r = (h >> 11) & 31u, g = (h >> 5) & 63u, b = h & 31u;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16);
}

// (n0 * p0 + n1 * p1) / d per channel, two RGB words.
uint bc_mix(uint p0, uint p1, uint n0, uint n1, uint d)
{
    uint r = (n0 * (p0 & 255u) + n1 * (p1 & 255u)) / d;
    uint g = (n0 * ((p0 >> 8) & 255u) + n1 * ((p1 >> 8) & 255u)) / d;
    uint b = (n0 * ((p0 >> 16) & 255u) + n1 * ((p1 >> 16) & 255u)) / d;
    return r | (g << 8) | (b << 16);
}

// One texel of a BC1 block (w0 = c0 | c1 << 16, w1 = the indices): RGBA8.
uint bc1_texel(uint w0, uint w1, uint x, uint y)
{
    uint c0 = w0 & 65535u, c1 = w0 >> 16;
    uint i = (w1 >> (2u * (y * 4u + x))) & 3u;
    uint p0 = bc_expand565(c0), p1 = bc_expand565(c1);
    if (c0 > c1) {
        uint c = i == 0u ? p0 : i == 1u ? p1 : i == 2u ? bc_mix(p0, p1, 2u, 1u, 3u) : bc_mix(p0, p1, 1u, 2u, 3u);
        return c | 4278190080u;
    }
    if (i == 3u) {
        return 0u; /* the three-colour mode's fourth texel is clear */
    }
    uint c = i == 0u ? p0 : i == 1u ? p1 : bc_mix(p0, p1, 1u, 1u, 2u);
    return c | 4278190080u;
}

// One texel of a BC3 block's alpha (aw0 = a0 | a1 << 8 | the first 16 index bits << 16, aw1 = the
// other 32): 0-255.
uint bc3_alpha(uint aw0, uint aw1, uint x, uint y)
{
    uint a0 = aw0 & 255u, a1 = (aw0 >> 8) & 255u;
    /* the 48 index bits: s0..s31 in lo (aw0's high half then aw1's low), s32..s47 in hi */
    uint p = 3u * (y * 4u + x);
    uint lo = (aw0 >> 16) | (aw1 << 16), hi = aw1 >> 16;
    uint i = p < 32u ? (lo >> p) | (p > 29u ? hi << (32u - p) : 0u) : hi >> (p - 32u);
    i &= 7u;
    if (a0 > a1) {
        return i == 0u ? a0 : i == 7u ? a1 : ((7u - i) * a0 + i * a1) / 7u;
    }
    return i == 0u ? a0 : i == 5u ? a1 : i == 6u ? 0u : i == 7u ? 255u : ((5u - i) * a0 + i * a1) / 5u;
}

// One texel of a BC3 block (aw0, aw1 the alpha's words, cw0 = c0 | c1 << 16 and cw1 the colour's):
// RGBA8. The colour block always takes the four colours whatever c0 and c1 are.
uint bc3_texel(uint aw0, uint aw1, uint cw0, uint cw1, uint x, uint y)
{
    uint i = (cw1 >> (2u * (y * 4u + x))) & 3u;
    uint p0 = bc_expand565(cw0 & 65535u), p1 = bc_expand565(cw0 >> 16);
    uint c = i == 0u ? p0 : i == 1u ? p1 : i == 2u ? bc_mix(p0, p1, 2u, 1u, 3u) : bc_mix(p0, p1, 1u, 2u, 3u);
    return c | (bc3_alpha(aw0, aw1, x, y) << 24);
}

// The next level's first field: a picture's smaller copies follow its texels (hd_level's own walk),
// one level's words or slots added to the first. A plain entry's first is its first texel's slot
// (its word for RGBA8, its word * 2 for RGB565) and a level takes its texels; a BC entry's is its
// first block's word, the format 2 (BC1) or 3 (BC3) in bits 28-29 (hd_deko3d.c's write_entry), and a
// level takes its blocks' words (bits 28-29 never carry: a run's words stay below 2^28).
uint hd_next_first(uint first, uint w, uint h)
{
    uint fmt = first >> 28;
    if (fmt < 2u) {
        return first + w * h;
    }
    return first + ((w + 3u) / 4u) * ((h + 3u) / 4u) * (fmt == 2u ? 2u : 4u);
}

#ifdef HD_WORD
// The texel (x, y) of the entry `first`'s blocks (its first block's word, the format 2 BC1 or 3 BC3
// in bits 28-29), the level `width` wide: RGBA8. The block words are read plain (their indices carry
// no format: nx_texel passes them through), the coordinates kept in 0..width-1/height-1 as hd_at's
// callers wrap them.
uint hd_bc_word(uint first, uint width, int x, int y)
{
    uint fmt = first >> 28;
    uint base = first & 268435455u;
    uint per = fmt == 2u ? 2u : 4u;
    uint at = base + (((uint)y >> 2) * ((width + 3u) >> 2) + ((uint)x >> 2)) * per;
    uint lx = (uint)x & 3u, ly = (uint)y & 3u;
    if (fmt == 2u) {
        return bc1_texel(HD_WORD(at * 4u), HD_WORD((at + 1u) * 4u), lx, ly);
    }
    return bc3_texel(HD_WORD(at * 4u), HD_WORD((at + 1u) * 4u), HD_WORD((at + 2u) * 4u), HD_WORD((at + 3u) * 4u),
                     lx, ly);
}
#endif

#endif // BC_DECODE_HLSLI
