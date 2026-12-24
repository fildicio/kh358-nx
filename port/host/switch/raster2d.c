/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D's step-1 gate (raster2d.h): which of engine B's text BG layers draw as quads this frame.
 * PLAN2's correction applied: the replaced tiles are IN (the fragment samples the HD sheet exactly
 * as compose.h's kd_hd), so hd is no longer a refusal and its census count stays 0 as the proof;
 * the frames the slice still cannot draw -- elements and parts left out, windows, master
 * brightness, blend effects, mosaic, a sprite at or above the layer's priority, anything but a
 * plain text layer -- are refused and counted under their first failing test (the gpu2d_raster
 * gate line, compose2d_deko3d.c): the first hardware run shows how much of real play the slice
 * covers even with gpu2d_raster = off (the gate is evaluated, the draws are not). */
#include "raster2d.h"

#include "../../gfx/frame.h"
#include "../../gfx/elements.h" /* the census's element slots (KE_SLOT's KES_*) */

/* One layer's own first failing test, in the census line's own order (blend, mosaic,
 * sprite-priority, other), or -1 when every test passes. The frame-wide tests (elements, window,
 * brightness) run in khdays_raster2d_layers: they refuse every layer alike. */
static int layer_ref(const uint32_t *desc, uint32_t b)
{
    const uint32_t kind = desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND];
    const uint32_t blend = desc[KD_BLEND];
    const uint32_t prio = (kind >> 8) & 3u;
    if (((blend >> 16) & 3u) != 0u && (blend & (0x101u << b)) != 0u) {
        return KHR2D_REF_BLEND; /* first or second target of the effect (quad_kind checks the first
                                 * only; the second blends under it -- refused either way) */
    }
    if ((kind & KDL_MOSAIC) != 0u) {
        return KHR2D_REF_MOSAIC;
    }
    if ((desc[KD_FLAGS] & KDF_OBJ_ON) != 0u) {
        for (uint32_t i = 0; i < 128u; ++i) {
            const uint32_t size = desc[KD_SPRITES + i * KD_SPRITE_WORDS + KDS_SIZE];
            if ((size & KDS_SHOWN) != 0u && ((size >> KDS_MODE_SHIFT) & 3u) != 2u &&
                ((size >> KDS_PRIO_SHIFT) & 3u) <= prio) {
                return KHR2D_REF_SPRITE; /* at or above the priority the sprite wins the ties
                                          * (kd_top's order); the sprite window's sprites show
                                          * nothing (the window refusal covers their mask) */
            }
        }
    }
    if ((kind & 0xffu) != KDK_TEXT) {
        return KHR2D_REF_OTHER; /* step 1 draws the text BG layers only (engine B's) */
    }
    return -1;
}

int khdays_raster2d_layers(const uint32_t *desc, int out_layers[4], int refused[KHR2D_REF_KINDS])
{
    const uint32_t flags = desc[KD_FLAGS], master = desc[KD_MASTER];
    int order[4], n = 0, taken = 0, block = -1, frame_ref;
    for (int i = 0; i < KHR2D_REF_KINDS; ++i) {
        refused[i] = 0;
    }
    /* the frame's own verdict first, -1: judged per layer below (the census line's order) */
    if ((flags & KDF_ENGINE_B) == 0u || (flags & KDF_DISPLAY_MASK) != 1u || (flags & KDF_FORCED_BLANK) != 0u) {
        frame_ref = KHR2D_REF_OTHER; /* step 1: engine B alone, its layers shown */
    } else if (desc[KD_ELEMENTS] != 0u || desc[KD_LEFT_OUT] != 0u) {
        frame_ref = KHR2D_REF_ELEMENTS; /* the elements (and the cells left out for them) show with the layers */
    } else if (((flags >> KDF_WIN_ON_SHIFT) & 7u) != 0u) {
        frame_ref = KHR2D_REF_WINDOW;
    } else if ((master & 31u) != 0u && ((master >> 14) & 3u) != 0u) {
        frame_ref = KHR2D_REF_BRIGHTNESS;
    } else {
        frame_ref = -1;
    }
    /* the layers the engine shows, in the DS's top-to-bottom order: a lower priority number above,
     * ties the lower slot (quad_kind's "above", kd_top's order) */
    for (int b = 0; b < 4; ++b) {
        const uint32_t kind = desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND];
        int j;
        if (((flags >> (KDF_BG_ON_SHIFT + b)) & 1u) == 0u || (kind & 0xffu) == KDK_NONE) {
            continue; /* shows nothing: no quad of it, and nothing over the layers under it */
        }
        for (j = n; j > 0; --j) {
            const uint32_t above = desc[KD_LAYERS + (uint32_t)order[j - 1] * KD_LAYER_WORDS + KDL_KIND];
            if (((above >> 8) & 3u) < ((kind >> 8) & 3u) ||
                (((above >> 8) & 3u) == ((kind >> 8) & 3u) && order[j - 1] < b)) {
                break;
            }
            order[j] = order[j - 1];
        }
        order[j] = b;
        ++n;
    }
    for (int i = 0; i < n; ++i) {
        const int b = order[i];
        int ref = frame_ref >= 0 ? frame_ref : layer_ref(desc, (uint32_t)b);
        if (ref >= 0 && block < 0) {
            block = ref; /* the topmost failure's own reason: what every layer under it is counted under */
        } else if (ref < 0 && block >= 0) {
            ref = block; /* only the chain broke over it: a quad would paint over the walk above */
        }
        if (ref < 0) {
            out_layers[taken++] = b;
        } else {
            ++refused[ref];
        }
    }
    return taken;
}

