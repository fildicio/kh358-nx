/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hw_compress: which render targets get DkImageFlags_HwCompression (pure logic, no deko3d: the bits are
 * passed in, tools/tests/hw_compress_test.c checks it on the host).
 * deko3d rule: a compressed image must not be touched by image load/store (compute imageLoad/imageStore)
 * or the 2D engine's copy; rendering and texture sampling are fine. So only a depth target, or a colour
 * target that is rendered into and sampled, may be compressed. The flags are fixed when the layout is made,
 * so `ab` (2) cannot flip: it means on, the setting's log line says so. */
#ifndef KHDAYS_HW_COMPRESS_H
#define KHDAYS_HW_COMPRESS_H

#include <stdint.h>

enum {
    HWC_DEPTH,          /* depth/stencil: rendered only (the GPU's own test) */
    HWC_RENDER_SAMPLED, /* colour: rendered, then only sampled as a texture */
    HWC_LOADSTORE,      /* colour read or written by compute image load/store, or copied by the 2D engine */
};

#ifndef HWC_SABOTAGE /* the host test builds with -DHWC_SABOTAGE to see it FAIL */
#define HWC_SABOTAGE 0
#endif

static inline uint32_t khdays_hwc_flags(uint32_t base, uint32_t compression_bit, int mode, int kind)
{
    if (mode == 0 || (kind == HWC_LOADSTORE && !HWC_SABOTAGE)) {
        return base;
    }
    return base | compression_bit;
}

#endif
