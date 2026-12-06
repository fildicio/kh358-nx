// gl2d_stack — the gl2d backend's stack pass (the SwitchGL migration's Step 2, the deko3d side):
// ONE compute thread an output pixel, compose.h's own assembly over the per-thing draws' TARGETS --
// the layers' four and the sprites' three (render2d.h's target contract) -- exactly as the gated
// offline model replays it (eval_stack.c's gl2d_eval_stack_pixel, whose gate against the emulator's
// kd_pixel PASSED): the display forms (offwhite/blank, the VRAM bank, the main-memory one), the
// cached one 3D read (read3d_once), kd_mask (the windows), kd_through (the see-through with and
// without mix), kd_compose (the BLDCNT blend/brighten/darken), the one-screen split form with its
// mix, and the master brightness. The element folds are compiled out (compose.h's KD_NO_ELEMENTS):
// a frame with elements is the hd_2d_gl coverage check's compute fallback.
//
// The instantiation is eval_stack.c's own macro set (the memories' and palettes' macros all read 0:
// the assembly never walks them -- the targets already are), with the per-thing samples replaced by
// the target reads. Built through the documented chain (build_shaders.py -> gen-switch-compute.py,
// whose exact-idiv pass makes uam's integer divisions exact -> the Docker build's uam).
#include "../gfx/frame.h"

ByteAddressBuffer desc : register(t0, space0);     // the engine's frame description, whole
ByteAddressBuffer layer3d_mem : register(t1, space0); // the 3D layer's image, 256 x 192 words
ByteAddressBuffer vram_mem : register(t2, space0);   // the bank a display-2 screen shows
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> layer_tex0 : register(u1, space1); // the shown layers'
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> layer_tex1 : register(u2, space1); // targets, at N
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> layer_tex2 : register(u3, space1);
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> layer_tex3 : register(u4, space1);
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> spr_colour : register(u5, space1); // the sprites' two
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> spr_meta : register(u6, space1);   // (render2d.h)
[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> el_fold : register(u7, space1); // the elements' fold
/* atlas, eight blocks 256N x 192N stacked: 0-3 the BG slots' folds (premultiplied colour, the
   coverage in A), 4-7 the sprite priorities' (the topmost element whole, its semi bit as A 254) */

[[vk::image_format("rgba8")]] RWTexture2D<unorm float4> out_screen : register(u0, space1);

cbuffer Params : register(b0, space2) {
    uint scale;    // N, the output pixels a DS dot spans
    uint source3d; // 1: engine A's layer3d image, 0: none
}

static uint g_fx, g_fy; // the output pixel's place inside its DS pixel
static uint g_3d_x, g_3d_value; // the 3D read once before the composition (read3d_once)
static int g_3d_row;

#define KD_FN
#define KD_VOID void
#define KD_PLACE_USED()
#define KD_STACK_SEEN(color, spr)
#define KD_DESC(i) desc.Load((i) * 4u)
/* the assembly never walks the memories: the targets already are (eval_stack.c's own set) */
#define KD_BG8(a) (0u * (uint)(a))
#define KD_BG16(a) (0u * (uint)(a))
#define KD_OBJ8(a) (0u * (uint)(a))
#define KD_OBJ16(a) (0u * (uint)(a))
#define KD_BGEXT16(a) (0u * (uint)(a))
#define KD_OBJEXT16(a) (0u * (uint)(a))
#define KD_PAL16(i) (0u * (uint)(i))
#define KD_VRAM16(a) ((vram_mem.Load((a) & ~3u) >> (((a) & 3u) * 8u)) & 0xffffu)
#define KD_3D(x, row) layer3d_at((x), (row))
#define KD_3D_KNOWN (source3d != 0u)
#define KD_HD_BG(u) (0u * (u))
#define KD_HD_OBJ(u) (0u * (u))
#define KD_HD_FIRST(id) (0u * (uint)(id))
#define KD_HD_WIDTH(id) (0u * (uint)(id))
#define KD_HD_HEIGHT(id) (0u * (uint)(id))
#define KD_HD_INFO(id) (0u * (uint)(id))
#define KD_HD_TEXEL(i) (0u * (uint)(i))
#define KD_SUB_X (((float)g_fx + 0.5f) / (float)scale)
#define KD_SUB_Y (((float)g_fy + 0.5f) / (float)scale)
#define KD_PIXEL (1.0f / (float)scale)
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
/* compose.h's own element WALK stays compiled out: the folds are the raster's targets (the atlas
 * at u7, element_layer/element_sprites below), the frames WITH elements the very ones this path
 * exists for (the field's HUD) */
#define KD_NO_ELEMENTS
#define KD_ELEMENT(i) (0u * (uint)(i))
#define KD_EL_TEXEL(image, i) (0u * (uint)(i))
#define KD_ASFLOAT(u) asfloat(u)
#define KD_LEFT_AT (0)
#define KD_LEFT_OUT_CELL(c) (0u * (uint)(c))
#define KD_LEFT_OUT_OBJ(i) (0u * (uint)(i))
#define KD_LOWEST_BIT(b) firstbitlow(b)

/* The 3D at (x, row) as the assembly asks for it: the one read (eval_stack.c's read3d_once), the
 * wide screen's columns as its own. compose.h's KD_3D macro needs it before the include. */
uint layer3d_at(uint x, int row)
{
    return x == g_3d_x && row == g_3d_row ? g_3d_value : 0u;
}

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
    g_3d_value = inside && source3d != 0u ? layer3d_mem.Load((uint)row * 1024u + column * 4u) : 0u;
}

