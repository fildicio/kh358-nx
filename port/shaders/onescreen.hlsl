// The one-screen picture, C x 192 DS dots at N times the DS's resolution: each texel from the first
// shape that gives it (the upper screen's 2D without its 3D over the 3D at its place, or the lower
// screen), else the 3D or the backdrop; then the rule's brightness. The steps are
// port/gfx/onescreen.h's, which the host test runs on the CPU.

#include "../gfx/onescreen.h"

// the buffers read by their bytes (raster3d.hlsl says why)
ByteAddressBuffer shapes : register(t0, space0); // KO_WORDS a shape
ByteAddressBuffer keys : register(t1, space0);   // the colours made transparent (BGR555)
// an animated picture's pieces this frame (ui/composition.h KhdaysPiece, 32 words each): its
// rectangle in the picture, its texels in the atlas, its corners' colours, its blend
ByteAddressBuffer pieces : register(t2, space0);
ByteAddressBuffer hd : register(t3, space0); // the existing changing image store

[[vk::image_format("r32ui")]] RWTexture2D<uint> color3d : register(u0, space1); // raster3d's, C x 192 at scale3d
[[vk::image_format("r32ui")]] RWTexture2D<uint> attr3d : register(u1, space1);
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> upper2d : register(u2, space1); // 256 x 192 at N
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> lower2d : register(u3, space1);
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> out_picture : register(u4, space1);
// the composition's picture behind everything (`backdrop`), read only; a texel when there is none
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> backdrop_image : register(u5, space1);
// the HUD's 3D drawn apart at N (gpu_raster3d.h), when the 3D is drawn coarser than the picture
[[vk::image_format("r32ui")]] RWTexture2D<uint> hud_color3d : register(u6, space1);
[[vk::image_format("r32ui")]] RWTexture2D<uint> hud_attr3d : register(u7, space1);

cbuffer Params : register(b0, space2) {
    uint scale;         // N
    uint width;         // the picture's texels: C x N
    uint height;
    uint has3d;         // 1: color3d and attr3d hold the 3D, as wide as the picture
    uint disp3dcnt;     // finish3d.hlsli's, as compose2d.hlsl's
    uint swap_params;
    uint clear_color;
    uint clear_depth;
    uint fog_color;
    uint fog_offset;
    uint fine;
    uint shape_count;
    uint4 edge_colors;
    uint4 fog_table[2];
    uint frame;         // KOS_*
    uint rule;          // KOB_*
    uint masters;       // the upper screen's MASTER_BRIGHT, the lower's in bits 16-31
    uint backdrop;      // 8-bit, where nothing is
    uint a_upper;       // 1: engine A (the 3D's) is the upper screen
    uint backdrop_w;    // the backdrop picture's texels (0: none, `backdrop` is the colour)
    uint backdrop_h;
    uint hide3d;        // 1: `hide3d all`, no 3D
    float backdrop_scale; // picture texels per backdrop texel
    float backdrop_x;     // its top-left corner in the picture's texels
    float backdrop_y;
    uint piece_count;     // an animated picture's pieces this frame
    uint is_animated;     // 1: an animated picture: its pieces from the atlas on `backdrop`, its ground
    uint unused2;
    uint cull;            // 1: each tile lists the shapes and pieces reaching it first (the Switch's; 0: all),
                          // 2: the CPU listed them (`lists`), the tiles 8 x 8 DS dots
    uint lists;           // cull 2: the lists' first word in `shapes`, after the shapes
    uint scale3d;         // the 3D's N (`scale` but when the picture is drawn finer than the 3D)
    uint width3d;         // its targets, texels
    uint height3d;
    uint smooth3d;        // 1: the 3D read between its texels (smooth scaling)
    uint hud3d;           // 1: the HUD's 3D apart, over the rest (as wide as the picture, at N)
    uint list_tiles_x;    // cull 2: the tiles in a row
    uint over2d;          // 1: a 3D polygon drawn over all the 2D this frame (KHDAYS_G3D_OVER_2D): the
                          // lean pass off, a shown shape blends such a 3D over it
    uint shape_cache;     // 1 (shape_cache): the tile's shapes' words read once into `shape_words`, KO_SHAPE
                          // reads them there -- the same words as the buffer, so the picture does not change
    uint piece_cache;     // 1 (piece_cache): the piece walk's index and rectangle words read once a tile into
                          // `piece_walk`/`piece_rect` (animated_at) -- the same words, the same picture
    uint key_cache;       // 1 (key_cache): each tile shape's first TILE_KEYS colour keys read once into
                          // `key_words` (KO_KEY_AT) -- the same words, the same picture
    uint fast;            // 1 (hd_pic_fast): ko_pixel_fast reads the texel's ground (x3d_at/backdrop_at)
                          // where the walk needs it, not before it -- the same reads, the same picture
    uint unused7;
};

