// The port's own 2D: one screen at N times the DS's resolution, each pixel composed from its frame
// description by port/gfx/compose.h (the code the CPU runs too): the 2D of the DS pixel it lies in,
// the 3D of its own place. In widescreen engine A's screen is KD_WIDE columns wider each side.

#include "../gfx/frame.h"

// Eight buffers, the most SDL's GPU API binds to a pass, read by their bytes (raster3d.hlsl says why):
ByteAddressBuffer desc : register(t0, space0);       // KHDAYS_DESC_WORDS, then the palette: the layers' 256 colours, the sprites'
ByteAddressBuffer bg_mem : register(t1, space0);     // the layers' memory, then its map of tiles drawn instead (runtime/mods/tiles2d.h)
ByteAddressBuffer obj_mem : register(t2, space0);    // the sprites', then theirs
ByteAddressBuffer bgext_mem : register(t3, space0);  // the extended palettes
ByteAddressBuffer objext_mem : register(t4, space0);
ByteAddressBuffer vram_mem : register(t5, space0);   // the bank a VRAM display shows
ByteAddressBuffer layer3d_mem : register(t6, space0); // the 3D at 1x (256x192), for source3d 1
#if defined(COMPOSE2D_HD_TEXELS)
// the replacements read through the texture cache (compose2d_tex.hlsl, the Switch's hd_2d_texcache): a word a texel
Buffer<uint> hd_texels : register(t7, space0);
#define HD_WORD(i) hd_texels[(i)]
#elif defined(COMPOSE2D_NO_HD)
// compose2d_plain.hlsl (hd_2d_split): this frame's engine has no HD tile, no replacement and no element image
// (compose2d_deko3d.c proves it before choosing the shader), so the HD reads are compiled out. The buffer stays
// declared -- the C side binds the same eight either way -- but is never read.
ByteAddressBuffer hd : register(t7, space0);
#define HD_WORD(i) (0u * (i))
#else
ByteAddressBuffer hd : register(t7, space0);         // the replacements (host/render/gpu_hd.h)
#define HD_WORD(i) hd.Load((i) * 4u)
#endif

[[vk::image_format("r32ui")]] RWTexture2D<uint> color3d : register(u0, space1); // raster3d's, for source3d 2
[[vk::image_format("r32ui")]] RWTexture2D<uint> attr3d : register(u1, space1);
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> out_screen : register(u2, space1);
// the HUD's 3D drawn apart at N (gpu_raster3d.h), when the 3D is drawn coarser than the 2D
[[vk::image_format("r32ui")]] RWTexture2D<uint> hud_color3d : register(u3, space1);
[[vk::image_format("r32ui")]] RWTexture2D<uint> hud_attr3d : register(u4, space1);
// the pass at the DS's size's verdicts (PRE_*): for DS dot (x, y), at (2x, y) its verdict with the 3D's
// alpha and moved bits in 8-13 and bit 2 set when this frame's pass left the dot as it was (its pixels
// composed already), at (2x + 1, y) its colour
[[vk::image_format("r32ui")]] RWTexture2D<uint> pre : register(u5, space1);
// B2 (compose2d_deko3d.c): the band images -- the elements that take a BG layer's slot drawn apart as
// the GPU's quads, eight blocks of 256 x 192 at the largest N stacked, read as the slot's colour
// (compose.h kd_element_layer) so the text and the sprites compose over them by their own priorities
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> bands : register(u6, space1);

