/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_HD_PACK_H
#define KHDAYS_HD_PACK_H
/* hd_rgb16: which replacement pictures may be packed to RGB565 (hd_deko3d.c), its texels' alphas aside.
 * Never a 3D model's (KHDAYS_REPLACEMENT_ON_DEMAND), for two reasons:
 *  - the shaders that read the pictures as a texture buffer (gen-switch-compute.py's uvec4 nx_texel: native3d_hd,
 *    _tex, _fast, ...) return a packed texel's alpha in .y while their callers read .x: alpha 0, every pixel
 *    discarded. The HD Shadow was invisible for it (21 Dec 2026), the first model with opaque PNGs and no .kbc;
 *  - a packed picture gets no image (hd_image_plan.h), so its polygons take the slow software read.
 * Host test: tools/tests/hd_pack_test.sh. */
#include "../../runtime/mods/textures.h"

static inline int khdays_hd_may_pack(uint32_t info)
{
    return (info & (KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_INDEXED | KHDAYS_REPLACEMENT_BITMAP |
                    KHDAYS_REPLACEMENT_BC1 | KHDAYS_REPLACEMENT_BC3)) == 0u;
}
#endif