// Each 8 x 8 group of texels (a tile) lists first, in order, the shapes and the pieces that can reach it:
// a texel then looks at those alone. A list longer than it holds, or `cull` 0: all.
#define TILE 8u
#define TILE_SHAPES 64u
#define TILE_PIECES 128u
#define TILE_KEYS 8u   // key_cache: the keys kept a shape (more: the walk reads the keys' buffer as before)
#define TILE_STEPS 4u // 64 shapes and pieces each
groupshared uint tile_shapes[TILE_SHAPES];
groupshared uint tile_pieces[TILE_PIECES];
groupshared uint tile_bits[4]; // a step's: the shapes kept of its 64 (words 0-1), the pieces (2-3)
groupshared uint shape_words[TILE_SHAPES * 20u]; // shape_cache: the tile's shapes' KO_WORDS words (onescreen.h),
                                                 // each read once for the tile's 64 texels (cs_main fills it)
groupshared uint piece_walk[TILE_PIECES];        // piece_cache: the walk's `at` a piece (its index resolved once)
groupshared uint piece_rect[TILE_PIECES * 4u];   // piece_cache: its x0, y0, x1, y1 words
groupshared uint key_words[TILE_SHAPES * TILE_KEYS]; // key_cache: each shape's keys' words
groupshared uint key_counts[TILE_SHAPES];        // key_cache: its keys kept (its KO_KEY_COUNT)
static uint tile_shape_count, tile_piece_count;
static uint nx_mark3d;                 // fsr_mask: the texel's mark, ko_*'s KO_MARK3D steps set it
static uint shape_cached;            // shape_cache: shapes' words kept in `shape_words` (0: none, reads as before)
static uint piece_cached, key_cached; // piece_cache/key_cache: words kept above (0: reads as before)
static bool all_shapes, all_pieces;
static bool listed;                  // cull 2: the tile's lists in `shapes`, from these words on
static uint listed_shapes, listed_pieces;

#define FINISH3D_SCALED
#include "finish3d.hlsli"

uint shape_at(uint i)
{
    return listed ? shapes.Load((listed_shapes + i) * 4u) : all_shapes ? i : tile_shapes[i];
}

uint pack(float4 c)
{
    return (uint)(c.r * 255.0f + 0.5f) | ((uint)(c.g * 255.0f + 0.5f) << 8) | ((uint)(c.b * 255.0f + 0.5f) << 16) |
           ((uint)(c.a * 255.0f + 0.5f) << 24);
}

// A source screen's texel at (x, y) DS dots: the nearest of its N x N.
uint source_at(uint lower, float x, float y)
{
    const int tx = (int)floor(x * (float)scale), ty = (int)floor(y * (float)scale);
    const int limit_x = 256 * (int)scale - 1, limit_y = 192 * (int)scale - 1;
    const uint2 at = uint2((uint)clamp(tx, 0, limit_x), (uint)clamp(ty, 0, limit_y));
    return pack(lower != 0u ? lower2d[at] : upper2d[at]);
}

#define KO_STEPS
#define KO_FN
#define KO_SHAPE(i, w) ((i) < shape_cached ? shape_words[(i) * KO_WORDS + (w)] \
                                          : shapes.Load((shape_at(i) * KO_WORDS + (w)) * 4u))
#define KO_KEY(i) keys.Load((i) * 4u)
/* the shape i's k-th colour key: `key_words` when key_cache keeps it (the same word as the buffer) */
#define KO_KEY_AT(i, k) ((k) < TILE_KEYS && (i) < key_cached ? key_words[(i) * TILE_KEYS + (k)] \
                                                            : KO_KEY(KO_SHAPE(i, KO_KEYS) + (k)))