/* A byte out of a target's unorm channel: what the fragment wrote, round(v x 255) back. */
uint byte_of(float v)
{
    return (uint)(v * 255.0f + 0.5f);
}

#include "../gfx/compose.h"

float channel8(uint c6)
{
    return (float)((c6 << 2) | (c6 >> 4)) / 255.0f; // as to_rgb888
}

/* The kd colour word a target's texel holds (render2d.h's contract): R, G, B the word's 8-bit RGB,
 * A its seen (0-127) in bits 0-6 with bit 7 the PRESENT flag -- a colour drew here; an all-zero
 * texel is the clear, and a black palette entry is neither. An HD word with seen is rebuilt exact;
 * an HD word with seen 0 comes back as the pal word of its own rgb, which the assembly treats the
 * same (fully shown, this rgb, nothing under it). */
uint word_of(float4 t)
{
    const uint r8 = byte_of(t.x), g8 = byte_of(t.y), b8 = byte_of(t.z), a = byte_of(t.w);
    if ((a & 0x80u) == 0u) {
        return 0u; /* the clear: none */
    }
    if ((a & 0x7fu) != 0u) {
        return KD_HD | ((a & 0x7fu) << 24) | r8 | (g8 << 8) | (b8 << 16);
    }
    /* a DS word's 15 bits are the expanded bytes' own: byte >> 3 is the 5-bit channel back */
    return KD_OPAQUE | (r8 >> 3) | ((g8 >> 3) << 5) | ((b8 >> 3) << 10);
}

/* Layer b's own colour at this output pixel: the 3D layer's path the compose's own (its cached one
 * read), every other kind the target's word (eval_stack.c's ex_layer_color, the samples the
 * targets now are). */
uint layer_color(int b, int x, int row, uint px, uint py)
{
    const uint base = KD_LAYERS + (uint)b * KD_LAYER_WORDS;
    const uint kind = KD_DESC(base + KDL_KIND);
    const uint k = kind & 0xffu;
    if (k == KDK_NONE) {
        return 0u;
    }
    if (k == KDK_3D) {
        const uint sx = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
        uint p;
        if (sx >= 256u) {
            return 0u;
        }
        p = layer3d_at(sx, row);
        if (((p >> 24) & 31u) == 0u) {
            return 0u;
        }
        return KD_OPAQUE | ((p >> 1) & 31u) | (((p >> 9) & 31u) << 5) | (((p >> 17) & 31u) << 10);
    }
    switch (b) {
    case 0:
        return word_of(layer_tex0[uint2(px, py)]);
    case 1:
        return word_of(layer_tex1[uint2(px, py)]);
    case 2:
        return word_of(layer_tex2[uint2(px, py)]);
    default:
        return word_of(layer_tex3[uint2(px, py)]);
    }
}

/* The sprites' own answer at this output pixel, the three targets as the depth test has left them
 * (the selection itself was the raster's: D24 LESS at (prio x 128 + oam) / 512). */
KdSprite sprite_at(uint px, uint py)
{
    KdSprite spr;
    const float4 c = spr_colour[uint2(px, py)];
    const float4 m = spr_meta[uint2(px, py)];
    const uint r8 = byte_of(c.x), g8 = byte_of(c.y), b8 = byte_of(c.z), seen = byte_of(c.w) & 0x7fu;
    const uint prio = byte_of(m.x), mode = byte_of(m.y), hd = byte_of(m.z);
    const uint window = byte_of(m.w) != 0u ? 1u : 0u; /* the window pass's own bit (meta's A) */
    if ((byte_of(c.w) & 0x80u) == 0u) {
        spr.color = 0u; /* the clear: nothing of the sprites shows here (the present bit, for a
                          black DS sprite is a colour too) */
    } else if (hd != 0u) {
        spr.color = KD_HD | (seen << 24) | r8 | (g8 << 8) | (b8 << 16);
    } else {
        spr.color = KD_OPAQUE | (r8 >> 3) | ((g8 >> 3) << 5) | ((b8 >> 3) << 10);
    }
    spr.prio = prio;
    spr.mode = mode;
    spr.window = window;
    return spr;
}