cbuffer Params : register(b0, space2) {
    uint scale;         // N
    uint width;         // the screen and raster3d's targets, pixels
    uint height;
    uint source3d;      // 0 none, 1 layer3d_mem at 1x, 2 raster3d's targets at N x
    uint disp3dcnt;
    uint swap_params;
    uint clear_color;   // CLEAR_COLOR
    uint clear_depth;   // CLEAR_DEPTH
    uint fog_color;     // FOG_COLOR
    uint fog_offset;    // FOG_OFFSET
    uint fine;          // 1: the 3D's channels have 8 bits, and the screen is composed in 8 (KDF_FINE)
    uint offset3d;      // source3d 2: the 3D's columns left of the DS's (the one picture's, as wide as it)
    uint4 edge_colors;  // EDGE_COLOR, two entries per uint
    uint4 fog_table[2]; // FOG_TABLE, four entries per uint
    uint scale3d;       // source3d 2: the 3D's N (`scale` but when the 2D is drawn finer than the 3D)
    uint width3d;       // its targets, texels
    uint height3d;
    uint smooth3d;      // 1: the 3D read between its texels (smooth scaling)
    uint hud3d;         // 1: the HUD's 3D apart, over the rest
    uint hud_width;     // its targets, texels (as wide as the 3D's at N)
    uint hud_height;
    uint part;          // the DS dot the dispatch starts at, in eighths (x in bits 0-11, y in 12-23), and
                        // the pass in bits 24-25 (PASS_*)
};

#define FINISH3D_SCALED
#include "finish3d.hlsli"

// `part`'s pass. The screen at the DS's size first, a thread a DS dot composed at its first place, which
// leaves each dot a verdict; then a thread an output pixel, composed only where the verdict says its place
// can matter. docs/RENDERING.md, "The 2D once a DS dot".
#define PASS_EACH 0u // every output pixel composed, no verdicts
#define PASS_DOTS 1u // the pass at the DS's size, writing `pre`
#define PASS_READ 2u // the output pixels, by `pre`
#define PRE_EACH 0u    // composed at each output pixel: a replacement's or element's texel, or the 3D, is in it
#define PRE_SAME 1u    // the same at every place in the DS dot: the colour composed once
#define PRE_NOTHING 2u // the one-screen picture's source with only the 3D there: none of the 2D shows
// the quads' list in the description (compose2d_deko3d.c's QUAD_AT, kept in sync): its count, the N as
// a float, then nine words a quad, its rectangle first -- the skip pass reads each one's rectangle
#define KD_QUAD_AT 63488u
#define KD_QUAD_HEAD 2u
#define KD_QUAD_WORDS 9u

static uint g_fx, g_fy; // the output pixel's place inside its DS pixel
static bool g_place_used;  // KD_PLACE_USED said: the place inside the DS pixel can decide the colour
static bool g_3d_used;     // the 3D was asked for
static bool g_only_3d;     // KD_STACK_SEEN: no layer but the first, and no sprite, lay at the DS pixel
static uint g_3d_x, g_3d_value; // the 3D read once before the composition (read3d_once): its column, its value
static int g_3d_row;

// The 3D at (x, row) as its source holds it. Called once in the shader (read3d_once): it is inlined wherever it
// is called, several finished texels each time, and compose.h asks for the 3D in five places.
uint layer3d_read(uint x, int row)
{
    if (source3d == 1u) {
        return layer3d_mem.Load(((uint)row * 256u + x) * 4u);
    }
    if (source3d == 2u && scale3d == scale) {
        return finished3d((int)((x + offset3d) * scale + g_fx), (int)((uint)row * scale + g_fy));
    }
    if (source3d == 2u) {
        // the 2D finer than the 3D: the 3D at this output pixel's middle, the HUD's drawn apart over it
        const uint world =
            finished3d_at(((float)(x + offset3d) + ((float)g_fx + 0.5f) / (float)scale) * (float)scale3d,
                          ((float)row + ((float)g_fy + 0.5f) / (float)scale) * (float)scale3d);
        if (hud3d == 0u) {
            return world;
        }
        return over3d(finish3d_texel(hud_color3d, hud_attr3d, (int)hud_width, (int)hud_height,
                                     (int)((x + offset3d) * scale + g_fx), (int)((uint)row * scale + g_fy)),
                      world);
    }
    return 0u;
}

// compose.h's KD_3D: the value read3d_once read, the only place the composition asks for (the DS pixel's 3D)
uint layer3d_at(uint x, int row)
{
    g_3d_used = true;
    return x == g_3d_x && row == g_3d_row ? g_3d_value : 0u;
}

#define KD_FN
#define KD_VOID
#define KD_PLACE_USED() (g_place_used = true)
#define KD_STACK_SEEN(color, spr)                                                                    \
    (g_only_3d = (color)[1] == 0u && (color)[2] == 0u && (color)[3] == 0u && (spr).color == 0u && \
                 (spr).window == 0u)
