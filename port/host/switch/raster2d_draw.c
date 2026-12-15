/* RASTER2D: the single-target 2D raster's gate and draw list (raster2d_draw.h). Plain C, no GPU: the Switch's
 * compose2d_deko3d.c builds an engine's quads with it, and tools/tests/raster2d_test.c rasterizes the same list on
 * the CPU (khdays_r2d_shade, the fragment's twin) against compose_host.c's kd_pixel to prove the picture. */
#include "raster2d_draw.h"

#include <string.h>

#include "../../gfx/frame.h"

const char *const khdays_r2d_reason_name[KHR2D_FB_KINDS] = {"engine", "elements", "effect", "layer", "sprite", "hd", "bounds"};

#define FAIL(r) (-((int)(r) + 1))

static uint32_t rd32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

/* the memory read the compose does: kd_bg16 / kd_obj16 (masked, even), after the up-front size check */
static uint32_t rd16(const uint8_t *mem, uint32_t at, uint32_t mask)
{
    const uint32_t a = at & mask & ~1u;
    return (uint32_t)mem[a] | ((uint32_t)mem[a + 1u] << 8);
}

static int emit(KhR2dInstance *out, uint32_t cap, uint32_t *n, int32_t sx, int32_t sy, uint32_t at, uint32_t flags)
{
    KhR2dInstance *q;
    if (*n >= cap) {
        return 0;
    }
    q = &out[*n];
    q->sx = (uint32_t)(sx + (int32_t)KHR2D_BIAS);
    q->sy = (uint32_t)(sy + (int32_t)KHR2D_BIAS);
    q->at = at;
    q->flags = flags;
    ++*n;
    return 1;
}

static int pow2_in(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v >= lo && v <= hi && (v & (v - 1u)) == 0u;
}

int khdays_r2d_build(const uint32_t *desc, const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                     KhR2dInstance *out, uint32_t cap, uint32_t params[KHR2D_PARAM_WORDS])
{
    const uint32_t flags = desc[KD_FLAGS];
    const int engine_b = (flags & KDF_ENGINE_B) != 0u;
    const uint32_t bgmask = engine_b ? 0x1ffffu : 0x7ffffu, objmask = engine_b ? 0x1ffffu : 0x3ffffu;
    const uint32_t hd_bg = engine_b ? 0x8000u : 0x20000u, hd_obj = engine_b ? 0x8000u : 0x10000u;
    uint32_t n = 0u, mode_scan;
    uint32_t order[4], prio_of[4], shown = 0u;
    int p, i;

    if ((flags & KDF_SPLIT) == 0u || (flags & KDF_DISPLAY_MASK) != 1u || (flags & KDF_FORCED_BLANK) != 0u ||
        (flags & KDF_BG0_IS_3D) != 0u || desc[KD_WIDE] != 0u) {
        return FAIL(KHR2D_FB_ENGINE);
    }
    if (desc[KD_ELEMENTS] != 0u || desc[KD_LEFT_OUT] != 0u) {
        return FAIL(KHR2D_FB_ELEMENTS);
    }
#ifndef R2D_SABOTAGE_BLEND /* the sabotage: a colour effect drawn as if there were none (the blend factor lost) */
    if (((desc[KD_BLEND] >> 16) & 3u) != 0u) {
        return FAIL(KHR2D_FB_EFFECT);
    }
#endif
    /* every read below is inside these sizes: the masks bound the memories, the HD maps sit at hd_bg / hd_obj words */
    if (bg_bytes < (size_t)bgmask + 1u || obj_bytes < (size_t)objmask + 1u ||
        bg_bytes < ((size_t)hd_bg + (bgmask >> 5) + 1u) * 4u || obj_bytes < ((size_t)hd_obj + (objmask >> 5) + 1u) * 4u) {
        return FAIL(KHR2D_FB_BOUNDS);
    }
    /* the layers: shown ones in kd_compose's order, which is priority then layer number; the draw takes them reversed */
    for (i = 0; i < 4; ++i) {
        const uint32_t kind = desc[KD_LAYERS + (uint32_t)i * KD_LAYER_WORDS + KDL_KIND];
        if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint32_t)i))) == 0u || (kind & 0xffu) == KDK_NONE) {
            continue;
        }
        if ((kind & 0xffu) != KDK_TEXT || (kind & KDL_MOSAIC) != 0u) {
            return FAIL(KHR2D_FB_LAYER);
        }
        if (!pow2_in(desc[KD_LAYERS + (uint32_t)i * KD_LAYER_WORDS + KDL_WIDTH], 8u, 1024u) ||
            !pow2_in(desc[KD_LAYERS + (uint32_t)i * KD_LAYER_WORDS + KDL_HEIGHT], 8u, 1024u)) {
            return FAIL(KHR2D_FB_LAYER);
        }
        order[shown] = (uint32_t)i;
        prio_of[shown] = (kind >> 8) & 3u;
        ++shown;
    }
    /* the sprites: every shown one must be a plain one, wherever it is (a mode-1 sprite blends, a mode-2 one is the
     * window): checked before anything is drawn */
    if ((flags & KDF_OBJ_ON) != 0u) {
        for (mode_scan = 0u; mode_scan < 128u; ++mode_scan) {
            const uint32_t sb = KD_SPRITES + mode_scan * KD_SPRITE_WORDS, size = desc[sb + KDS_SIZE];
            const uint32_t w = size & 0xffu, h = (size >> 8) & 0xffu, box = desc[sb + KDS_BOX];
            if ((size & KDS_SHOWN) == 0u) {
                continue;
            }
            if (((size >> KDS_MODE_SHIFT) & 3u) != 0u || (size & KDS_AFFINE) != 0u || w < 8u || w > 64u || h < 8u ||
                h > 64u || (w & 7u) != 0u || (h & 7u) != 0u || ((box >> 8) & 0xffu) != w || ((box >> 16) & 0xffu) != h) {
                return FAIL(KHR2D_FB_SPRITE);
            }
        }
    }
    /* the quads, back to front: priority 3 down to 0; within one, the layers 3 down to 0 and then its sprites,
     * the highest OAM index first (the lowest wins a tie) */
