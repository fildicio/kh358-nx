/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* cutblack2: (1) a palette fade -- the palette bytes go dark by CPU writes nothing names, then are written back --
 * must leave the world textured by its HD replacement once the bytes are back (the game's own, faded, while they are
 * dark); (2) a replacement that is plainly black where the game's own texture is lit is refused (the DS texture is
 * drawn), a genuinely black one is not. Drives the real textures.c. -DTEXTURES_CUTBLACK2_SABOTAGE (no restore, no
 * guard) must be caught: FAIL, exit 1.   tools/tests/cutblack2_test.sh */
#include "../../port/gfx/g3d.h"
#include "../../port/runtime/mods/textures.h"
#include "../../port/host/app/host.h"
#include "../../port/gpu/vram_map.h"
#include "../../port/runtime/core/origin.h"
#include "../../port/gpu/texdecode.h"
#include "../../port/runtime/mods/replacement_vet.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the game's world, faked so one texture slot can be rewritten between two lists ---- */

static unsigned char g_vram[0x4000];            /* bank A: the texture and palette bytes */
static const char *g_file = "A";                /* what the slot's bytes came from (origin.c) */
static int g_palnamed = 1, g_png_black, g_ds_lit, g_noname; /* g_noname: no name at all (run53's "(no name)") */
static unsigned char g_pal[0x4000];
static unsigned g_pchanges, g_changes;                      /* khdays_origin_bank_changes: bumped on a rewrite */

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
    pages.page[KHDAYS_AREA_TEXPAL][0] = g_pal;
    return &pages;
}

const unsigned char *khdays_vram_bank(int bank)
{
    return bank == 0 ? g_vram : bank == 1 ? g_pal : NULL;
}

const unsigned int khdays_vram_bank_size[KHDAYS_VRAM_BANKS] = {0x4000u, 0x4000u};

int khdays_origin_of_bank(int bank, unsigned offset, const char **file, unsigned *file_offset, unsigned *run)
{
    if (bank > 1)
        return 0;
    *file = g_file;
    *file_offset = offset;
    *run = 8;
    return 1;
}

unsigned khdays_origin_bank_changes(int bank)
{
    return bank == 0 ? g_changes : bank == 1 ? g_pchanges : 0;
}

/* The name a mod's PNG is keyed by: "<file>/tex/<texture>@<palette>". */
int khdays_names_texture(const char *file, unsigned offset, int format, const char *pltt_file,
                         unsigned pltt_offset, char *out, int size)
{
    (void)format;
    (void)pltt_file;
    (void)pltt_offset;
    if (g_noname)
        return 0;
    snprintf(out, (size_t)size, g_palnamed == 1 ? "%s/tex/t%u@p" : g_palnamed == 2 ? "%s/tex/t%u@q" : "%s/tex/t%u", file, offset);
    return 1;
}

/* A mod ships a replacement PNG for texture A only. B falls back to the game's own (no replacement). */
int khdays_mods_find(const char *relative, char *path, int size)
{
    if (strstr(relative, "/A/tex/") == NULL || strstr(relative, "@p") == NULL)
        return 0;
    snprintf(path, (size_t)size, "/fake/a.png");
    return 1;
}

unsigned char *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    (void)path;
    unsigned *p = (unsigned *)calloc(8 * 8, 4);
    *width = *height = 8;
    *error = NULL;
    for (int i = 0; i < 64; ++i)
        p[i] = g_png_black ? 0xff000000u : 0xffffffffu;
    return (unsigned char *)p;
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
    int w, h;
    (void)v; (void)pltt;
    khdays_tex_size(param, &w, &h);
    for (int i = 0; i < w * h; ++i)
        out[i] = g_ds_lit ? ((31u << 16) | 0x7fffu) : 0u;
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
            printf("cutblack2_test:%d failed: %s\n", __LINE__, #c);                                                \
            ++failures;                                                                                            \
        }                                                                                                          \
    } while (0)

static int replacement_of(unsigned tex)
{
    static KhdaysG3dList list;
    static KhdaysG3dPolygon poly, pre;
    memset(&list, 0, sizeof(list));
    memset(&poly, 0, sizeof(poly));
    memset(&pre, 0, sizeof(pre));
    poly.tex = pre.tex = tex;
    poly.replacement = pre.replacement = -1;
    list.npolys = list.npre = 1;
    list.polys = &poly;
    list.pre = &pre;
    khdays_textures_shown(&list);
    khdays_textures_mark(&list);
    return poly.replacement;
}

/* hd_title_animations.cpp's: no title keeps Days's model here */
int khdays_hd_title_animations_texture(const char *name) { (void)name; return 0; }
int khdays_hd_title_animations_active(void) { return 1; }