#define KO_ASFLOAT(u) asfloat(u)
#define KO_FLOOR(f) floor(f)
#define KO_ABS(i) abs(i)
#define KO_SOURCE(lower, x, y) source_at((lower), (x), (y))
uint image_at(uint image, float x, float y)
{
    const uint first = hd.Load(image * 16u), w = hd.Load(image * 16u + 4u), h = hd.Load(image * 16u + 8u);
    if (x < 0.0f || y < 0.0f || x >= (float)w || y >= (float)h)
        return 0u;
    return hd.Load((first + (uint)y * w + (uint)x) * 4u);
}
#define KO_IMAGE(image, x, y) image_at((image), (x), (y))
/* the lean pass's ground (ko_ground, ko_pixel_lean in onescreen.h): the 3D and the backdrop at the
 * texel, read only where they can show -- both defined below, so declared here for the include */
uint x3d_at(uint2 at);
uint backdrop_at(uint2 at);
#define KO_X3D(at_x, at_y) x3d_at(uint2((at_x), (at_y)))
#define KO_BACKDROP(at_x, at_y) backdrop_at(uint2((at_x), (at_y)))
/* fsr_mask: the mark ko_*'s steps set (the texel came from the 3D layer), the store's alpha writes it */
#define KO_MARK3D(v) (nx_mark3d = (v))
#include "../gfx/onescreen.h"

// The 3D at the texel, 8-bit channels, bit 24 when it shows there; drawn over
// the 2D (KHDAYS_G3D_OVER_2D) bit 25, and its alpha (0-31) in bits 26-30.
uint x3d_at(uint2 id)
{
    uint c, r, g, b, over;
    if (has3d == 0u || hide3d != 0u) {
        return 0u;
    }
    c = scale3d == scale ? finished3d((int)id.x, (int)id.y)
                         : finished3d_at(((float)id.x + 0.5f) * (float)scale3d / (float)scale,
                                         ((float)id.y + 0.5f) * (float)scale3d / (float)scale);
    if (hud3d != 0u) {
        c = over3d(finish3d_texel(hud_color3d, hud_attr3d, (int)width, (int)height, (int)id.x, (int)id.y), c);
    }
    if (((c >> 24) & 31u) == 0u) {
        return 0u;
    }
    over = (c & 0x20000000u) != 0u ? 0x2000000u | (((c >> 24) & 31u) << 26) : 0u;
    if (fine != 0u) {
        return (c & 0xffffffu) | 0x1000000u | over;
    }
    r = c & 63u;
    g = (c >> 8) & 63u;
    b = (c >> 16) & 63u;
    return ((r << 2) | (r >> 4)) | (((g << 2) | (g >> 4)) << 8) | (((b << 2) | (b >> 4)) << 16) | 0x1000000u | over;
}

// The backdrop picture at (ix, iy) of its texels (their middles at .5), filtered between the four
// nearest within (lo_x, lo_y)-(hi_x, hi_y).
float4 backdrop_texel(float ix, float iy, int lo_x, int lo_y, int hi_x, int hi_y)
{
    const int x0 = (int)floor(ix - 0.5f), y0 = (int)floor(iy - 0.5f);
    const float fx = ix - 0.5f - (float)x0, fy = iy - 0.5f - (float)y0;
    const int ax = clamp(x0, lo_x, hi_x), bx = clamp(x0 + 1, lo_x, hi_x);
    const int ay = clamp(y0, lo_y, hi_y), by = clamp(y0 + 1, lo_y, hi_y);
    return lerp(lerp(backdrop_image[uint2(ax, ay)], backdrop_image[uint2(bx, ay)], fx),
                lerp(backdrop_image[uint2(ax, by)], backdrop_image[uint2(bx, by)], fx), fy);
}

float4 piece_corner(uint at)
{
    return asfloat(pieces.Load4(at * 4u));
}