#define KD_DESC(i) desc.Load((i) * 4u)
#define KD_BG8(a) ((bg_mem.Load(((a) >> 2) * 4u) >> (((a) & 3u) * 8u)) & 0xffu)
#define KD_BG16(a) ((bg_mem.Load(((a) >> 2) * 4u) >> (((a) & 2u) * 8u)) & 0xffffu)
#define KD_OBJ8(a) ((obj_mem.Load(((a) >> 2) * 4u) >> (((a) & 3u) * 8u)) & 0xffu)
#define KD_OBJ16(a) ((obj_mem.Load(((a) >> 2) * 4u) >> (((a) & 2u) * 8u)) & 0xffffu)
#define KD_BGEXT16(a) ((bgext_mem.Load(((a) >> 2) * 4u) >> (((a) & 2u) * 8u)) & 0xffffu)
#define KD_OBJEXT16(a) ((objext_mem.Load(((a) >> 2) * 4u) >> (((a) & 2u) * 8u)) & 0xffffu)
#define KD_PAL16(i) ((desc.Load((KHDAYS_DESC_WORDS + ((i) >> 1)) * 4u) >> (((i) & 1u) * 16u)) & 0xffffu)
#define KD_VRAM16(a) ((vram_mem.Load(((a) >> 2) * 4u) >> (((a) & 2u) * 8u)) & 0xffffu)
#define KD_3D(x, row) layer3d_at((x), (row))
#define KD_3D_KNOWN (source3d != 0u)
// the maps after the memories: engine A's layers' 512 KB and sprites' 256 KB, engine B's 128 KB each
#define KD_HD_BG(u) bg_mem.Load((((KD_DESC(KD_FLAGS) & KDF_ENGINE_B) != 0u ? 0x8000u : 0x20000u) + (u)) * 4u)
#define KD_HD_OBJ(u) obj_mem.Load((((KD_DESC(KD_FLAGS) & KDF_ENGINE_B) != 0u ? 0x8000u : 0x10000u) + (u)) * 4u)
#define KD_HD_FIRST(id) HD_WORD((id) * 4u)
#define KD_HD_WIDTH(id) HD_WORD((id) * 4u + 1u)
#define KD_HD_HEIGHT(id) HD_WORD((id) * 4u + 2u)
#define KD_HD_INFO(id) HD_WORD((id) * 4u + 3u)
#define KD_HD_TEXEL(i) HD_WORD(i)
#ifdef KD_EMPTY_MAP
// gpu2d_empty (compose2d_split_empty.hlsl): hd_deko3d.c's summaries' table, a word per replacement after the
// table of entries (32768 of them, four words each) and the white texel -- host/switch/hd_empty.h's layout
#define KD_EMPTY_SUM(id) ((id) < 32768u ? HD_WORD(131073u + (id)) : 0u)
#define KD_EMPTY_WORD(i) HD_WORD(i)
#endif
#define KD_SUB_X (((float)g_fx + 0.5f) / (float)scale)
#define KD_SUB_Y (((float)g_fy + 0.5f) / (float)scale)
#define KD_PIXEL (1.0f / (float)scale) // an output pixel's size, in DS pixels
// the port's elements (gfx/elements.h): after the description and its palettes; their images are
// replacements (host/render/gpu_hd.h), their texels where the replacement's table puts them
#define KD_ELEMENT(i) desc.Load((KHDAYS_DESC_WORDS + 256u + (i)) * 4u)
#define KD_EL_TEXEL(image, i) HD_WORD(HD_WORD((image) * 4u) + (i))
#define KD_ASFLOAT(u) asfloat(u)
#define KD_LEFT_AT (KHDAYS_DESC_WORDS + 256u + KD_DESC(KD_ELEMENTS) * KE_WORDS)
#define KD_LEFT_OUT_CELL(c) (KD_DESC(KD_LEFT_OUT) != 0u ? (desc.Load((KD_LEFT_AT + ((c) >> 5)) * 4u) >> ((c) & 31u)) & 1u : 0u)
#define KD_LEFT_OUT_OBJ(i) (KD_DESC(KD_LEFT_OUT) != 0u ? (desc.Load((KD_LEFT_AT + KE_LEFT_CELL_WORDS + ((i) >> 5)) * 4u) >> ((i) & 31u)) & 1u : 0u)

