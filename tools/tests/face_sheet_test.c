/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A talk box's face from a mod, from its tiles in VRAM to the canvas the port draws: the real textures.c, tiles2d.c and
 * text.c (HARNESS: hd_text_test.c without its stand-ins for the first two). The game writes the speaker's name into the
 * face's own 15x15 tiles, so text.c draws the whole face, and shows the mod's picture only where tiles2d.c's words say so.
 *   face_sheet_test <ordinary pictures registered before the face> <0: the letters come first, 1: the map first>
 *                   [<the face's 14400 bytes of tiles> <its picture, 480x480 RGBA bytes>]
 * With no files the face is made up. */
#define main hd_text_main
#include HARNESS
#undef main
#include "../../port/gfx/g3d.h"
#include "../../port/gpu/texdecode.h"
#include "../../port/gpu/vram_map.h"
#include "../../port/host/app/host.h"
#include "../../port/runtime/core/origin.h"
#include "../../port/runtime/mods/names.h"
#include "../../port/runtime/mods/sheets_ahead.h"
#include "../../port/runtime/mods/tiles2d.h"

#define SIDE 480
#define TILES 225
#define AT 1344u /* the talk box's own place in engine A's memory */
static unsigned char face[TILES * 64];
static uint32_t picture[SIDE * SIDE];

/* the game's world: one bank, the face's bytes in it */
static KhdaysVramPages world;
static unsigned loads;
int khdays_host_graphics_flags(void) { return KHDAYS_HOST_HD_GRAPHICS; }
const KhdaysVramPages *khdays_vram_pages(void) { return &world; }
const unsigned char *khdays_vram_bank(int bank) { return bank == 0 ? vram : NULL; }
const unsigned int khdays_vram_bank_size[KHDAYS_VRAM_BANKS] = {sizeof(vram)};
int khdays_origin_of_bank(int bank, unsigned offset, const char **file, unsigned *at, unsigned *run)
{
    if (bank != 0 || loads == 0 || offset < AT || offset >= AT + sizeof(face))
        return 0;
    *file = "face";
    *at = 688 + offset - AT; /* the sheet's tiles are 688 bytes into the file */
    *run = AT + sizeof(face) - offset;
    return 1;
}
unsigned khdays_origin_bank_changes(int bank) { return bank == 0 ? loads : 0; }
unsigned khdays_origin_window_changes(int bank, unsigned offset) { (void)offset; return bank == 0 ? loads : 0; }
int khdays_names_tiles(const char *file, unsigned offset, char *out, int size, KhdaysTileSheet *sheet)
{
    (void)file; (void)offset;
    snprintf(out, (size_t)size, "face/chr/0");
    memset(sheet, 0, sizeof(*sheet));
    sheet->tiles_at = 688;
    sheet->tiles = TILES;
    sheet->tile_bytes = 64;
    sheet->columns = 15;
    sheet->data = face;
    return 1;
}
int khdays_sheets_ahead_picture(const char *name, KhdaysSheetPicture *out)
{
    (void)name;
    memset(out, 0, sizeof(*out));
    out->texels = malloc(sizeof(picture));
    memcpy(out->texels, picture, sizeof(picture));
    out->width = out->height = SIDE;
    return 1;
}

/* never used here */
int khdays_names_dump_sheet(const char *f, unsigned o, const char *d) { (void)f; (void)o; (void)d; return 0; }
int khdays_video_kept(void) { return 0; }
int khdays_video_unit(int b, unsigned o, const unsigned char *p, unsigned *e) { (void)b; (void)o; (void)p; (void)e; return 0; }
int khdays_names_texture(const char *f, unsigned o, int t, const char *p, unsigned q, char *s, int n)
{
    (void)f; (void)o; (void)t; (void)p; (void)q; (void)s; (void)n; return 0;
}
int khdays_mods_find(const char *r, char *p, int n) { (void)r; (void)p; (void)n; return 0; }
int khdays_mods_folder_names(const char *r, void (*e)(void *, const char *), void *x) { (void)r; (void)e; (void)x; return 0; }
int khdays_names_file_textures(const char *f, void (*e)(void *, const char *), void *x) { (void)f; (void)e; (void)x; return 0; }
int khdays_names_file_palettes(const char *f, void (*e)(void *, const char *), void *x) { (void)f; (void)e; (void)x; return 0; }
unsigned char *khdays_png_read(const char *p, int *w, int *h, const char **e) { (void)p; (void)w; (void)h; *e = "none"; return NULL; }
void khdays_png_free(unsigned char *p) { free(p); }
const char *khdays_png_write(const char *p, const unsigned char *r, int w, int h) { (void)p; (void)r; (void)w; (void)h; return NULL; }
const char *khdays_png_write_indexed(const char *p, const unsigned char *i, int w, int h, const unsigned char *c2, int n)
{
    (void)p; (void)i; (void)w; (void)h; (void)c2; (void)n; return NULL;
}
unsigned long long khdays_stall_part_now(void) { return 0; }
void khdays_stall_part_add(int p, unsigned long long s) { (void)p; (void)s; }
unsigned long long khdays_phase_start(void) { return 0; }
void khdays_phase_end(KhdaysPhase p, unsigned long long s) { (void)p; (void)s; }
int khdays_switch_create_directory(const char *p) { (void)p; return 0; }
void khdays_tex_decode(const KhdaysVramPages *v, unsigned a, unsigned b, unsigned *o) { (void)v; (void)a; (void)b; (void)o; }
int32_t khdays_texture_banks_replacement(int32_t b, unsigned p, unsigned q) { (void)b; (void)p; (void)q; return -1; }

static uint32_t memory_version[KHDAYS_TILES2D_PAGES], drawn_version[KHDAYS_TILES2D_PAGES];
static uint32_t drawn_words[KHDAYS_TILES2D_PAGES * KHDAYS_TILES2D_PAGE_WORDS];
static void map_now(void) { khdays_tiles2d_map(&world, memory_version, drawn_words, drawn_version); }

static int load(const char *path, void *to, size_t bytes)
{
    FILE *f = fopen(path, "rb");
    const int ok = f != NULL && fread(to, 1, bytes, f) == bytes;
    if (f != NULL)
        fclose(f);
    return ok;
}

/* hd_title_animations.cpp's: no title keeps Days's model here */
int khdays_hd_title_animations_texture(const char *name) { (void)name; return 0; }
int khdays_hd_title_animations_active(void) { return 1; }

int main(int argc, char **argv)
{
    const int others = argc > 1 ? atoi(argv[1]) : 0, map_first = argc > 2 && atoi(argv[2]);
    int hd = 0, plain = 0, named = 0, table = 0, asked = 0;
    (void)hd_text_main;
    if (argc > 4) {
        if (!load(argv[3], face, sizeof(face)) || !load(argv[4], picture, sizeof(picture)))
            return 2;
    } else {
        for (size_t i = 0; i < sizeof(face); ++i)
            face[i] = (unsigned char)(1 + (i * 7 + i / 64) % 239);
        for (uint32_t i = 0; i < SIDE * SIDE; ++i)
            picture[i] = 0xff000000u | (i * 2654435761u >> 8);
    }
    for (int i = 0; i < others; ++i) {
        const uint8_t white[4] = {255, 255, 255, 255};
        char name[32];
        snprintf(name, sizeof(name), "other/%d", i);
        khdays_textures_add(name, 1, 1, white);
    }
    setup(8);
    while (canvas_count)
        forget(&canvases[0]);
    cc->area_width = cc->area_height = 15;
    cc->param = 15;
    c = canvas_of(cc, "face");
    test_scale = 4;
    map_width = map_height = 15;
    for (int i = 0; i < TILES; ++i)
        map_cells[i] = (uint16_t)(AT / 64u + i);
    for (int k = 0; k < 4; ++k)
        world.page[KHDAYS_AREA_ABG][k] = vram + k * 0x4000;
    memcpy(ram + 1024, face, sizeof(face));
    draw_xy(88, 108); /* the name, drawn into the face's tiles */

    /* the frame that loads the face, and three where nothing moves: the letters ask only when their probe says so */
    memcpy(vram + AT, ram + 1024, sizeof(face));
    chars_loaded(0, 0, ram + 1024, AT, sizeof(face));
    ++loads;
    for (int k = 0; k < 4; ++k)
        ++memory_version[k];
    if (map_first)
        map_now();
    emit();
    map_now();
    for (int frame = 0; frame < 3; ++frame) {
        if (text_probe()) {
            ++asked;
            emit();
        }
        map_now();
    }

    for (int t = 0; t < TILES; ++t) {
        const int x0 = t % 15 * 32, y0 = t / 15 * 32;
        const uint32_t word = khdays_tiles2d_bg_tile(0, AT + (uint32_t)t * 64u);
        const uint32_t *m = c->hd_image >= 0 ? test_images[c->hd_image] : NULL;
        int same = m != NULL;
        if (memcmp(vram + AT + t * 64, face + t * 64, 64) != 0) {
            ++named; /* the name is in it: the game's own */
            continue;
        }
        for (int y = 0; y < 32 && same; ++y)
            for (int x = 0; x < 32; ++x) {
                const uint32_t want = picture[(y0 + y) * SIDE + x0 + x];
                same &= m[(y0 + y) * SIDE + x0 + x] == (want >> 24 ? want : 0u);
            }
        const KhdaysTextureReplacement *r = word ? khdays_textures_replacement((int)(word >> 20) - 1) : NULL;
        table += r != NULL && (r->info & KHDAYS_REPLACEMENT_TILES) != 0 && r->width == SIDE;
        hd += same;
        ++plain;
    }
    /* asked for again by name, it is the same picture: at once, and once the names' index has been made larger */
    const uint32_t sheet = KHDAYS_REPLACEMENT_TILES | 4u << 8 | 15u << 16;
    const int id = khdays_textures_add_info("face/chr/0", SIDE, SIDE, picture, sheet);
    int again = id >= 0 && khdays_textures_replacement(id)->rgba != picture && id < KHDAYS_WORD_IDS;
    for (int i = 0; i < 9000; ++i) {
        const uint8_t white[4] = {255, 255, 255, 255};
        char name[32];
        snprintf(name, sizeof(name), "later/%d", i);
        khdays_textures_add(name, 1, 1, white);
    }
    again &= khdays_textures_add_info("face/chr/0", SIDE, SIDE, picture, sheet) == id;
    if (!again)
        printf("face_sheet_test: the face is not found again by its name\n");
    printf("face_sheet_test: %d pictures before it, %s first: %d tiles without the name (%d with it), %d with a word "
           "that names the face's picture, %d drawn from it; the letters asked %d times in 3 still frames\n",
           others, map_first ? "the map" : "the letters", plain, named, table, hd, asked);
    return !again || plain == 0 || hd != plain || table != plain || asked > 1;
}
