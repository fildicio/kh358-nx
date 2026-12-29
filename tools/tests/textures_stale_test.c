/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The 3D textures' stale-replacement bug (runtime/mods/textures.c): a polygon's texture is looked up once
 * per (VRAM slot, palette) and re-resolved only after the slot's bank changes (khdays_textures_shown). A
 * re-resolution updates the Seen entry in place (nseen unchanged), so the answer memo khdays_textures_mark
 * keeps must drop its old answers then -- otherwise a mod texture stays attached to VRAM the game has since
 * overwritten. This drives the real shown()/mark() over one list across a VRAM rewrite and checks the polygon
 * gets the fresh answer. The -DTEXTURES_STALE_SABOTAGE build (the memo not dropped on a re-resolution) must be
 * caught by it -- FAIL, exit 1. Needs textures.c and its stubs only.
 *     tools/tests/textures_stale_test.sh
 */
#include "../../port/gfx/g3d.h"
#include "../../port/runtime/mods/textures.h"
#include "../../port/host/app/host.h"
#include "../../port/gpu/vram_map.h"
#include "../../port/runtime/core/origin.h"
#include "../../port/gpu/texdecode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the game's world, faked so one texture slot can be rewritten between two lists ---- */

static unsigned char g_vram[0x4000];            /* bank A: the texture and palette bytes */
static const char *g_file = "A";                /* what the slot's bytes came from (origin.c) */
static unsigned g_changes;                      /* khdays_origin_bank_changes: bumped on a rewrite */

/* A polygon's TEXIMAGE_PARAM: format 1, texture slot 0 -> g_vram+0; PLTT_BASE 0 -> g_vram+0. */
#define POLY_TEX 0x04000000u

int khdays_host_graphics_flags(void)
{
    return KHDAYS_HOST_HD_GRAPHICS; /* hd on, hd_bc off, dump off */
}

const KhdaysVramPages *khdays_vram_pages(void)
{
    static KhdaysVramPages pages;
    pages.page[KHDAYS_AREA_TEX][0] = g_vram;
    pages.page[KHDAYS_AREA_TEXPAL][0] = g_vram;
    return &pages;
}

const unsigned char *khdays_vram_bank(int bank)
{
    return bank == 0 ? g_vram : NULL;
}

const unsigned int khdays_vram_bank_size[KHDAYS_VRAM_BANKS] = {0x4000u};

int khdays_origin_of_bank(int bank, unsigned offset, const char **file, unsigned *file_offset, unsigned *run)
{
    if (bank != 0)
        return 0;
    *file = g_file;
    *file_offset = offset;
    *run = 8;
    return 1;
}

unsigned khdays_origin_bank_changes(int bank)
{
    return bank == 0 ? g_changes : 0;
}

/* The name a mod's PNG is keyed by: "<file>/tex/<texture>@<palette>". */
int khdays_names_texture(const char *file, unsigned offset, int format, const char *pltt_file,
                         unsigned pltt_offset, char *out, int size)
{
    (void)offset;
    (void)format;
    (void)pltt_file;
    (void)pltt_offset;
    snprintf(out, (size_t)size, "%s/tex/t@p", file);
    return 1;
}

/* A mod ships a replacement PNG for texture A only. B falls back to the game's own (no replacement). */
int khdays_mods_find(const char *relative, char *path, int size)
{
    if (strstr(relative, "/A/tex/") == NULL)
        return 0;
    snprintf(path, (size_t)size, "/fake/a.png");
    return 1;
}

/* The mod's folder of a file's textures (hd_ahead), names in lower case as the Switch's index gives them. */
int khdays_mods_folder_names(const char *relative, void (*each)(void *ctx, const char *name), void *ctx)
{
    if (strstr(relative, "/A/tex") == NULL)
        return 0;
    each(ctx, "readme.txt");
    each(ctx, "t@other.png");
    each(ctx, "u@p.kbc");
    each(ctx, "t@p.png");
    return 4;
}