// hd_2d_rows (`part` bit 26): after the parts left out, each row's sprites, four words a row (compose2d_deko3d.c)
#define KD_ROWS_AT (KD_LEFT_AT + (KD_DESC(KD_LEFT_OUT) != 0u ? KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS : 0u))
#define KD_SPRITE_ROW(row, k) \
    (((part >> 26) & 1u) != 0u && (uint)(row) < 192u ? desc.Load((KD_ROWS_AT + (uint)(row) * 4u + (k)) * 4u) : 0xffffffffu)
// then each row's first 64 elements, two words a row (compose2d_deko3d.c)
#define KD_ELEMENT_ROW(row, k) \
    (((part >> 26) & 1u) != 0u && (uint)(row) < 192u ? desc.Load((KD_ROWS_AT + 192u * 4u + (uint)(row) * 2u + (k)) * 4u) : 0xffffffffu)
#ifdef KD_GPU2D_SCREEN_ROWS
// gpu2d_screen_rows (compose2d_split_rows.hlsl, write_desc's masks): KD_ELEMENT_ROW's screen-side
// twin -- after the row lists, each SCREEN row's first 64 elements, two words a row, keyed by the
// place's own output row (its DS row * scale + the place's row in it). No `part` bit: only the
// variant that reads them compiles this (the masks are written when that variant is picked).
#define KD_SCREEN_ROW(row, k) \
    (desc.Load((KD_ROWS_AT + 192u * 6u + ((uint)(row) * scale + g_fy) * 2u + (k)) * 4u))
#endif
#define KD_LOWEST_BIT(b) firstbitlow(b)

// B2 (compose2d_deko3d.c): the elements that take a BG layer's slot drawn apart into per-slot band
// images, one atlas of eight blocks 256 x 192 at the compose's largest N, their draws the quads' own
// shaders reading the same list past the over-picture records. The head in the description at
// KD_BAND_AT: the atlas' N (0: none this frame), the four slots' blocks as nibbles (0xf: the slot
// keeps the walk), then each slot's drawn rectangle in atlas texels, x1/y1 one past the last. `part`
// bit 28 says the bands are on; the PC's compose never sets it (its elements walk as before), but
// binds a dummy at the image's binding, which the branch never reads.
#define KD_BAND_AT 32768u
#define KD_NO_BAND 0xfu
#define KD_BANDS_ON (((part >> 28) & 1u) != 0u)
#define KD_ELEMENT_BAND(b) ((KD_DESC(KD_BAND_AT + 1u) >> (4u * (uint)(b))) & 0xfu)
#define KD_ELEMENT_BAND_AT(slot, block, x, row, color) kd_element_band_at(slot, block, x, row, color)
uint kd_element_band_at(uint slot, uint block, int x, int row, uint color);
// hd_2d_bilinear (`part` bit 30, the Switch's settings.ini): HD tiles drawn larger than their texels
// sampled 2 x 2 bilinear, not 4 x 4 Catmull-Rom (compose.h's kd_hd_colour). The PC never sets it.
#define KD_HD_BILINEAR (((part >> 30) & 1u) != 0u)
// hd_2d_fast (`part` bit 31): the HD area average's taps unrolled when it covers at most 2 x 2 texels (compose.h)
#define KD_HD_FAST (((part >> 31) & 1u) != 0u)

#include "../gfx/compose.h"

float channel8(uint c6)
{
    return (float)((c6 << 2) | (c6 >> 4)) / 255.0f; // as to_rgb888
}