#ifdef R2D_SABOTAGE_PRIORITY /* the sabotage: the priorities drawn the wrong way round */
    for (p = 0; p <= 3; ++p) {
#else
    for (p = 3; p >= 0; --p) {
#endif
        int k;
        for (k = 3; k >= 0; --k) {
            uint32_t s;
            for (s = 0u; s < shown; ++s) {
                const uint32_t b = order[s];
                if (b != (uint32_t)k || prio_of[s] != (uint32_t)p) {
                    continue;
                }
                {
                    const uint32_t base = KD_LAYERS + b * KD_LAYER_WORDS, kind = desc[base + KDL_KIND];
                    const uint32_t w = desc[base + KDL_WIDTH], h = desc[base + KDL_HEIGHT];
                    const uint32_t hofs = desc[base + KDL_HOFS] & (w - 1u), vofs = desc[base + KDL_VOFS] & (h - 1u);
                    const uint32_t chars = desc[base + KDL_CHARS], map = desc[base + KDL_MAP];
                    const uint32_t c256 = (kind & KDL_256COLOURS) != 0u, slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
                    uint32_t i0, j0;
                    for (j0 = 0u; j0 < 25u; ++j0) {
                        for (i0 = 0u; i0 < 33u; ++i0) {
                            const int32_t sx = (int32_t)(i0 * 8u) - (int32_t)(hofs & 7u);
                            const int32_t sy = (int32_t)(j0 * 8u) - (int32_t)(vofs & 7u);
                            const uint32_t sxs = (((hofs >> 3) + i0) & (w / 8u - 1u)) * 8u;
                            const uint32_t sys = (((vofs >> 3) + j0) & (h / 8u - 1u)) * 8u;
                            uint32_t screen, entry, tile, at, f, hd;
                            if (sx >= 256 || sy >= 192) {
                                continue;
                            }
                            screen = map + (sys >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((sys >> 3) & 31u) * 64u;
                            entry = rd16(bg, screen + (sxs >> 8) * 0x800u + ((sxs >> 3) & 31u) * 2u, bgmask);
                            tile = entry & 0x3ffu;
                            at = (chars + tile * (c256 ? 64u : 32u)) & bgmask;
                            hd = rd32(bg + ((size_t)hd_bg + (at >> 5)) * 4u);
                            if (hd != 0u) {
                                return FAIL(KHR2D_FB_HD);
                            }
                            f = (c256 ? KHR2D_F_256 : 0u) | ((entry & 0x400u) != 0u ? KHR2D_F_HFLIP : 0u) |
                                ((entry & 0x800u) != 0u ? KHR2D_F_VFLIP : 0u) | (b << KHR2D_LAYER_SHIFT);
                            if (c256 && slot != 0u) {
                                f |= (KHR2D_PM_BGEXT << KHR2D_PM_SHIFT) |
                                     (((slot - 1u) * 0x2000u + (entry >> 12) * 512u) << KHR2D_PARAM_SHIFT);
                            } else if (!c256) {
                                f |= (entry >> 12) * 16u << KHR2D_PARAM_SHIFT;
                            }
                            if (!emit(out, cap, &n, sx, sy, at, f)) {
                                return FAIL(KHR2D_FB_BOUNDS);
                            }
                        }
                    }
                }
            }
        }
        if ((flags & KDF_OBJ_ON) != 0u) {
            for (i = 127; i >= 0; --i) {
                const uint32_t sb = KD_SPRITES + (uint32_t)i * KD_SPRITE_WORDS, size = desc[sb + KDS_SIZE];
                const uint32_t tile_word = desc[sb + KDS_TILE], box = desc[sb + KDS_BOX];
                const uint32_t w = size & 0xffu, h = (size >> 8) & 0xffu, wt = w / 8u, ht = h / 8u;
                const uint32_t c256 = (size & KDS_256COLOURS) != 0u, tile = tile_word & 0x3ffu, pal = (tile_word >> 12) & 15u;
                const uint32_t o = desc[KD_OBJ], step = (o >> KDO_TILE_STEP_SHIFT) & 3u, y0 = box & 0xffu;
                const int64_t x0 = (int32_t)desc[sb + KDS_X];
                uint32_t tu, tv;
                if ((size & KDS_SHOWN) == 0u || (uint32_t)((size >> KDS_PRIO_SHIFT) & 3u) != (uint32_t)p) {
                    continue;
                }
                for (tv = 0u; tv < ht; ++tv) {
                    for (tu = 0u; tu < wt; ++tu) {
                        const int64_t sx = x0 + (int64_t)tu * 8;
                        const uint32_t yy = (y0 + tv * 8u) & 255u;
                        const uint32_t uu = (size & KDS_HFLIP) != 0u ? wt - 1u - tu : tu;
                        const uint32_t vv = (size & KDS_VFLIP) != 0u ? ht - 1u - tv : tv;
                        uint32_t addr, at, f;
                        int copy;
                        if (sx + 8 <= 0 || sx >= 256) {
                            continue;
                        }
                        if ((o & KDO_TILE_1D) != 0u) {
                            addr = tile * (32u << step) + (vv * wt + uu) * (c256 ? 64u : 32u);
                        } else if (c256) {
                            addr = (tile & ~1u) * 32u + vv * 1024u + uu * 64u;
                        } else {
                            addr = tile * 32u + vv * 1024u + uu * 32u;
                        }
                        at = addr & objmask;
                        if (rd32(obj + ((size_t)hd_obj + (at >> 5)) * 4u) != 0u) {
                            return FAIL(KHR2D_FB_HD);
                        }
                        f = KHR2D_F_OBJ | (c256 ? KHR2D_F_256 : 0u) | ((size & KDS_HFLIP) != 0u ? KHR2D_F_HFLIP : 0u) |
                            ((size & KDS_VFLIP) != 0u ? KHR2D_F_VFLIP : 0u) | (4u << KHR2D_LAYER_SHIFT);
                        if (c256 && (o & KDO_OBJ_EXT_PAL) != 0u) {
                            f |= (KHR2D_PM_OBJEXT << KHR2D_PM_SHIFT) | ((pal * 512u) << KHR2D_PARAM_SHIFT);
                        } else {
                            f |= (c256 ? 256u : 256u + pal * 16u) << KHR2D_PARAM_SHIFT;
                        }
                        /* a sprite's rows wrap at 256: a tile that straddles the end is drawn again above the screen */
                        for (copy = 0; copy < 2; ++copy) {
                            const int32_t sy = copy == 0 ? (int32_t)yy : (int32_t)yy - 256;
                            if (sy + 8 <= 0 || sy >= 192) {
                                continue;
                            }
                            if (!emit(out, cap, &n, (int32_t)sx, sy, at, f)) {
                                return FAIL(KHR2D_FB_BOUNDS);
                            }
                        }
                    }
                }
            }
        }
    }
    params[0] = bgmask;
    params[1] = objmask;
    params[2] = KHDAYS_DESC_WORDS;
#ifdef R2D_SABOTAGE_WINDOW /* the sabotage: the windows ignored */
    params[3] = 0u;
#else
    params[3] = (flags >> KDF_WIN_ON_SHIFT) & 7u;
#endif
    params[4] = desc[KD_WININ];
    params[5] = desc[KD_WINOUT];
    params[6] = desc[KD_WIN0X];
    params[7] = desc[KD_WIN1X];
    for (i = 0; i < 12; ++i) {
        params[8 + i] = desc[KD_WINY + (uint32_t)i];
    }
    return (int)n;
}

/* kd_window_x / kd_window_y / kd_mask's window part (compose.h), on the params page */
static uint32_t win_x(uint32_t win, int x)
{
    uint32_t x1, x2;
    if ((win & KDW_NONE) != 0u) {
        return 0u;
    }
    x1 = win & 0x1ffu;
    x2 = (win >> 16) & 0x1ffu;
    if ((win & KDW_WRAPS) != 0u) {
        return ((uint32_t)x >= x1 || (uint32_t)x < x2) ? 1u : 0u;
    }
    return ((uint32_t)x >= x1 && (uint32_t)x < x2) ? 1u : 0u;
}

uint32_t khdays_r2d_shade(const KhR2dInstance *in, int tx, int ty, int dot_x, int dot_y, const uint32_t params[KHR2D_PARAM_WORDS],
                          const uint32_t *desc, const uint8_t *bg, const uint8_t *obj, const uint8_t *bgext,
                          const uint8_t *objext)
{
    const uint32_t f = in->flags, windows = params[3];
    const uint8_t *const mem = (f & KHR2D_F_OBJ) != 0u ? obj : bg;
    const uint32_t mmask = (f & KHR2D_F_OBJ) != 0u ? params[1] : params[0];
#ifdef R2D_SABOTAGE_FLIP /* the sabotage: the horizontal flip ignored */
    const uint32_t px = (uint32_t)tx;
#else
    const uint32_t px = (f & KHR2D_F_HFLIP) != 0u ? 7u - (uint32_t)tx : (uint32_t)tx;
#endif
    const uint32_t py = (f & KHR2D_F_VFLIP) != 0u ? 7u - (uint32_t)ty : (uint32_t)ty;
    const uint32_t pm = (f >> KHR2D_PM_SHIFT) & 3u, param = f >> KHR2D_PARAM_SHIFT;
    uint32_t index, col, a, r, g, b;
    if (tx < 0 || tx > 7 || ty < 0 || ty > 7 || dot_y < 0 || dot_y > 191) {
        return 0u;
    }
    if (windows != 0u) {
        uint32_t mask = params[5] & 0x3fu;
        if ((windows & 2u) != 0u && ((params[8 + 6 + (uint32_t)dot_y / 32u] >> ((uint32_t)dot_y & 31u)) & 1u) != 0u &&
            win_x(params[7], dot_x) != 0u) {
            mask = (params[4] >> 8) & 0x3fu;
        }
        if ((windows & 1u) != 0u && ((params[8 + (uint32_t)dot_y / 32u] >> ((uint32_t)dot_y & 31u)) & 1u) != 0u &&
            win_x(params[6], dot_x) != 0u) {
            mask = params[4] & 0x3fu;
        }
        if (((mask >> ((f >> KHR2D_LAYER_SHIFT) & 7u)) & 1u) == 0u) {
            return 0u;
        }
    }
    if ((f & KHR2D_F_256) != 0u) {
        index = mem[(in->at + py * 8u + px) & mmask];
    } else {
        const uint32_t pair = mem[(in->at + py * 4u + (px >> 1)) & mmask];
        index = (px & 1u) != 0u ? pair >> 4 : pair & 15u;
    }
    if (index == 0u) {
        return 0u;
    }
    if (pm == KHR2D_PM_BGEXT) {
        a = (param + index * 2u) & 0x7ffeu;
        col = (uint32_t)bgext[a] | ((uint32_t)bgext[a + 1u] << 8);
    } else if (pm == KHR2D_PM_OBJEXT) {
        a = (param + index * 2u) & 0x1ffeu;
        col = (uint32_t)objext[a] | ((uint32_t)objext[a + 1u] << 8);
    } else {
        const uint32_t i = param + index;
        col = (desc[params[2] + (i >> 1)] >> ((i & 1u) * 16u)) & 0xffffu;
    }
    col &= 0x7fffu;
    r = col & 31u;
    g = (col >> 5) & 31u;
    b = (col >> 10) & 31u;
#ifdef R2D_SABOTAGE_MARK /* the sabotage: the picture's alpha byte (the 3D mark) lost: opaque everywhere */
#define R2D_ALPHA (255u << 24)
#else
#define R2D_ALPHA (1u << 24)
#endif
    return ((r << 3) | (r >> 2)) | ((((g << 3) | (g >> 2))) << 8) | ((((b << 3) | (b >> 2))) << 16) | R2D_ALPHA;
}