// An animated picture at (px, py) of its texels: its ground, then each piece over it whose
// rectangle holds the point, its atlas texels times its corners' colours blended across it.
float3 animated_at(float px, float py)
{
    float3 c = float3((float)(backdrop & 255u), (float)((backdrop >> 8) & 255u), (float)((backdrop >> 16) & 255u)) / 255.0f;
    const uint count = all_pieces ? piece_count : tile_piece_count;
    for (uint n = 0u; n < count; ++n) {
        const uint at = n < piece_cached
                            ? piece_walk[n]
                            : (listed ? shapes.Load((listed_pieces + n) * 4u) : all_pieces ? n : tile_pieces[n]) * 32u;
        float x0, y0, x1, y1;
        if (n < piece_cached) { /* piece_cache: the rectangle read once for the tile (the same words) */
            x0 = asfloat(piece_rect[n * 4u]);
            y0 = asfloat(piece_rect[n * 4u + 1u]);
            x1 = asfloat(piece_rect[n * 4u + 2u]);
            y1 = asfloat(piece_rect[n * 4u + 3u]);
        } else {
            x0 = asfloat(pieces.Load(at * 4u));
            y0 = asfloat(pieces.Load((at + 1u) * 4u));
            x1 = asfloat(pieces.Load((at + 2u) * 4u));
            y1 = asfloat(pieces.Load((at + 3u) * 4u));
        }
        float u, v, w, h, fx, fy;
        float4 s, k;
        if (px < x0 || py < y0 || px >= x1 || py >= y1) {
            continue;
        }
        u = asfloat(pieces.Load((at + 4u) * 4u));
        v = asfloat(pieces.Load((at + 5u) * 4u));
        w = asfloat(pieces.Load((at + 6u) * 4u));
        h = asfloat(pieces.Load((at + 7u) * 4u));
        fx = (px - x0) / (x1 - x0);
        fy = (py - y0) / (y1 - y0);
        s = backdrop_texel(u + fx * w, v + fy * h, (int)min(u, u + w), (int)min(v, v + h),
                           (int)max(u, u + w) - 1, (int)max(v, v + h) - 1);
        k = lerp(lerp(piece_corner(at + 8u), piece_corner(at + 12u), fx),
                 lerp(piece_corner(at + 16u), piece_corner(at + 20u), fx), fy);
        s = saturate(s * k);
        switch (pieces.Load((at + 24u) * 4u)) {
        case 1u: // KHDAYS_PIECE_ADD
            c = saturate(c + s.rgb * s.a);
            break;
        case 2u: // KHDAYS_PIECE_TAKE
            c = saturate(c - s.rgb * s.a);
            break;
        default:
            c = c * (1.0f - s.a) + s.rgb * s.a;
            break;
        }
    }
    return c;
}

// What is behind everything at the texel: an animated picture, the backdrop picture filtered
// between its four nearest texels, or the frame's own colour.
uint backdrop_at(uint2 id)
{
    float px, py;
    if (backdrop_w == 0u) {
        return backdrop;
    }
    px = ((float)id.x + 0.5f - backdrop_x) / backdrop_scale;
    py = ((float)id.y + 0.5f - backdrop_y) / backdrop_scale;
    if (is_animated != 0u) {
        return pack(float4(animated_at(px, py), 1.0f)) & 0xffffffu;
    }
    return pack(backdrop_texel(px, py, 0, 0, (int)backdrop_w - 1, (int)backdrop_h - 1)) & 0xffffffu;
}