// B2: a BG slot's band image read as compose.h's kd_element_layer's band form (compose2d_deko3d.c
// write_desc): the slot's elements drawn apart over each other, their colour in the texel premultiplied
// by their cover, the cover its alpha -- opaque, the walk's first opaque texel; nothing, the layer's
// own colour; between, over it, or letting that much of what is under the layer show. The head's
// rectangle holds every place the frame's elements draw into, so a texel outside it shows none of them
// and the stale texels past one that shrank are never read. The pass at the DS's size reads the dot's
// whole block as well: one texel all over it and the dot is composed once whatever its places,
// anything varying and KD_PLACE_USED makes its verdict PRE_EACH, its pixels composed again each at its
// own, the texel sharp at the output's N.
uint kd_element_band_at(uint slot, uint block, int x, int row, uint color)
{
    const uint n = KD_DESC(KD_BAND_AT);
    const uint head = KD_BAND_AT + 2u + 4u * slot;
    const uint rx0 = KD_DESC(head), ry0 = KD_DESC(head + 1u), rx1 = KD_DESC(head + 2u),
               ry1 = KD_DESC(head + 3u);
    const uint px = (uint)(((float)x + KD_SUB_X) * (float)n);
    const uint py = block * 192u * n + (uint)(((float)row + KD_SUB_Y) * (float)n);
    if (px < rx0 || px >= rx1 || py < ry0 || py >= ry1) {
        return color; /* outside the slot's drawn rectangle: none of its elements shows here */
    }
    const float4 t = bands.Load(uint2(px, py));
    if (((part >> 24) & 3u) == PASS_DOTS) {
        const uint bx = (uint)x * n;
        const uint by = block * 192u * n + (uint)row * n;
        if (bx + n > rx0 && bx < rx1 && by + n > ry0 && by < ry1) {
            bool same = true;
            for (uint dy = 0u; dy < n && same; ++dy) {
                for (uint dx = 0u; dx < n; ++dx) {
                    const uint qx = bx + dx, qy = by + dy;
                    if (qx < rx0 || qx >= rx1 || qy < ry0 || qy >= ry1) {
                        if (t.r != 0.0f || t.g != 0.0f || t.b != 0.0f || t.a != 0.0f) {
                            same = false;
                            break;
                        }
                        continue; /* outside the rectangle: nothing draws there */
                    }
                    if (any(bands.Load(uint2(qx, qy)) != t)) {
                        same = false;
                        break;
                    }
                }
            }
            if (!same) {
                KD_PLACE_USED();
            }
        }
    }
    const uint a = (uint)(t.a * 255.0f + 0.5f);
    if (a == 0u) {
        return color;
    }
    const uint rgb = (uint)(t.r * 255.0f + 0.5f) | ((uint)(t.g * 255.0f + 0.5f) << 8) |
                     ((uint)(t.b * 255.0f + 0.5f) << 16);
    if (a >= 255u) {
        return KD_HD | rgb;
    }
    if (kd_shown(color) != 0u) {
        /* the elements partly cover the layer's own colour: over it, as the walk over `under` */
        const uint u = kd_rgb8(color);
        const float rest = 1.0f - (float)a / 255.0f;
        return KD_HD | (uint)(t.r * 255.0f + 0.5f + rest * (float)(u & 255u)) |
               ((uint)(t.g * 255.0f + 0.5f + rest * (float)((u >> 8) & 255u)) << 8) |
               ((uint)(t.b * 255.0f + 0.5f + rest * (float)((u >> 16) & 255u)) << 16);
    }
    /* nothing of the layer under them: their own colour, and how much shows through */
    const uint seen = (uint)((1.0f - t.a) * 127.0f + 0.5f);
    return KD_HD | (seen > 127u ? 127u : seen) << 24 |
           (uint)(t.r / t.a * 255.0f + 0.5f) | ((uint)(t.g / t.a * 255.0f + 0.5f) << 8) |
           ((uint)(t.b / t.a * 255.0f + 0.5f) << 16);
}