/* RASTER2D step 0's census (raster2d.h): the hard features' real use counted per engine frame --
 * the description words are already on the CPU here, so this is a few hundred adds (the test's
 * timing: well under the 0.1 ms a frame that would gate it), and it runs whatever gpu2d_raster
 * is set to. Each counter fires for its own feature and nothing else (raster2d_probe_test.c
 * proves each on synthetic states). */
void khdays_raster2d_census(const uint32_t *desc, const uint32_t *records, KhdaysRaster2dCensus *c)
{
    const uint32_t flags = desc[KD_FLAGS], blend = desc[KD_BLEND];
    int layer_mosaic = 0;

    ++c->frames;
    for (uint32_t b = 0; b < 4u; ++b) {
        const uint32_t kind = desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND];
        if (((flags >> (KDF_BG_ON_SHIFT + b)) & 1u) == 0u || (kind & 0xffu) == KDK_NONE) {
            continue; /* shows nothing: no feature of it to count */
        }
        switch (kind & 0xffu) {
        case KDK_AFFINE:
        case KDK_AFFINE_EXT:
            ++c->affine;
            break;
        case KDK_BITMAP256:
        case KDK_BITMAP_DIRECT:
        case KDK_LARGE_BITMAP:
            ++c->bitmap;
            break;
        default:
            break;
        }
        layer_mosaic |= (kind & KDL_MOSAIC) != 0u;
    }
    if ((flags & KDF_OBJ_ON) != 0u) {
        for (uint32_t i = 0; i < 128u; ++i) {
            const uint32_t size = desc[KD_SPRITES + i * KD_SPRITE_WORDS + KDS_SIZE];
            if ((size & KDS_SHOWN) == 0u) {
                continue;
            }
            if (((size >> KDS_MODE_SHIFT) & 3u) == 1u) {
                ++c->spr_mode1;
            } else if (((size >> KDS_MODE_SHIFT) & 3u) == 2u) {
                ++c->spr_mode2;
            }
        }
    }
    /* the 3-deep chain (section 2's fallback 1): the effect on, and a class that is both a first
     * and a second target -- a blended pixel whose layer1 is itself blended by a layer under it */
    if (((blend >> 16) & 3u) != 0u && ((blend & 0x3fu) & ((blend >> 8) & 0x3fu)) != 0u) {
        ++c->chain;
    }
    /* the 3D layer's own blend frames (BLDCNT's bit 0 of either set is BG0, the 3D's layer) */
    if ((flags & KDF_BG0_IS_3D) != 0u && ((blend >> 16) & 3u) != 0u &&
        (((blend & 0x3fu) | ((blend >> 8) & 0x3fu)) & 1u) != 0u) {
        ++c->blend3d;
    }
    for (uint32_t w = 0; w < 3u; ++w) {
        c->windows[w] += (flags >> (KDF_WIN_ON_SHIFT + w)) & 1u;
    }
    if (desc[KD_MOSAIC] != 0u && layer_mosaic) {
        ++c->mosaic; /* the register set AND a shown layer asking for it */
    }
    for (uint32_t e = 0; e < desc[KD_ELEMENTS]; ++e) {
        const uint32_t slot = records[e * KE_WORDS + KE_SLOT];
        const uint32_t at = (slot & KES_SPRITES) != 0u ? 4u + (slot & KES_NUMBER_MASK) : (slot & KES_NUMBER_MASK);
        ++c->elements[at];
    }
}
