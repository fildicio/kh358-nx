/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The game's texture and texture palette uploads (Gfd_LoadTexB / Gfd_LoadTexPlttB: begin, load, end) made where the bank lives (vram.c's khdays_vram_upload) instead of moving the bank to the LCDC and back around each. The
 * game's own routine stays the way of anything else. vram_direct (profile_switch.c) turns it off. The routes are the generated code's
 * (references/emit.py), pointed here as the I/O is reset; a plugin's replacement goes over it. */
#include "vram.h"
#include "io.h"
#include "origin.h"

volatile int khdays_vram_direct_on = 1; /* vram_direct */

/* The DMA's source is taken only where it reads plain memory: main RAM (not under the DTCM) and the game's heaps. */
static int plain_source(u32 source, u32 size)
{
    const u32 end = source + size;
    if (end < source || source < 0x02000000u || (source < 0x027e4000u && end > 0x027e0000u)) {
        return 0;
    }
    return end <= 0x03000000u || source >= 0x10000000u;
}

int khdays_tex_upload(int area, u32 source, u32 offset, u32 size)
{
    return khdays_vram_direct_on && plain_source(source, size) &&
           khdays_vram_upload(area, offset, source, size, khdays_origin_copy_bank);
}

#ifdef KHDAYS_SWITCH
#define ROUTED(name, area)                                                 \
    extern void (*khdays_route_##name)(u32 source, u32 offset, u32 size); \
    extern void khdays_impl_##name(u32 source, u32 offset, u32 size);     \
    static void direct_##name(u32 source, u32 offset, u32 size)           \
    {                                                                      \
        if (!khdays_tex_upload(area, source, offset, size)) {              \
            khdays_impl_##name(source, offset, size);                      \
        }                                                                  \
    }
ROUTED(Gfd_LoadTexB, KHDAYS_AREA_TEX)
ROUTED(Gfd_LoadTexPlttB, KHDAYS_AREA_TEXPAL)

static void route(void (**at)(u32, u32, u32), void (*was)(u32, u32, u32), void (*to)(u32, u32, u32))
{
    if (*at == was) {
        *at = to;
    }
}
#endif

void khdays_tex_upload_install(void)
{
#ifdef KHDAYS_SWITCH
    route(&khdays_route_Gfd_LoadTexB, khdays_impl_Gfd_LoadTexB, direct_Gfd_LoadTexB);
    route(&khdays_route_Gfd_LoadTexPlttB, khdays_impl_Gfd_LoadTexPlttB, direct_Gfd_LoadTexPlttB);
#endif
}