// B2's on-screen probe (hd_2d_dump, `part` bit 29 -- the Switch's submit sets it beside bit 28, the
// PC's never has either): what the compose's own bands.Load returns at each banded slot's
// drawn-rectangle centre, where the draws' canary lands. The corner's four squares read out the
// words the compose read: grey part bit 28 clear, red the head's N zero, blue the slot's block
// 0xf (it keeps the walk), cyan a block named with an empty rectangle; anything else is the atlas
// itself -- magenta there says the raster-to-compute handoff works and the fault is in the
// per-dot branch, black with a valid head says the load comes back the cleared emptiness.
float4 band_echo(uint slot)
{
    if (((part >> 28) & 1u) == 0u) {
        return float4(0.5f, 0.5f, 0.5f, 1.0f);
    }
    if (KD_DESC(KD_BAND_AT) == 0u) {
        return float4(1.0f, 0.0f, 0.0f, 1.0f);
    }
    if (KD_ELEMENT_BAND(slot) == KD_NO_BAND) {
        return float4(0.0f, 0.0f, 1.0f, 1.0f);
    }
    const uint head = KD_BAND_AT + 2u + 4u * slot;
    const uint rx0 = KD_DESC(head), ry0 = KD_DESC(head + 1u), rx1 = KD_DESC(head + 2u),
               ry1 = KD_DESC(head + 3u);
    if (rx1 <= rx0 || ry1 <= ry0) {
        return float4(0.0f, 1.0f, 1.0f, 1.0f);
    }
    return bands.Load(uint2((rx0 + rx1) / 2u, (ry0 + ry1) / 2u));
}

// The 3D the composition of (x, row) asks for, read before it: the column kd_layer, kd_alpha3d, kd_fine3d and
// kd_moved3d ask for, or kd_pixel_wide's in its wider target; 0 outside the 3D's columns. Read even when the
// composition then has no use for it (a forced blank): one read, wherever it is asked for.
void read3d_once(int x, int row)
{
    uint column;
    bool inside;
    if (KD_DESC(KD_WIDE) != 0u) {
        const uint hofs = KD_DESC(KD_HOFS3D);
        const int target = x + (hofs < 256u ? (int)hofs : (int)hofs - 512);
        column = (uint)target;
        inside = target >= 0 && target < 256 + 2 * (int)KD_DESC(KD_WIDE);
    } else {
        column = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
        inside = column < 256u;
    }
    g_3d_x = column;
    g_3d_row = row;
    g_3d_value = inside && source3d != 0u ? layer3d_read(column, row) : 0u;
}

// Whether a DS dot of the one-screen picture's source (kd_split) composed with only the 3D at it gives 0 at
// every place: the 3D or the backdrop is on top wherever it is looked at, neither of which the source shows.
// Not where the backdrop is a blend's second target: a translucent 3D is then blended over it by its alpha.
bool nothing_shown()
{
    const uint flags = KD_DESC(KD_FLAGS);
    return g_only_3d && !g_place_used && (flags & KDF_SPLIT) != 0u && (flags & KDF_DISPLAY_MASK) == 1u &&
           (flags & KDF_FORCED_BLANK) == 0u && (flags & KDF_BG0_IS_3D) != 0u &&
           (flags & (1u << KDF_BG_ON_SHIFT)) != 0u && KD_DESC(KD_WIDE) == 0u &&
           ((KD_DESC(KD_BLEND) >> 8) & (1u << KD_LAYER_BACKDROP)) == 0u;
}