// The tile's lists: 64 shapes and 64 pieces a step, each thread one of each; the bits of those kept give
// each its place, so the lists keep the shapes' order. The tile's texels' middles, `lo` to `hi` (DS dots
// for the shapes, the backdrop's texels for the pieces), with a margin: a list may hold more, never less.
void list_tile(uint2 first, uint t)
{
    const float margin = 1.0f / 1024.0f;
    const float lo_x = ((float)first.x + 0.5f) / (float)scale - margin;
    const float lo_y = ((float)first.y + 0.5f) / (float)scale - margin;
    const float hi_x = ((float)(first.x + TILE - 1u) + 0.5f) / (float)scale + margin;
    const float hi_y = ((float)(first.y + TILE - 1u) + 0.5f) / (float)scale + margin;
    const bool pieced = backdrop_w != 0u && is_animated != 0u;
    const float pa_x = ((float)first.x + 0.5f - backdrop_x) / backdrop_scale;
    const float pa_y = ((float)first.y + 0.5f - backdrop_y) / backdrop_scale;
    const float pb_x = ((float)(first.x + TILE - 1u) + 0.5f - backdrop_x) / backdrop_scale;
    const float pb_y = ((float)(first.y + TILE - 1u) + 0.5f - backdrop_y) / backdrop_scale;
    const float plo_x = min(pa_x, pb_x) - margin, plo_y = min(pa_y, pb_y) - margin;
    const float phi_x = max(pa_x, pb_x) + margin, phi_y = max(pa_y, pb_y) + margin;
    const uint pieces_here = pieced ? piece_count : 0u;
    const uint below = t < 32u ? (1u << t) - 1u : (1u << (t - 32u)) - 1u;
    tile_shape_count = 0u;
    tile_piece_count = 0u;
    // a fixed count of steps, unrolled: every barrier in straight code. A barrier in a loop counted by a
    // uniform hung the Switch's GPU (uam cannot tell all threads take it alike); more than they list: all.
    [unroll] for (uint n = 0u; n < TILE_STEPS; ++n) {
        const uint step = n * TILE * TILE;
        const uint i = step + t;
        bool shape = false, piece = false;
        if (t < 4u) {
            tile_bits[t] = 0u;
        }
        GroupMemoryBarrierWithGroupSync();
        if (i < shape_count) {
            const uint flags = shapes.Load(i * KO_WORDS * 4u);
            const float x1 = asfloat(shapes.Load((i * KO_WORDS + KO_DST_X1) * 4u));
            const float y1 = asfloat(shapes.Load((i * KO_WORDS + KO_DST_Y1) * 4u));
            const float x2 = asfloat(shapes.Load((i * KO_WORDS + KO_DST_X2) * 4u));
            const float y2 = asfloat(shapes.Load((i * KO_WORDS + KO_DST_Y2) * 4u));
            shape = ((x2 >= lo_x && x1 <= hi_x) || (flags & KOF_REPEAT_X) != 0u) &&
                    ((y2 >= lo_y && y1 <= hi_y) || (flags & KOF_REPEAT_Y) != 0u);
        }
        if (i < pieces_here) {
            const uint at = i * 32u;
            const float x0 = asfloat(pieces.Load(at * 4u)), y0 = asfloat(pieces.Load((at + 1u) * 4u));
            const float x1 = asfloat(pieces.Load((at + 2u) * 4u)), y1 = asfloat(pieces.Load((at + 3u) * 4u));
            piece = x1 > plo_x && x0 <= phi_x && y1 > plo_y && y0 <= phi_y;
        }
        if (shape) {
            InterlockedOr(tile_bits[t >> 5], 1u << (t & 31u));
        }
        if (piece) {
            InterlockedOr(tile_bits[2u + (t >> 5)], 1u << (t & 31u));
        }
        GroupMemoryBarrierWithGroupSync();
        {
            const uint s0 = tile_bits[0], s1 = tile_bits[1], p0 = tile_bits[2], p1 = tile_bits[3];
            const uint shape_place =
                tile_shape_count + (t < 32u ? countbits(s0 & below) : countbits(s0) + countbits(s1 & below));
            const uint piece_place =
                tile_piece_count + (t < 32u ? countbits(p0 & below) : countbits(p0) + countbits(p1 & below));
            if (shape && shape_place < TILE_SHAPES) {
                tile_shapes[shape_place] = i;
            }
            if (piece && piece_place < TILE_PIECES) {
                tile_pieces[piece_place] = i;
            }
            tile_shape_count += countbits(s0) + countbits(s1);
            tile_piece_count += countbits(p0) + countbits(p1);
        }
        GroupMemoryBarrierWithGroupSync(); // the bits read by all before the next step clears them; the lists
    }
    all_shapes = tile_shape_count > TILE_SHAPES || shape_count > TILE_STEPS * TILE * TILE;
    all_pieces = tile_piece_count > TILE_PIECES || pieces_here > TILE_STEPS * TILE * TILE;
}