/* Layer b's element fold at this output pixel, the atlas's b-th block read as eval_element.c's own
 * end: the block holds the fold's premultiplied colour and its coverage (an indexed element drew
 * its whole cover, so A 255 means nothing under it can show); A below that folds the layer's own
 * colour in (the eval's under = base) or leaves the elements alone with how much shows through. */
uint element_layer(int b, uint px, uint py, uint base)
{
    const float4 t = el_fold[uint2(px, py + (uint)b * 192u * scale)];
    const uint r = byte_of(t.x), g = byte_of(t.y), bl = byte_of(t.z), a = byte_of(t.w);
    float through;
    if (a == 0u) {
        return base; /* nothing of the slot's elements at this place */
    }
    if (a >= 255u) {
        return KD_HD | r | (g << 8) | (bl << 16); /* fully covered: the fold's colour whole */
    }
    through = 1.0f - (float)a / 255.0f;
    if (kd_shown(base) != 0u) {
        /* the layer's own colour under them (the eval's under = base) */
        const uint u8 = kd_rgb8(base);
        return KD_HD | (uint)(r + through * (float)(u8 & 255u) + 0.5f) |
               ((uint)(g + through * (float)((u8 >> 8) & 255u) + 0.5f) << 8) |
               ((uint)(bl + through * (float)((u8 >> 16) & 255u) + 0.5f) << 16);
    }
    {
        /* nothing under them: their own colour, and how much shows through */
        const float k = 1.0f / (1.0f - through);
        uint seen = (uint)(through * 127.0f + 0.5f);
        seen = seen < 1u ? 0u : seen > 127u ? 127u : seen;
        return KD_HD | (seen << 24) | (uint)(r * k + 0.5f) | ((uint)(g * k + 0.5f) << 8) |
               ((uint)(bl * k + 0.5f) << 16);
    }
}

/* The elements that take the sprites' slots at this output pixel (eval_element.c's own answer):
 * the priorities' blocks read smallest first -- kd_top's own order -- the first with content and a
 * priority the sprite does not outrank wins whole (the fold is all-or-nothing), its own semi bit
 * the block's A carries as 254. */
KdSprite element_sprites(KdSprite spr, uint px, uint py)
{
    const int top = kd_shown(spr.color) != 0u ? (int)spr.prio : 3;
    for (int p = 0; p <= top; ++p) {
        const float4 t = el_fold[uint2(px, py + (4u + (uint)p) * 192u * scale)];
        const uint a = byte_of(t.w);
        if (a == 0u) {
            continue;
        }
        spr.color = KD_HD | byte_of(t.x) | (byte_of(t.y) << 8) | (byte_of(t.z) << 16);
        spr.prio = (uint)p;
        spr.mode = a == 254u ? 1u : 0u;
        return spr;
    }
    return spr;
}