int main(void)
{
    g_file = "A";
    for (int i = 0; i < 64; ++i)
        g_pal[i] = (unsigned char)(0x40 + i); /* the palette's bytes */
    g_ds_lit = 1;
    for (int i = 0; i < 0x4000; ++i)
        g_vram[i] = (unsigned char)(i * 7 + 3); /* the texture's texels: varied, as a real texture's */

    /* a lit world texture, its palette named: the HD replacement */
    const int first = replacement_of(POLY_TEX);
    CHECK(first >= 0);

    /* the fade: the palette darkened by CPU writes, the origin's span gone (no palette name) */
    for (int i = 0; i < 64; ++i)
        g_pal[i] = 0;
    g_palnamed = 0;
    ++g_pchanges;
    CHECK(replacement_of(POLY_TEX) == first); /* the HD art stays through the fade */
    for (int n = 0; n < 5; ++n) { /* a second of frames, the palette changing each one */
        g_pal[0] = (unsigned char)n;
        CHECK(replacement_of(POLY_TEX) == first);
    }

    /* the restore (the very bytes back by CPU writes, still unnamed): the replacement is still there */
    for (int i = 0; i < 64; ++i)
        g_pal[i] = (unsigned char)(0x40 + i);
    CHECK(replacement_of(POLY_TEX) == first);
    g_pal[3] ^= 0x55; /* bytes that never equal the earlier ones: the HD art keeps its own colours */
    CHECK(replacement_of(POLY_TEX) == first);

    /* cutblack3 (hardware run53): the fade leaves the WHOLE name unresolved. Texels untouched: kept */
    g_noname = 1;
    for (int i = 0; i < 64; ++i)
        g_pal[i] = 0;
    ++g_pchanges;
    CHECK(replacement_of(POLY_TEX) == first);
    for (int n = 0; n < 5; ++n) {
        g_pal[0] = (unsigned char)(n + 1);
        CHECK(replacement_of(POLY_TEX) == first);
    }
    /* no name and the texels themselves rewritten (another texture in the slot): not kept */
    g_vram[5] ^= 0xa5;
    g_pal[0] ^= 0x11;
    ++g_changes;
    CHECK(replacement_of(POLY_TEX) == -1);
    g_vram[5] ^= 0xa5;
    /* cutblack4 (run55): the texels unreadable at the cut (VRAM mapped to the CPU: one byte throughout), then
     * back, the palette unchanged since: the nameless slot re-resolved again finds it by content */
    unsigned char saved[64];
    memcpy(saved, g_vram, sizeof(saved));
    memset(g_vram, 0, sizeof(saved));
    ++g_changes;
    CHECK(replacement_of(POLY_TEX) == -1); /* nothing to know it by while unreadable */
    memcpy(g_vram, saved, sizeof(saved));
    ++g_changes;
    CHECK(replacement_of(POLY_TEX) == first); /* readable again, still no name: the same texels, the same art */
    g_noname = 0;
    for (int i = 0; i < 64; ++i)
        g_pal[i] = (unsigned char)(0x40 + i);
    g_palnamed = 1;
    ++g_pchanges;
    CHECK(replacement_of(POLY_TEX) == first); /* named again: found by its name */

    /* the texture's own bytes rewritten (its name gone / another file): no replacement */
    g_file = "B";
    ++g_changes;
    CHECK(replacement_of(POLY_TEX) == -1);
    g_file = "A";
    ++g_changes;
    g_palnamed = 2; /* a palette with a name of another origin: that is a real change, no kept replacement */
    ++g_pchanges;
    CHECK(replacement_of(POLY_TEX) == -1);

    /* the blank guard: a black replacement over a lit DS texture is refused, a black over a black is taken */
    g_palnamed = 1;
    g_png_black = 1;
    CHECK(replacement_of(POLY_TEX | 0x20) == -1);
    g_ds_lit = 0;
    CHECK(replacement_of(POLY_TEX | 0x40) >= 0);
    g_ds_lit = 1;
    g_png_black = 0;

    /* the pure check on BC blocks: black BC1 / clear BC3 over lit, lit BC1 over lit */
    {
        uint32_t lit[16], bc1_black[8] = {0}, bc1_lit[8], bc3_clear[16] = {0};
        for (int i = 0; i < 16; ++i)
            lit[i] = (31u << 16) | 0x7fffu;
        for (int b = 0; b < 4; ++b) {
            bc1_lit[b * 2] = 0xffffu; /* c0 = c1 = white */
            bc1_lit[b * 2 + 1] = 0;
        }
        CHECK(khdays_vet_replacement(khdays_vet_blank(1, bc1_black, 8, 8), lit, 16) == KHDAYS_VET_DARK);
        CHECK(khdays_vet_replacement(khdays_vet_blank(1, bc1_lit, 8, 8), lit, 16) == KHDAYS_VET_OK);
        CHECK(khdays_vet_replacement(khdays_vet_blank(3, bc3_clear, 8, 8), lit, 16) == KHDAYS_VET_CLEAR);
    }

    if (failures) {
        printf("cutblack2_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("cutblack2_test: PASS (fade then restore gets the replacement back; a black replacement over a lit "
           "texture is refused)\n");
    return 0;
}