[numthreads(8, 8, 1)]
void cs_main(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint t : SV_GroupIndex)
{
    uint c;
    listed = false;
    // every thread through the tile's barriers first, those past the picture's edge too
    if (cull == 2u) {
        // the CPU's lists (onescreen_deko3d.c bin_tiles), words from `lists`: each tile's first shape entry, the
        // end, then each tile's first piece entry, the end, as words from `lists`; no barrier
        const uint tiles = list_tiles_x * 24u;
        const uint tile = min(id.y / scale / 8u, 23u) * list_tiles_x + min(id.x / scale / 8u, list_tiles_x - 1u);
        listed = true;
        all_shapes = false;
        all_pieces = false;
        listed_shapes = lists + shapes.Load((lists + tile) * 4u);
        tile_shape_count = lists + shapes.Load((lists + tile + 1u) * 4u) - listed_shapes;
        listed_pieces = lists + shapes.Load((lists + tiles + 1u + tile) * 4u);
        tile_piece_count = lists + shapes.Load((lists + tiles + 2u + tile) * 4u) - listed_pieces;
    } else if (cull != 0u) {
        list_tile(group.xy * TILE, t);
    } else {
        all_shapes = true;
        all_pieces = true;
    }
    /* shape_cache/key_cache/piece_cache (on): the tile's shapes' words, its shapes' colour keys and the
     * piece walk's rectangles read once here for all 64 texels (KO_SHAPE, KO_KEY_AT and animated_at read
     * them below, not the buffers per texel) -- the same words, so the picture does not change. Past the
     * caps kept (TILE_SHAPES, TILE_KEYS a shape, TILE_PIECES) the walk reads the buffers as before.
     * Every thread through the barrier. */
    shape_cached = shape_cache != 0u ? min(all_shapes ? shape_count : tile_shape_count, TILE_SHAPES) : 0u;
    if (t < shape_cached) {
        const uint base = shape_at(t) * KO_WORDS;
        [unroll] for (uint w = 0u; w < KO_WORDS; ++w) {
            shape_words[t * KO_WORDS + w] = shapes.Load((base + w) * 4u);
        }
    }
    key_cached = key_cache != 0u ? min(all_shapes ? shape_count : tile_shape_count, TILE_SHAPES) : 0u;
    if (t < key_cached) {
        const uint kn = KO_SHAPE(t, KO_KEY_COUNT); /* the fill's own row: this thread wrote it above */
        const uint kb = KO_SHAPE(t, KO_KEYS);
        key_counts[t] = kn;
        [unroll] for (uint k = 0u; k < TILE_KEYS; ++k) {
            key_words[t * TILE_KEYS + k] = k < kn ? keys.Load((kb + k) * 4u) : 0u;
        }
    }
    piece_cached = piece_cache != 0u ? min(all_pieces ? piece_count : tile_piece_count, TILE_PIECES) : 0u;
    /* the tile's 64 threads fill the 128 pieces in strides of 64. shape_cached and key_cached stop at
     * TILE_SHAPES (64) = the thread count, so their single `if (t < ...)` above covers every kept one. */
    for (uint n = t; n < piece_cached; n += TILE * TILE) {
        const uint at = (listed ? shapes.Load((listed_pieces + n) * 4u) : all_pieces ? n : tile_pieces[n]) * 32u;
        piece_walk[n] = at;
        piece_rect[n * 4u] = pieces.Load(at * 4u);
        piece_rect[n * 4u + 1u] = pieces.Load((at + 1u) * 4u);
        piece_rect[n * 4u + 2u] = pieces.Load((at + 2u) * 4u);
        piece_rect[n * 4u + 3u] = pieces.Load((at + 3u) * 4u);
    }
    GroupMemoryBarrierWithGroupSync();
    if (id.x >= width || id.y >= height) {
        return;
    }
    {
        /* the tile's own shapes alone: one of the plain class (no effects, no keys, no shrinking),
         * or none at all, takes the lean pass -- the source's one texel, the 3D and the backdrop
         * read only where they can show. A frame with the 3D drawn over all the 2D (over2d) keeps
         * ko_pixel's walk, its shapes blended with such a 3D; so does any other tile. */
        const float px = ((float)id.x + 0.5f) / (float)scale, py = ((float)id.y + 0.5f) / (float)scale;
        const float mid = (float)width / (float)scale / 2.0f;
        if (listed && tile_shape_count == 0u) {
            c = ko_ground(rule, masters, px, mid, id.x, id.y);
        } else if (listed && over2d == 0u && tile_shape_count == 1u &&
                   (KO_SHAPE(0u, KO_FLAGS) & ~KOF_LOWER) == 0u && KO_SHAPE(0u, KO_KEY_COUNT) == 0u &&
                   ko_float(0u, KO_SCALE_X) >= 1.0f && ko_float(0u, KO_SCALE_Y) >= 1.0f) {
            c = ko_pixel_lean(px, py, 0u, rule, masters, mid, a_upper, id.x, id.y);
        } else if (fast != 0u) {
            c = ko_pixel_fast(px, py, 1.0f / (float)scale, id.x, id.y,
                              all_shapes ? shape_count : tile_shape_count, rule, masters, mid, a_upper,
                              over2d != 0u ? 1u : 0u);
        } else {
            c = ko_pixel(px, py, 1.0f / (float)scale, x3d_at(id.xy), all_shapes ? shape_count : tile_shape_count,
                         rule, masters, backdrop_at(id.xy), mid, a_upper);
        }
    }
    /* fsr_mask: the alpha byte carries the mark, not a colour (the picture's alpha goes no further than
     * the present's masked grow, which reads it; every other reader takes the RGB alone) */
    out_picture[id.xy] = float4((float)(c & 255u) / 255.0f, (float)((c >> 8) & 255u) / 255.0f,
                                (float)((c >> 16) & 255u) / 255.0f, (float)nx_mark3d);
}