[numthreads(8, 8, 1)]
void cs_main(uint3 dispatched : SV_DispatchThreadID)
{
    const uint px = dispatched.x, py = dispatched.y;
    const uint w = 256u * scale, h = 192u * scale;
    if (px >= w || py >= h) {
        return;
    }
    const int x = (int)(px / scale), row = (int)(py / scale);
    g_fx = px % scale;
    g_fy = py % scale;
    const uint flags = KD_DESC(KD_FLAGS);
    const uint display = flags & KDF_DISPLAY_MASK;
    const uint fine = flags & KDF_FINE;
    uint result;

    if (display == 0u || (display == 1u && (flags & KDF_FORCED_BLANK) != 0u)) {
        if ((flags & KDF_SPLIT) != 0u) {
            out_screen[uint2(px, py)] = float4(1.0f, 1.0f, 1.0f, 0.0f); // white, nothing of the 3D
            return;
        }
        out_screen[uint2(px, py)] = float4(fine != 0u ? 1.0f : channel8(63u), fine != 0u ? 1.0f : channel8(63u),
                                           fine != 0u ? 1.0f : channel8(63u), 1.0f);
        return;
    }
    if (display == 2u) {
        result = KD_VRAM16((uint)(row * 256 + x) * 2u) & 0x7fffu;
        if ((flags & KDF_SPLIT) != 0u) {
            result = kd_fine(result) | 0x01000000u;
            out_screen[uint2(px, py)] = float4((float)(result & 255u) / 255.0f,
                                               (float)((result >> 8) & 255u) / 255.0f,
                                               (float)((result >> 16) & 255u) / 255.0f,
                                               1.0f / 255.0f);
            return;
        }
        if (fine != 0u) {
            result = kd_bright8(kd_fine(result), KD_DESC(KD_MASTER));
            out_screen[uint2(px, py)] = float4((float)(result & 255u) / 255.0f,
                                               (float)((result >> 8) & 255u) / 255.0f,
                                               (float)((result >> 16) & 255u) / 255.0f, 1.0f);
            return;
        }
        result = kd_bright(result, KD_DESC(KD_MASTER));
        out_screen[uint2(px, py)] = float4(channel8(result & 63u), channel8((result >> 8) & 63u),
                                           channel8((result >> 16) & 63u), 1.0f);
        return;
    }
    if (display == 3u) {
        if ((flags & KDF_SPLIT) != 0u) {
            out_screen[uint2(px, py)] = float4(0.0f, 0.0f, 0.0f, 1.0f / 255.0f); // 0x01000000
            return;
        }
        result = fine != 0u ? kd_bright8(0u, KD_DESC(KD_MASTER)) : kd_bright(0u, KD_DESC(KD_MASTER));
        out_screen[uint2(px, py)] = float4(channel8(result & 63u), channel8((result >> 8) & 63u),
                                           channel8((result >> 16) & 63u), 1.0f);
        return;
    }
    {
        /* the frame's own things, the targets as the draws left them */
        uint color[4];
        KdSprite spr;
        uint alpha3d, fine3d, under[4];
        KdSprite spr_under;
        float t = 1.0f;
        uint mask;
        int through, b;

        read3d_once(x, row);
        for (b = 0; b < 4; ++b) {
            color[b] = (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) != 0u ? layer_color(b, x, row, px, py) : 0u;
        }
        if ((flags & KDF_OBJ_ON) != 0u) {
            spr = sprite_at(px, py);
        } else {
            spr = kd_no_sprite();
        }
        if (KD_DESC(KD_ELEMENTS) != 0u) {
            /* the elements' folds, the atlas's blocks (eval_stack.c's own places): the layers'
             * slots first, then the sprites' -- the frame's elements drew them all */
            for (b = 0; b < 4; ++b) {
                if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) != 0u) {
                    color[b] = element_layer(b, px, py, color[b]);
                }
            }
            if ((flags & KDF_OBJ_ON) != 0u) {
                spr = element_sprites(spr, px, py);
            }
        }
        mask = kd_mask(x, row, spr.window);
        through = kd_through(color, spr, mask);
        alpha3d = (flags & KDF_BG0_IS_3D) != 0u ? kd_alpha3d(x, row) : 31u;
        fine3d = fine != 0u && (flags & KDF_BG0_IS_3D) != 0u ? kd_fine3d(x, row) : 0u;
        for (b = 0; b < 4; ++b) {
            under[b] = color[b];
        }
        spr_under = spr;
        if (through >= 0) {
            if (through == (int)KD_LAYER_SPRITE) {
                t = kd_through_alpha(spr.color);
                spr_under.color = 0u;
            } else {
                t = kd_through_alpha(color[through]);
                under[through] = 0u;
            }
        }
        if ((flags & KDF_SPLIT) != 0u) {
            uint with[4];
            for (b = 0; b < 4; ++b) {
                with[b] = color[b];
            }
            result = kd_split(with, spr, mask, x, row);
            if (through >= 0) {
                result = kd_mix_split(result, kd_split(under, spr_under, mask, x, row), t);
            }
            /* K in bits 0-23, its alpha 0 (not shown over the 3D) or 1 + F x 254 (kd_split) */
            out_screen[uint2(px, py)] = float4((float)(result & 255u) / 255.0f,
                                               (float)((result >> 8) & 255u) / 255.0f,
                                               (float)((result >> 16) & 255u) / 255.0f,
                                               (float)(result >> 24) / 255.0f);
            return;
        }
        result = kd_compose(color, spr, mask, alpha3d, fine3d);
        if (through >= 0) {
            const uint below = kd_compose(under, spr_under, mask, alpha3d, fine3d);
            result = fine != 0u ? kd_mix8(result, below, t) : kd_mix5(result, below, t);
        }
    }
    result = fine != 0u ? kd_bright8(result, KD_DESC(KD_MASTER)) : kd_bright(result, KD_DESC(KD_MASTER));
    if (fine != 0u) {
        out_screen[uint2(px, py)] = float4((float)(result & 255u) / 255.0f, (float)((result >> 8) & 255u) / 255.0f,
                                           (float)((result >> 16) & 255u) / 255.0f, 1.0f);
    } else {
        out_screen[uint2(px, py)] = float4(channel8(result & 63u), channel8((result >> 8) & 63u),
                                           channel8((result >> 16) & 63u), 1.0f);
    }
}