// The composition is called in one place, whatever the pass: each call is the whole of compose.h inlined.
[numthreads(8, 8, 1)]
void cs_main(uint3 dispatched : SV_DispatchThreadID)
{
    const uint pass = (part >> 24) & 3u;
    // the dispatch covers the screen from this DS dot (only a part of it composed: gfx_render.c one_reads)
    const uint2 origin = uint2(part & 0xfffu, (part >> 12) & 0xfffu) * 8u;
#ifdef KD_GPU2D_SPLIT
    // gpu2d_split (compose2d_split.hlsl): both passes dispatch the dots' grid (compose2d_deko3d.c) --
    // the thread is one DS dot, its scale x scale output pixels placed by the loop in the pixels pass
    const uint2 id = dispatched.xy + origin;
#else
    const uint2 id = dispatched.xy + (pass == PASS_DOTS ? origin : origin * scale);
#endif
    uint c6, verdict = PRE_EACH;
    int x, row;
    if (pass == PASS_DOTS) {
        if (id.x >= width / scale || id.y >= height / scale) {
            return;
        }
        g_fx = 0u;
        g_fy = 0u;
        x = (int)id.x;
        row = (int)id.y;
    } else {
#ifdef KD_GPU2D_SPLIT
        /* gpu2d_split: the thread is one DS dot (id is its dot, the dispatch is the dots' grid).
         * The verdict's read and the 3D's read run once per dot; the place loop pays per output
         * pixel only what varies between the places of the dot -- each place's own sub-pixel
         * samples and merges (compose.h's element fold, kd_hd and the sprite samples). Each place
         * writes its output pixel exactly as the per-pixel compose does (the same order: the
         * corner probe first, then the verdict's, then the colour). */
        bool untouched = false;
        g_fx = 0u;
        g_fy = 0u;
        x = (int)id.x;
        row = (int)id.y;
        if (id.x >= width / scale || id.y >= height / scale) {
            return;
        }
        if (pass == PASS_READ) {
            verdict = pre[uint2((uint)x * 2u, (uint)row)];
            untouched = (verdict & 4u) != 0u; /* its dot left as it was this frame: its pixels composed already */
            verdict &= 3u;
        }
        c6 = verdict == PRE_SAME ? pre[uint2((uint)x * 2u + 1u, (uint)row)] : 0u;
        g_place_used = false;
        g_3d_used = false;
        g_only_3d = false;
        if (!untouched && verdict != PRE_NOTHING && verdict != PRE_SAME) {
            read3d_once(x, row); /* once per dot: the same value at every place */
        }
        for (uint place = 0u; place < scale * scale; ++place) {
            g_fx = place % scale;
            g_fy = place / scale;
            const uint2 pid = uint2(x, row) * scale + uint2(g_fx, g_fy);
            if (((part >> 29) & 1u) != 0u && pid.x >= width - 64u && pid.y >= height - 16u) {
                // B2's on-screen probe (hd_2d_dump), before the verdict as the per-pixel compose has it
                out_screen[pid] = band_echo((pid.x - (width - 64u)) / 16u);
                continue;
            }
            if (untouched) {
                continue;
            }
            if (verdict == PRE_NOTHING) {
                out_screen[pid] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                continue;
            }
            if (verdict != PRE_SAME) {
                c6 = KD_DESC(KD_WIDE) != 0u ? kd_pixel_wide(x, row) : kd_pixel(x, row);
            }
            if ((KD_DESC(KD_FLAGS) & KDF_SPLIT) != 0u) {
                out_screen[pid] = float4((float)(c6 & 255u) / 255.0f, (float)((c6 >> 8) & 255u) / 255.0f,
                                           (float)((c6 >> 16) & 255u) / 255.0f, (float)(c6 >> 24) / 255.0f);
            } else if ((KD_DESC(KD_FLAGS) & KDF_FINE) != 0u) {
                out_screen[pid] = float4((float)(c6 & 255u) / 255.0f, (float)((c6 >> 8) & 255u) / 255.0f,
                                           (float)((c6 >> 16) & 255u) / 255.0f, 1.0f);
            } else {
                out_screen[pid] =
                    float4(channel8(c6 & 63u), channel8((c6 >> 8) & 63u), channel8((c6 >> 16) & 63u), 1.0f);
            }
        }
        return;
#else
        if (id.x >= width || id.y >= height) {
            return;
        }
        g_fx = id.x % scale;
        g_fy = id.y % scale;
        x = (int)(id.x / scale);
        row = (int)(id.y / scale);
        if (((part >> 29) & 1u) != 0u && id.x >= width - 64u && id.y >= height - 16u) {
            // B2's on-screen probe (hd_2d_dump): the out's bottom-right corner, slot 0's square at
            // its left -- band_echo's read of the atlas before anything else composes, so the
            // corner stands whatever the verdicts say about the dot it lies in.
            out_screen[id] = band_echo((id.x - (width - 64u)) / 16u);
            return;
        }
        if (pass == PASS_READ) {
            verdict = pre[uint2((uint)x * 2u, (uint)row)];
            if ((verdict & 4u) != 0u) {
                return; /* its dot left as it was this frame: its pixel composed already */
            }
            verdict &= 3u;
            if (verdict == PRE_NOTHING) {
                out_screen[id] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                return;
            }
        }
#endif
    }
    g_place_used = false;
    g_3d_used = false;
    g_only_3d = false;
    uint bits3d = 0u; // PASS_DOTS: the 3D's alpha and moved bits at the dot, kept with its verdict
    if (pass == PASS_DOTS && ((part >> 27) & 1u) != 0u) {
        /* the 2D as it was when the dot was last composed (compose2d_deko3d.c: the pages, the
         * description and the HD tiles all the same), so of the 3D only its alpha and moved bits
         * can change what the split form composes -- K is the 2D without the 3D, and the picture
         * pass adds the 3D's own colour at its finer place. Those bits the same: the dot's verdict
         * and colour are this frame's already, and bit 2 says its pixels keep what they have.
         * Not under a quad: its element is drawn over the dot's pixels after the composition
         * (write_desc's quads), so they are composed again to give the draw its base -- the count
         * comes as hud_width, the Switch's quads' own (hud3d never set on it). */
        bool quad_here = false;
        for (uint k = 0u; k < hud_width && !quad_here; ++k) {
            const uint at = KD_QUAD_AT + KD_QUAD_HEAD + k * KD_QUAD_WORDS;
            const float ex = asfloat(KD_DESC(at)), ey = asfloat(KD_DESC(at + 1u));
            const float right = asfloat(KD_DESC(at + 2u)), bottom = asfloat(KD_DESC(at + 3u));
            quad_here = (float)id.x + 1.0f > ex && (float)id.x < right &&
                        (float)id.y + 1.0f > ey && (float)id.y < bottom;
        }
        read3d_once(x, row);
        bits3d = (g_3d_value >> 24) & 0x3fu;
        const uint old = pre[uint2(id.x * 2u, id.y)];
        if (!quad_here && ((old >> 8) & 0x3fu) == bits3d) {
            pre[uint2(id.x * 2u, id.y)] = old | 4u;
            return;
        }
        c6 = KD_DESC(KD_WIDE) != 0u ? kd_pixel_wide(x, row) : kd_pixel(x, row);
    } else if (verdict == PRE_SAME) {
        c6 = pre[uint2((uint)x * 2u + 1u, (uint)row)];
    } else {
        read3d_once(x, row);
        bits3d = (g_3d_value >> 24) & 0x3fu;
        c6 = KD_DESC(KD_WIDE) != 0u ? kd_pixel_wide(x, row) : kd_pixel(x, row);
    }
    if (pass == PASS_DOTS) {
        // the 3D at the DS's size (source3d 1) is the same at every place in the dot: composed once too
        pre[uint2(id.x * 2u, id.y)] = (!g_place_used && !g_3d_used ? PRE_SAME
                                      : nothing_shown()                          ? PRE_NOTHING
                                      : !g_place_used && source3d == 1u          ? PRE_SAME
                                                                                 : PRE_EACH)
                                     | (bits3d << 8);
        pre[uint2(id.x * 2u + 1u, id.y)] = c6;
        return;
    }
    if ((KD_DESC(KD_FLAGS) & KDF_SPLIT) != 0u) {
        // the one-screen picture's source: K in 8 bits, its alpha 0 (not shown over
        // the 3D) or 1 + the 3D's factor x 254 (kd_split)
        out_screen[id] = float4((float)(c6 & 255u) / 255.0f, (float)((c6 >> 8) & 255u) / 255.0f,
                                   (float)((c6 >> 16) & 255u) / 255.0f, (float)(c6 >> 24) / 255.0f);
        return;
    }
    if ((KD_DESC(KD_FLAGS) & KDF_FINE) != 0u) {
        out_screen[id] = float4((float)(c6 & 255u) / 255.0f, (float)((c6 >> 8) & 255u) / 255.0f,
                                   (float)((c6 >> 16) & 255u) / 255.0f, 1.0f);
        return;
    }
    out_screen[id] = float4(channel8(c6 & 63u), channel8((c6 >> 8) & 63u), channel8((c6 >> 16) & 63u), 1.0f);
}