/* a file's own names: its texture and its palette (khdays_textures_ahead_file) */
int khdays_names_file_textures(const char *file, void (*each)(void *ctx, const char *name), void *ctx)
{
    char name[160];
    snprintf(name, sizeof(name), "%s/tex/t", file);
    each(ctx, name);
    return 1;
}
int khdays_names_file_palettes(const char *file, void (*each)(void *ctx, const char *name), void *ctx)
{
    (void)file;
    each(ctx, "p");
    return 1;
}

unsigned char *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    (void)path;
    *width = *height = 8;
    *error = NULL;
    return calloc(8 * 8, 4);
}

/* ---- the rest of textures.c's world: never used by this path, present to link ---- */

void khdays_png_free(unsigned char *p) { free(p); }
const char *khdays_png_write(const char *p, const unsigned char *r, int w, int h)
{
    (void)p; (void)r; (void)w; (void)h; return NULL;
}
const char *khdays_png_write_indexed(const char *p, const unsigned char *ix, int w, int h,
                                     const unsigned char *pal, int n)
{
    (void)p; (void)ix; (void)w; (void)h; (void)pal; (void)n; return NULL;
}
unsigned long long khdays_stall_part_now(void) { return 0; }
void khdays_stall_part_add(int part, unsigned long long since) { (void)part; (void)since; }
unsigned long long khdays_phase_start(void) { return 0; }
void khdays_phase_end(int phase, unsigned long long started) { (void)phase; (void)started; }
int khdays_switch_create_directory(const char *p) { (void)p; return 0; }
void khdays_tex_decode(const KhdaysVramPages *v, unsigned param, unsigned pltt, unsigned *out)
{
    (void)v; (void)pltt;
    int w, h;
    khdays_tex_size(param, &w, &h);
    memset(out, 0, (size_t)w * (size_t)h * 4u); /* the guard decodes the game's own: all clear, nothing to compare */
    (void)param;
}
int32_t khdays_texture_banks_replacement(int32_t bank, unsigned param, unsigned pltt)
{
    (void)bank; (void)param; (void)pltt; return -1;
}

/* ---- the test ---- */

static int failures;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("textures_stale_test:%d failed: %s\n", __LINE__, #c);                                           \
            ++failures;                                                                                            \
        }                                                                                                          \
    } while (0)

static KhdaysG3dList *make_list(KhdaysG3dPolygon *poly, KhdaysG3dPolygon *pre)
{
    static KhdaysG3dList list;
    memset(&list, 0, sizeof(list));
    memset(poly, 0, sizeof(*poly));
    memset(pre, 0, sizeof(*pre));
    poly->tex = pre->tex = POLY_TEX;
    poly->pltt = pre->pltt = 0;
    poly->replacement = pre->replacement = -1; /* a normal (not texture-bank) polygon, not marked yet */
    list.npolys = 1;
    list.npre = 1;
    list.polys = poly;
    list.pre = pre;
    return &list;
}

/* hd_title_animations.cpp's: no title keeps Days's model here */
int khdays_hd_title_animations_texture(const char *name) { (void)name; return 0; }
int khdays_hd_title_animations_active(void) { return 1; }

int main(void)
{
    KhdaysG3dPolygon poly, pre;
    KhdaysG3dList *list = make_list(&poly, &pre);

    /* frame 1: the slot holds texture A; the mod replaces it (an id >= 0). */
    g_file = "A";
    khdays_textures_shown(list);
    khdays_textures_mark(list);
    const int first = poly.replacement;
    CHECK(first >= 0); /* A has a mod replacement, so the polygon is drawn with it */
    CHECK(pre.replacement == first);

    /* the game overwrites the slot with texture B (origin.c bumps the bank's changes). */
    g_file = "B";
    ++g_changes;

    /* frame 2: shown() re-resolves the slot in place (nseen unchanged). B has no mod replacement, so the
     * polygon must fall back to the game's own (-1). mark()'s memo must not keep A's answer. */
    list = make_list(&poly, &pre);
    khdays_textures_shown(list);
    khdays_textures_mark(list);
    CHECK(poly.replacement == -1);
    CHECK(pre.replacement == -1);

    if (failures) {
        printf("textures_stale_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("textures_stale_test: PASS (the stale replacement is dropped after a VRAM rewrite)\n");
    return 0;
}
