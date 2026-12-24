/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* One instance of runtime/core/vram.c for hitch_vram_test.c: the file named by VRAM_SRC is #included with
 * every public symbol renamed under PFX (ref_ or new_), so the reference (the code before hitch_vram) and the
 * new code run side by side with their own windows, IO bytes, store and dirty bits. Test-only. */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
#define R(name) CAT(PFX, name)
#define khdays_vram_reset R(khdays_vram_reset)
#define khdays_vram_control_written R(khdays_vram_control_written)
#define khdays_vram_pages R(khdays_vram_pages)
#define khdays_vram_bank R(khdays_vram_bank)
#define khdays_vram_bank_written R(khdays_vram_bank_written)
#define khdays_vram_mark_dirty R(khdays_vram_mark_dirty)
#define khdays_vram_is_dirty R(khdays_vram_is_dirty)
#define khdays_vram_clear_dirty R(khdays_vram_clear_dirty)
#define khdays_vram_clear_all_dirty R(khdays_vram_clear_all_dirty)
#define khdays_vram_mark_all_dirty R(khdays_vram_mark_all_dirty)
#define khdays_vram_mark_range_dirty R(khdays_vram_mark_range_dirty)
#define khdays_vram_remap_stats R(khdays_vram_remap_stats)
#define khdays_vram_materialise_all R(khdays_vram_materialise_all)
#define khdays_vram_upload R(khdays_vram_upload)
#define khdays_vram_upload_stats R(khdays_vram_upload_stats)
#define khdays_hitch_vram_on R(khdays_hitch_vram_on)
#define khdays_window R(khdays_window)
#define khdays_io_host R(khdays_io_host)
#define khdays_display_vram_remapped R(khdays_display_vram_remapped)

#include VRAM_SRC

#ifdef BASE_FILE /* the file before the lever has no flag and no census: the test still names them */
volatile int khdays_hitch_vram_on;
void khdays_vram_remap_stats(unsigned long long out[13], int reset)
{
    (void)reset;
    memset(out, 0, 13 * sizeof(out[0]));
}
void khdays_vram_materialise_all(void) {}
#endif

unsigned char *khdays_window;
u8 *khdays_io_host;
static int remaps_seen;
void khdays_display_vram_remapped(void)
{
    ++remaps_seen;
}

/* what the test reads of this instance */
int R(remaps)(void) { return remaps_seen; }
const u8 *R(store_bytes)(void) { return store; }
const u8 *R(current_cnt)(void) { return current; }
void R(clear_store)(void) { memset(store, 0, sizeof(store)); } /* a fresh run: the store is static, so seeds would share it */
