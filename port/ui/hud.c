/* The field's HUD (docs/RUNTIME_MAP.md section 14): the game's BG cells grouped in pieces (the command
 * deck, the portrait, the lower panels) by where the game lays each out, each piece one element per
 * layer while its cells show its files' characters (runtime/core/origin.h). KHDAYS_TRACE_HUD="FRAME
 * ...": at those VBlanks, each text layer's groups of touching cells. */
#include "hud.h"
#include "kh2_hp_hud.h"
#include "kh2_enemy_hud.h"
#include "kh2_mission_2d.h"
#include "kh2_portrait_hud.h"
#include "kh2_party_hud.h"
#include "kh2_hud_labels.h"
#include "character_portraits.h"
#include "badges.h"
#include "minimap.h"
#include "hud_window.h" /* cpu_trim: the window-limited probe compare */
#include "kh2_mission_panel.h"
#include "crowns.h"
#include "autosave_notice.h"
#include "save_numbers.h"
#include "room_icons.h"
#include "player_names.h"
#include "reaction_command.h"
#include "bg.h"
#include "elements.h"
#include "../runtime/core/phases.h"
#include "parts.h"
#include "kh2_information.h"
#include "../gpu/gpu2d.h"
#include "../runtime/core/io.h"
#include "../runtime/core/origin.h"
#include "../runtime/core/window.h"
#include "../runtime/core/session_log.h"
#include "../runtime/core/vram.h"
#include "../runtime/mods/textures.h"
#include "../runtime/mods/tiles2d.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t *trace_frames;
static int trace_count;

/* --- The pieces ----------------------------------------------------------------------- */

/* A piece: its region of a screen (DS dots, [x0, x1) x [y0, y1)), the layers
 * it takes cells from, and the files its characters come from ('*' stands for
 * one part of the path; with no files, it is always there). Read on the
 * walks (KHDAYS_TRACE_HUD): the field's upper screen, the
 * same in Mission Mode and the story, and its lower screen in a mission. */
typedef struct Piece {
    const char *id;
    int screen; /* 0 engine A's, 1 engine B's */
    int x0, y0, x1, y1;
    unsigned layers; /* bit n: BGn */
    const char *from[3];
    int party_slot; /* 1-3: the live portrait bounds, rather than a fixed region */
    int label;      /* 1-5: player numbers and the native limit text */
} Piece;

static const Piece pieces_table[] = {
    {"hud.player_icon", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 0, 1},
    {"hud.party1.icon", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 0, 2},
    {"hud.party2.icon", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 0, 3},
    {"hud.party3.icon", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 0, 4},
    {"hud.limit_text", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 0, 5},
    {"hud.party1", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 1},
    {"hud.party2", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 2},
    {"hud.party3", 0, 0, 0, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}, 3},
    {"hud.deck", 0, 0, 136, 88, 192, 1u << 3, {"UI/btl/*/main.p2"}},
    {"hud.portrait", 0, 160, 136, 256, 192, 1u << 3, {"UI/btl/*/main.p2", "UI/btl/main.p2"}},
    {"hud.info", 1, 0, 0, 256, 24, 1u << 1, {"UI/btl/*/bl000.NCGR"}},
    {"hud.area", 1, 32, 32, 224, 48, 1u << 2, {"UI/btl/*/bl001.NCGR"}},
    {"hud.target", 1, 32, 48, 96, 144, 1u << 2, {"UI/btl/*/bl001.NCGR"}},
    {"hud.map", 1, 104, 48, 224, 144, 1u << 2 | 1u << 3, {"UI/btl/*/bl001.NCGR", "UI/btl/mapchr.p2"}},
    {"hud.mission", 1, 0, 152, 256, 192, 1u << 2, {"UI/btl/*/bl001.NCGR"}},
};
#define PIECE_COUNT ((int)(sizeof(pieces_table) / sizeof(pieces_table[0])))

/* Whether the file `name` (as origin.h names it: "@<hex>" for a part of a
 * file, ".z" kept for a decompressed one) matches `pattern`. */
static int file_is(const char *name, const char *pattern)
{
    const char *n = name, *p = pattern;
    while (*p != '\0') {
        if (*p == '*') {
            while (*n != '\0' && *n != '/' && *n != '@') {
                ++n;
            }
            ++p;
        } else if (*n == *p) {
            ++n, ++p;
        } else {
            return 0;
        }
    }
    return *n == '\0' || *n == '@' || strcmp(n, ".z") == 0 || strncmp(n, ".z@", 3) == 0;
}

static int from_piece(const Piece *piece, const char *file)
{
    if (file == NULL) {
        return 0;
    }
    for (int k = 0; k < 3 && piece->from[k] != NULL; ++k) {
        if (file_is(file, piece->from[k])) {
            return 1;
        }
    }
    return 0;
}

/* A piece's element on one layer: its cells as they were last drawn, and its
 * image. */
typedef struct Shown {
    int cells_x, cells_y, w, h; /* its top-left cell in the visible grid, and its size in cells */
    int room;                   /* how many cells the arrays hold */
    uint32_t *entries;          /* w * h: the map entry under each cell (0xffffffff: not the piece's) */
    uint8_t *chars;             /* w * h * 64: each cell's character as VRAM held it */
    uint32_t *hd;               /* w * h: the mod's tile drawn instead in each cell (tiles2d.h), 0 none */
    int image, image_w, image_h, image_scale;
    int hd_image1, hd_w, hd_h; /* the image of the mods' tiles in colour, + 1 (0: none), its size */
    int blocky;                /* BLOCKY: the image holds no mod's tile -- DS pixels made blocks of the scale */
} Shown;

static Shown shown[PIECE_COUNT][4];

/* HUDWHY (13 Dec, the architect's): why each HUD piece's picture is made again -- its map's entries changed
 * (the game showed other tiles), its tiles' bytes changed (the game wrote new graphics, an animation), a mod
 * tile, or its size; its sprites' attributes or pixels -- with the game file the first changed tile came from
 * and the picture's number (the `picture refills` line's ui:image:N). The `hud why` line each 300 frames.
 * Counted only. */
enum { HW_ENTRY, HW_CHARS, HW_HD, HW_SIZE, HW_SP_ATTR, HW_SP_PIX, HW_KINDS };
static uint32_t hw_count[PIECE_COUNT][HW_KINDS];
static int hw_image[PIECE_COUNT][2]; /* the bg picture's and a sprite's last picture number */
static char hw_origin[PIECE_COUNT][72];
static uint32_t hw_frames;
/* HUDWHY: the screens' turned (affine) sprites -- the DS turns them itself, so the port's 2D draws them each frame
 * from OAM: per OAM slot, the frames its turn (its parameter group's matrix) or its tile changed */
static uint32_t aff_turned[2][128], aff_tile[2][128], aff_seen[2][128], aff_last_m[2][128], aff_last_t[2][128];
static int aff_x[2][128], aff_y[2][128], aff_w[2][128], aff_h[2][128];
static void affine_census(void)
{
    static const uint8_t ow[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
    static const uint8_t oh[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
    for (int e = 0; e < 2; ++e) {
        const uint8_t *oam = (const uint8_t *)KHDAYS_W(0x07000000u + (uint32_t)e * 0x400u);
        for (int i = 0; i < 128; ++i) {
            const uint32_t a0 = (uint32_t)(oam[8 * i] | oam[8 * i + 1] << 8);
            const uint32_t a1 = (uint32_t)(oam[8 * i + 2] | oam[8 * i + 3] << 8);
            const uint32_t a2 = (uint32_t)(oam[8 * i + 4] | oam[8 * i + 5] << 8);
            if (!(a0 & 0x100u) || (a0 >> 14) == 3u) {
                continue; /* not turned */
            }
            const uint32_t g = (a1 >> 9) & 31u;
            uint32_t m = 0x811c9dc5u;
            for (int k = 0; k < 4; ++k) { /* the group's four parameters: attr3 of OAM entries 4g..4g+3 */
                const uint32_t v = (uint32_t)(oam[8 * (4 * g + (uint32_t)k) + 6] | oam[8 * (4 * g + (uint32_t)k) + 7] << 8);
                m = (m ^ v) * 16777619u;
            }
            if (aff_seen[e][i]++ > 0u) {
                aff_turned[e][i] += m != aff_last_m[e][i];
                aff_tile[e][i] += (a2 & 0x3ffu) != aff_last_t[e][i];
            }
            aff_last_m[e][i] = m, aff_last_t[e][i] = a2 & 0x3ffu;
            int x = (int)(a1 & 511u), y = (int)(a0 & 255u);
            aff_x[e][i] = x >= 256 ? x - 512 : x, aff_y[e][i] = y >= 192 ? y - 256 : y;
            aff_w[e][i] = ow[a0 >> 14][a1 >> 14] * ((a0 & 0x200u) ? 2 : 1);
            aff_h[e][i] = oh[a0 >> 14][a1 >> 14] * ((a0 & 0x200u) ? 2 : 1);
        }
    }
}

static void hud_why_log(void)
{
    for (int e = 0; e < 2; ++e) {
        for (int i = 0; i < 128; ++i) {
            if (aff_seen[e][i] > 30u) {
                khdays_log("hud why: turned sprite screen %d slot %d at %d,%d size %dx%d shown %u of 300 frames, "
                           "its turn changed %u, its tile %u",
                           e, i, aff_x[e][i], aff_y[e][i], aff_w[e][i], aff_h[e][i], aff_seen[e][i],
                           aff_turned[e][i], aff_tile[e][i]);
            }
        }
    }
    memset(aff_seen, 0, sizeof(aff_seen));
    memset(aff_turned, 0, sizeof(aff_turned));
    memset(aff_tile, 0, sizeof(aff_tile));
    for (int n = 0; n < PIECE_COUNT; ++n) {
        const uint32_t *c = hw_count[n];
        if (c[HW_ENTRY] + c[HW_CHARS] + c[HW_HD] + c[HW_SIZE] + c[HW_SP_ATTR] + c[HW_SP_PIX] == 0u) {
            continue;
        }
        khdays_log("hud why: %s bg picture ui:image:%d remade by map %u, tiles %u, mod %u, size %u; sprite "
                   "ui:image:%d remade by attrs %u, pixels %u (of 300 frames); new tiles from %s",
                   pieces_table[n].id, hw_image[n][0], c[HW_ENTRY], c[HW_CHARS], c[HW_HD], c[HW_SIZE],
                   hw_image[n][1], c[HW_SP_ATTR], c[HW_SP_PIX], hw_origin[n][0] ? hw_origin[n] : "-");
    }
    memset(hw_count, 0, sizeof(hw_count));
    memset(hw_origin, 0, sizeof(hw_origin));
}

/* The screen's cells, 33 x 25 so that a layer's fine scroll is covered: cell
 * (i, j) is the map cell under screen point (i * 8 - hofs % 8,
 * j * 8 - vofs % 8). */
#define GW 33
#define GH 25

static int grow(Shown *sh, int cells)
{
    if (sh->room < cells) {
        uint32_t *e = (uint32_t *)realloc(sh->entries, (size_t)cells * sizeof(uint32_t));
        uint8_t *c;
        if (e == NULL) {
            return 0;
        }
        sh->entries = e;
        c = (uint8_t *)realloc(sh->chars, (size_t)cells * 64u);
        if (c == NULL) {
            return 0;
        }
        sh->chars = c;
        e = (uint32_t *)realloc(sh->hd, (size_t)cells * sizeof(uint32_t));
        if (e == NULL) {
            return 0;
        }
        sh->hd = e;
        sh->room = cells;
        sh->w = sh->h = 0; /* to be drawn again */
    }
    return 1;
}

/* A mod's HD tile sheet drawing a cell's tile (khdays_tiles2d_bg_tile's word), or NULL. */
static const KhdaysTextureReplacement *hd_sheet(uint32_t word)
{
    const KhdaysTextureReplacement *r = word != 0u ? khdays_textures_replacement((int)(word >> 20) - 1) : NULL;
    return r != NULL && r->rgba != NULL && (r->info & KHDAYS_REPLACEMENT_TILES) != 0u &&
                   ((r->info >> 8) & 255u) != 0u && (r->info >> 16) != 0u
               ? r
               : NULL;
}

static int emit_piece(int index, int bg, const KhdaysBgLayer *l)
{
    const Piece *piece = &pieces_table[index];
    Shown *sh = &shown[index][bg];
    const int fx = l->hofs & 7, fy = l->vofs & 7, size = l->colors256 ? 64 : 32;
    const int scale = khdays_ui_scale();
    int i0 = GW, j0 = GH, i1 = -1, j1 = -1, there = piece->from[0] == NULL, changed = 0, w, h;
    KhdaysUiElement e;
    KhdaysUiElement party_box = {0};
    if (piece->party_slot && !khdays_ui_kh2_party_box(piece->party_slot, &party_box))
        return 0;
    if (piece->label && !khdays_ui_kh2_label_box(piece->label - 1, &party_box))
        return 0;
    /* the visible cells whose middle lies in the region */
    for (int j = 0; j < GH; ++j) {
        for (int i = 0; i < GW; ++i) {
            const int mx = i * 8 - fx + 4, my = j * 8 - fy + 4;
            const int inside = (piece->party_slot || piece->label)
                                   ? mx >= party_box.x && mx < party_box.x + party_box.w && my >= party_box.y &&
                                         my < party_box.y + party_box.h
                                   : mx >= piece->x0 && mx < piece->x1 && my >= piece->y0 && my < piece->y1;
            if (inside) {
                i0 = i < i0 ? i : i0, i1 = i > i1 ? i : i1;
                j0 = j < j0 ? j : j0, j1 = j > j1 ? j : j1;
            }
        }
    }
    if (i1 < 0) {
        return 0;
    }
    w = i1 - i0 + 1, h = j1 - j0 + 1;
    /* it is there while one of its cells shows a character from its files */
    for (int j = j0; j <= j1 && !there; ++j) {
        for (int i = i0; i <= i1 && !there; ++i) {
            const uint32_t entry = khdays_bg_map_entry(piece->screen, l, (l->hofs >> 3) + i, (l->vofs >> 3) + j);
            there = khdays_bg_cell_shows(piece->screen, l, entry) &&
                    from_piece(piece, khdays_bg_origin(piece->screen, l->chars + (entry & 0x3ffu) * (uint32_t)size));
        }
    }
    if (!there || !grow(sh, w * h)) {
        return 0;
    }
    int why_entry = 0, why_chars = 0, why_hd = 0, why_size = 0;
    if (sh->cells_x != i0 || sh->cells_y != j0 || sh->w != w || sh->h != h) {
        why_size = 1;
        sh->cells_x = i0, sh->cells_y = j0, sh->w = w, sh->h = h;
        memset(sh->entries, 0xff, (size_t)w * (size_t)h * sizeof(uint32_t));
        memset(sh->hd, 0, (size_t)w * (size_t)h * sizeof(uint32_t));
        changed = 1;
    }
    /* its cells as the map and VRAM hold them now (those another part stands for are not its) */
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            const int cx = ((l->hofs >> 3) + i0 + i) % l->wt, cy = ((l->vofs >> 3) + j0 + j) % l->ht;
            uint32_t entry = khdays_ui_cell_taken(piece->screen, bg, cx, cy)
                                 ? 0xffffffffu
                                 : khdays_bg_map_entry(piece->screen, l, cx, cy);
            if (piece->label && entry != 0xffffffffu && !khdays_ui_kh2_label_cell(piece->label - 1, entry))
                entry = 0xffffffffu;
            if (entry != 0xffffffffu &&
                (khdays_ui_kh2_hp_cell(piece->screen, bg, l, entry) || khdays_minimap_cell(piece->screen, bg, entry))) {
                khdays_ui_left_out_cell(KHDAYS_UI_HUD, piece->screen, bg, cx, cy);
                entry = 0xffffffffu;
            }
            uint8_t ch[64];
            uint32_t hd = 0u;
            memset(ch, 0, sizeof(ch));
            if (entry != 0xffffffffu) {
                const uint32_t at = l->chars + (entry & 0x3ffu) * (uint32_t)size;
                for (int k = 0; k < size; ++k) {
                    const uint8_t *b = khdays_bg_memory(piece->screen, at + (uint32_t)k);
                    ch[k] = b != NULL ? *b : 0;
                }
                hd = khdays_tiles2d_bg_tile(piece->screen, at); /* a mod's HD sheet draws the tile */
            }
            if (sh->entries[j * w + i] != entry || sh->hd[j * w + i] != hd ||
                memcmp(sh->chars + (size_t)(j * w + i) * 64u, ch, 64) != 0) {
                /* HUDWHY: which of the three changed */
                why_entry |= sh->entries[j * w + i] != entry;
                why_hd |= sh->hd[j * w + i] != hd;
                if (sh->entries[j * w + i] == entry && memcmp(sh->chars + (size_t)(j * w + i) * 64u, ch, 64) != 0) {
                    if (!why_chars && entry != 0xffffffffu && hw_origin[index][0] == '\0') {
                        const char *o = khdays_bg_origin(piece->screen, l->chars + (entry & 0x3ffu) * (uint32_t)size);
                        snprintf(hw_origin[index], sizeof(hw_origin[index]), "%s", o != NULL ? o : "?");
                    }
                    why_chars = 1;
                }
                sh->entries[j * w + i] = entry;
                sh->hd[j * w + i] = hd;
                memcpy(sh->chars + (size_t)(j * w + i) * 64u, ch, 64);
                changed = 1;
            }
        }
    }
    if (sh->image < 0 || sh->image_w != w * 8 * scale || sh->image_h != h * 8 * scale || sh->image_scale != scale) {
        khdays_ui_image_put(sh->image);
        sh->image = khdays_ui_image_get(w * 8 * scale, h * 8 * scale);
        sh->image_w = w * 8 * scale, sh->image_h = h * 8 * scale, sh->image_scale = scale;
        changed = 1;
    }
    if (sh->image < 0) {
        return 0;
    }
    if (changed) {
        hw_count[index][HW_ENTRY] += (uint32_t)why_entry; /* HUDWHY */
        hw_count[index][HW_CHARS] += (uint32_t)why_chars;
        hw_count[index][HW_HD] += (uint32_t)why_hd;
        hw_count[index][HW_SIZE] += (uint32_t)(why_size && !why_entry && !why_chars && !why_hd);
        hw_image[index][0] = sh->image;
        const int tw = w * 8 * scale, th = h * 8 * scale;
        uint32_t *texels, *colours = NULL;
        int coloured = 0;
        /* grey_index: a mod's tile in colour whose every shown texel is a grey in steps of 17 (0x11, 0x22 ... 0xff)
         * holds the game's 4-bit palette numbers drawn as greys (the HUD mod's partner faces; only a partner's piece): read as numbers,
         * the game's palette of the cell colours them, as an indexed sheet's */
        static uint8_t *grey_index;
        static int grey_room;
        if (grey_room < w * h) {
            uint8_t *grown = (uint8_t *)realloc(grey_index, (size_t)(w * h));
            if (grown != NULL) {
                grey_index = grown;
                grey_room = w * h;
            }
        }
        sh->blocky = 1;
        for (int c = 0; c < w * h; ++c) {
            const KhdaysTextureReplacement *r = sh->entries[c] != 0xffffffffu ? hd_sheet(sh->hd[c]) : NULL;
            int grey = 0;
            if (piece->party_slot && r != NULL && !(r->info & KHDAYS_REPLACEMENT_INDEXED) && !l->colors256 &&
                grey_room >= w * h) {
                const int rs = (int)((r->info >> 8) & 255u), cols = (int)(r->info >> 16);
                const uint32_t tile = sh->hd[c] & 0xfffffu;
                const int x0 = (int)(tile % (uint32_t)cols) * 8 * rs, y0 = (int)(tile / (uint32_t)cols) * 8 * rs;
                int shown = 0;
                uint32_t low = 255u, high = 0u;
                grey = 1;
                for (int y = 0; y < 8 * rs && grey; ++y) {
                    for (int x = 0; x < 8 * rs; ++x) {
                        const uint32_t t = r->rgba[(size_t)(y0 + y) * (size_t)r->width + (size_t)(x0 + x)];
                        const uint32_t a = t >> 24, red = t & 0xffu;
                        if (a == 0u) {
                            continue;
                        }
                        if (a != 0xffu || red != ((t >> 8) & 0xffu) || red != ((t >> 16) & 0xffu) || red % 17u != 0u) {
                            grey = 0;
                            break;
                        }
                        ++shown;
                        low = red < low ? red : low;
                        high = red > high ? red : high;
                    }
                }
                grey = grey && shown > 0 && low != high; /* two levels at least: a plain white tile is a colour's */
            }
            if (grey_room >= w * h) {
                grey_index[c] = (uint8_t)grey;
            }
            coloured |= r != NULL && !(r->info & KHDAYS_REPLACEMENT_INDEXED) && !grey;
            sh->blocky &= r == NULL; /* BLOCKY: a mod's tile at its own resolution is finer than the DS's pixels */
        }
        /* the mods' tiles in colour go in an image of their own, drawn over the piece's */
        if (coloured && (sh->hd_image1 == 0 || sh->hd_w != tw || sh->hd_h != th)) {
            if (sh->hd_image1 != 0) {
                khdays_ui_image_put(sh->hd_image1 - 1);
            }
            sh->hd_image1 = khdays_ui_image_get(tw, th) + 1;
            sh->hd_w = tw, sh->hd_h = th;
        } else if (!coloured && sh->hd_image1 != 0) {
            khdays_ui_image_put(sh->hd_image1 - 1);
            sh->hd_image1 = 0;
        }
        texels = khdays_ui_image_begin(sh->image);
        if (texels == NULL) {
            return 0;
        }
        if (sh->hd_image1 != 0) {
            colours = khdays_ui_image_begin(sh->hd_image1 - 1);
        }
        for (int ty = 0; ty < th; ++ty) {
            for (int tx = 0; tx < tw; ++tx) {
                const int px = tx / scale, py = ty / scale, c = (py / 8) * w + px / 8;
                const uint32_t entry = sh->entries[c];
                const uint8_t *ch = sh->chars + (size_t)c * 64u;
                const KhdaysTextureReplacement *r = entry != 0xffffffffu ? hd_sheet(sh->hd[c]) : NULL;
                uint32_t t = 0, colour = 0, v = 0;
                if (r != NULL) {
                    /* the mod's tile at its own resolution: its texel under this one's middle, the
                     * tile turned as the cell's entry turns it */
                    const int rs = (int)((r->info >> 8) & 255u), cols = (int)(r->info >> 16);
                    const uint32_t tile = sh->hd[c] & 0xfffffu;
                    int ux = ((tx - (px / 8) * 8 * scale) * 2 + 1) * rs / (2 * scale);
                    int uy = ((ty - (py / 8) * 8 * scale) * 2 + 1) * rs / (2 * scale);
                    ux = (entry & 0x400u) ? 8 * rs - 1 - ux : ux;
                    uy = (entry & 0x800u) ? 8 * rs - 1 - uy : uy;
                    {
                        const uint32_t s =
                            r->rgba[(size_t)((int)(tile / (uint32_t)cols) * 8 * rs + uy) * (size_t)r->width +
                                    (size_t)((int)(tile % (uint32_t)cols) * 8 * rs + ux)];
                        if (r->info & KHDAYS_REPLACEMENT_INDEXED) {
                            v = s & 0xffu;
                        } else if (grey_room >= w * h && grey_index[c]) {
                            v = (s >> 24) != 0u ? (s & 0xffu) / 17u : 0u; /* grey_index: the palette number */
                        } else {
                            colour = s; /* its own colour and alpha; nothing of the game's tile under it */
                        }
                    }
                } else if (entry != 0xffffffffu) {
                    const int ex = (entry & 0x400u) ? 7 - (px & 7) : px & 7;
                    const int ey = (entry & 0x800u) ? 7 - (py & 7) : py & 7;
                    v = !l->colors256 ? (ch[ey * 4 + ex / 2] >> ((ex & 1) * 4)) & 15u : ch[ey * 8 + ex];
                }
                if (v != 0 && entry != 0xffffffffu) {
                    const uint32_t pal = entry >> 12;
                    t = !l->colors256 ? KET_OPAQUE | (pal * 16u + v)
                                      : KET_OPAQUE | KET_EXTENDED | pal << KET_EXT_PAL_SHIFT | v;
                }
                texels[(size_t)ty * (size_t)tw + (size_t)tx] = t;
                if (colours != NULL) {
                    colours[(size_t)ty * (size_t)tw + (size_t)tx] = colour;
                }
            }
        }
        khdays_ui_image_end(sh->image);
        if (colours != NULL) {
            khdays_ui_image_end(sh->hd_image1 - 1);
        }
    }
    e.id = piece->id;
    e.screen = piece->screen;
    e.slot = (uint32_t)bg;
    e.x = (float)(i0 * 8 - fx);
    e.y = (float)(j0 * 8 - fy);
    e.w = (float)(w * 8);
    e.h = (float)(h * 8);
    e.image = sh->image;
    KhdaysUiElement hd_element = e;
    hd_element.slot = KES_DIRECT | (uint32_t)bg;
    hd_element.image = sh->hd_image1 - 1;
    int native_hp = piece->label ? khdays_ui_kh2_label_native(piece->label - 1, &e)
                    : piece->party_slot
                        ? khdays_ui_kh2_party_compose(piece->party_slot, &e, sh->hd_image1 ? &hd_element : NULL)
                        : bg == 3 && strcmp(piece->id, "hud.portrait") == 0 &&
                              khdays_ui_kh2_hp_compose(&e, sh->hd_image1 ? &hd_element : NULL);
    if (piece->label && sh->hd_image1)
        khdays_ui_kh2_label_native(piece->label - 1, &hd_element);
    if (strcmp(piece->id, "hud.info") == 0 && khdays_ui_information_active(piece->screen))
        native_hp = 1;
    if (strcmp(piece->id, "hud.mission") == 0 && khdays_ui_mission_panel_owns())
        native_hp = 1;
    /* a KH2 enemy's own command menu (Zexion's book) in the deck's place */
    if (bg == 3 && strcmp(piece->id, "hud.deck") == 0 && khdays_ui_command_image_compose(&e))
        native_hp = 1;
    if (!native_hp) {
        if (sh->blocky && e.image == sh->image && e.w == (float)(w * 8) && e.h == (float)(h * 8)) {
            e.slot |= KES_BLOCKY; /* BLOCKY: the piece's own image at its own size */
        }
        khdays_ui_emit(KHDAYS_UI_HUD, &e);
    }
    if (sh->hd_image1 != 0 && !native_hp) {
        /* given later, so above the piece's own image */
        e.slot = KES_DIRECT | (uint32_t)bg;
        e.image = sh->hd_image1 - 1;
        khdays_ui_emit(KHDAYS_UI_HUD, &e);
    }
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            if (sh->entries[j * w + i] != 0xffffffffu) {
                khdays_ui_left_out_cell(KHDAYS_UI_HUD, piece->screen, bg, ((l->hofs >> 3) + i0 + i) % l->wt,
                                        ((l->vofs >> 3) + j0 + j) % l->ht);
            }
        }
    }
    return 1;
}

/* --- A piece's sprites ---------------------------------------------------------------- */

/* A sprite of the piece's screen that the port draws: its image, kept by its
 * OAM entry and made again when what it draws changed. */
typedef struct Sprite {
    uint32_t attrs; /* attr0 | attr1 << 16 as last drawn (without the position) */
    uint32_t attr2;
    uint8_t *pixels; /* w * h palette indices as drawn last */
    int room, w, h;
    int image, image_scale;
} Sprite;

static Sprite sprites[2][128];
static char sprite_ids[PIECE_COUNT][48];

static const uint8_t *obj_memory(int engine, uint32_t address)
{
    const KhdaysVramPages *pages = khdays_vram_pages();
    const uint32_t size = engine ? 0x20000u : 0x40000u;
    const uint8_t *page;
    address %= size;
    page = pages->page[engine ? KHDAYS_AREA_BOBJ : KHDAYS_AREA_AOBJ][address / KHDAYS_VRAM_PAGE];
    return page != NULL ? page + address % KHDAYS_VRAM_PAGE : NULL;
}

static int gauge_obj_origin(int engine, uint32_t address)
{
    const uint8_t *at = obj_memory(engine, address);
    if (!at)
        return 0;
    for (int bank = 0; bank < KHDAYS_VRAM_BANKS; ++bank) {
        const uint8_t *base = khdays_vram_bank(bank);
        if (base && at >= base && at < base + khdays_vram_bank_size[bank]) {
            const char *file;
            u32 offset, run;
            return khdays_origin_of_bank(bank, (u32)(at - base), &file, &offset, &run) && strstr(file, "UI/btl/") &&
                   strstr(file, "main.p2");
        }
    }
    return 0;
}

/* Makes the sprites whose middle lies in a piece that is there into elements
 * in the sprites' slot of their priority (as compose.h kd_sprites draws
 * them), and leaves their entries out. Affine sprites, the sprite window's,
 * bitmaps and 8-bit ones in the extended palettes stay the game's. */
/* KHDAYS_UI_ALIKE: which of the 128 OBJs per engine the HUD's pieces actually used last time.
 * The probe used to memcmp all 0x400 bytes of OAM per engine, which the game's own sprites
 * (Sora, the enemies, the NPCs) rewrite every frame -- so the HUD replay could never hold in
 * gameplay, however static the HUD itself was. Only the OBJs a piece emitted or left out can
 * change what the HUD draws; the rest are the 3D scene's business, not the HUD's. */
static uint8_t hud_used_obj[2][128];

static void emit_sprites(int index, int there)
{
    static const uint8_t obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
    static const uint8_t obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
    const Piece *piece = &pieces_table[index];
    const int gauge_probe = strcmp(piece->id, "hud.portrait") == 0 &&
                            (khdays_ui_kh2_hp_ready() || khdays_ui_kh2_party_ready(1) || khdays_ui_kh2_party_ready(2) ||
                             khdays_ui_kh2_party_ready(3) || khdays_ui_kh2_enemy_ready());
    if (piece->label || (!there && !gauge_probe))
        return;
    const int engine = piece->screen;
    const uint8_t *oam = (const uint8_t *)KHDAYS_W(0x07000000u + (uint32_t)engine * 0x400u);
    const uint32_t dispcnt = IO32(engine ? 0x1000u : 0u);
    const int scale = khdays_ui_scale();
    KhdaysUiElement party_box = {0};
    if (piece->party_slot && !khdays_ui_kh2_party_box(piece->party_slot, &party_box))
        return;
    if (!(dispcnt & 0x1000u)) {
        return; /* the screen shows no sprites (DISPCNT bit 12 off) */
    }
    if (sprite_ids[index][0] == '\0') {
        snprintf(sprite_ids[index], sizeof(sprite_ids[index]), "%s.sprite", piece->id);
    }
    for (int i = 0; i < 128; ++i) {
        const uint32_t a0 = (uint32_t)(oam[8 * i] | oam[8 * i + 1] << 8);
        const uint32_t a1 = (uint32_t)(oam[8 * i + 2] | oam[8 * i + 3] << 8);
        const uint32_t a2 = (uint32_t)(oam[8 * i + 4] | oam[8 * i + 5] << 8);
        const uint32_t shape = a0 >> 14, size = a1 >> 14, mode = (a0 >> 10) & 3u;
        const int colors256 = (a0 >> 13) & 1;
        Sprite *sp = &sprites[engine][i];
        int w, h, x, y, changed = 0;
        KhdaysUiElement e;
        /* the sprites of a piece drawn in the port's own pictures (the mission panel's, the deck's under a KH2 enemy's
           command menu: its cursor) left out where they lie in it */
        const int owned = (strcmp(piece->id, "hud.mission") == 0 && khdays_ui_mission_panel_owns()) ||
                          (strcmp(piece->id, "hud.deck") == 0 && khdays_ui_command_image_owns());
        if (owned && shape < 3u && mode < 2u && ((a0 & 0x100u) || !(a0 & 0x200u))) {
            int sx = (int)(a1 & 511u), sy = (int)(a0 & 255u);
            sx = sx >= 256 ? sx - 512 : sx;
            sy = sy >= 192 ? sy - 256 : sy;
            int sw = obj_w[shape][size], sh = obj_h[shape][size];
            if ((a0 & 0x300u) == 0x300u) {
                sw *= 2;
                sh *= 2;
            }
            if (sx + sw / 2 >= piece->x0 && sx + sw / 2 < piece->x1 && sy + sh / 2 >= piece->y0 &&
                sy + sh / 2 < piece->y1) {
                khdays_ui_left_out_obj(KHDAYS_UI_HUD, engine, i);
                hud_used_obj[engine][i] = 1;
                continue;
            }
        }
        if ((a0 & 0x100u) || (a0 & 0x200u) || shape == 3u || mode >= 2u || (colors256 && (dispcnt & 0x80000000u))) {
            continue;
        }
        w = obj_w[shape][size], h = obj_h[shape][size];
        x = (int)(a1 & 0x1ffu), y = (int)(a0 & 0xffu);
        x = x >= 256 ? x - 512 : x;
        y = y >= 192 ? y - 256 : y;
        const int outside =
            piece->party_slot
                ? x + w / 2 < party_box.x || x + w / 2 >= party_box.x + party_box.w || y + h / 2 < party_box.y ||
                      y + h / 2 >= party_box.y + party_box.h + 8
                : x + w / 2 < piece->x0 || x + w / 2 >= piece->x1 || y + h / 2 < piece->y0 || y + h / 2 >= piece->y1;
        if (outside && (!gauge_probe || h != 8)) {
            continue;
        }
        if (outside) {
            const uint32_t tile = colors256 && !(dispcnt & 0x10u) ? a2 & 0x3feu : a2 & 0x3ffu;
            const uint32_t address = tile * ((dispcnt & 0x10u) ? 32u << ((dispcnt >> 20) & 3u) : 32u);
            if (!gauge_obj_origin(engine, address))
                continue;
        }
        uint8_t party_pixels[16 * 8];
        Sprite party_sprite = {0};
        if (piece->party_slot) {
            if (w != 16 || h != 8)
                continue;
            party_sprite.pixels = party_pixels;
            party_sprite.room = sizeof(party_pixels);
            memset(party_pixels, 0, sizeof(party_pixels));
            sp = &party_sprite;
        }
        if (sp->room < w * h) {
            uint8_t *grown = (uint8_t *)realloc(sp->pixels, (size_t)w * (size_t)h);
            if (grown == NULL) {
                continue;
            }
            sp->pixels = grown;
            sp->room = w * h;
            changed = 1;
        }
        int why_attr = 0;
        if (sp->w != w || sp->h != h || sp->attrs != ((a0 & ~0xffu) | (a1 & ~0x1ffu) << 16) || sp->attr2 != a2) {
            why_attr = 1;
            sp->w = w, sp->h = h;
            sp->attrs = (a0 & ~0xffu) | (a1 & ~0x1ffu) << 16;
            sp->attr2 = a2;
            changed = 1;
        }
        /* its pixels as kd_sprite_texel reads them */
        for (int ty = 0; ty < h; ++ty) {
            for (int tx = 0; tx < w; ++tx) {
                const uint32_t tile = a2 & 0x3ffu;
                uint32_t address;
                uint8_t v;
                const uint8_t *b;
                if (colors256) {
                    address = (dispcnt & 0x10u)
                                  ? tile * (32u << ((dispcnt >> 20) & 3u)) +
                                        ((uint32_t)(ty >> 3) * (uint32_t)(w >> 3) + (uint32_t)(tx >> 3)) * 64u
                                  : (tile & ~1u) * 32u + (uint32_t)(ty >> 3) * 1024u + (uint32_t)(tx >> 3) * 64u;
                    b = obj_memory(engine, address + (uint32_t)(ty & 7) * 8u + (uint32_t)(tx & 7));
                    v = b != NULL ? *b : 0;
                } else {
                    address = (dispcnt & 0x10u)
                                  ? tile * (32u << ((dispcnt >> 20) & 3u)) +
                                        ((uint32_t)(ty >> 3) * (uint32_t)(w >> 3) + (uint32_t)(tx >> 3)) * 32u
                                  : tile * 32u + (uint32_t)(ty >> 3) * 1024u + (uint32_t)(tx >> 3) * 32u;
                    b = obj_memory(engine, address + (uint32_t)(ty & 7) * 4u + (uint32_t)(tx & 7) / 2u);
                    v = b != NULL ? (uint8_t)((*b >> ((tx & 1) * 4)) & 15u) : 0;
                }
                if (sp->pixels[ty * w + tx] != v) {
                    sp->pixels[ty * w + tx] = v;
                    changed = 1;
                }
            }
        }
        if ((strcmp(piece->id, "hud.portrait") == 0 || piece->party_slot) &&
            (khdays_ui_kh2_hp_sprite(sp->pixels, w, h) || khdays_ui_kh2_enemy_sprite(sp->pixels, w, h))) {
            khdays_ui_left_out_obj(KHDAYS_UI_HUD, engine, i);
            continue;
        }
        if (piece->party_slot || outside || !there)
            continue; /* only the gauge's own OBJ copy is suppressed here */
        if (sp->image < 0 || sp->image_scale != scale) {
            khdays_ui_image_put(sp->image);
            sp->image = -1;
        }
        if (sp->image < 0) {
            sp->image = khdays_ui_image_get(w * scale, h * scale);
            sp->image_scale = scale;
            changed = 1;
        }
        if (sp->image < 0) {
            continue;
        }
        if (changed) {
            ++hw_count[index][why_attr ? HW_SP_ATTR : HW_SP_PIX]; /* HUDWHY */
            hw_image[index][1] = sp->image;
            uint32_t *texels = khdays_ui_image_begin(sp->image);
            const uint32_t pal = a2 >> 12;
            if (texels == NULL) {
                continue;
            }
            for (int py = 0; py < h; ++py) {
                for (int px = 0; px < w; ++px) {
                    const int sx0 = (a1 & 0x1000u) ? w - 1 - px : px, sy0 = (a1 & 0x2000u) ? h - 1 - py : py;
                    const uint32_t v = sp->pixels[sy0 * w + sx0];
                    const uint32_t t = v == 0 ? 0u : KET_OPAQUE | (colors256 ? v : pal * 16u + v);
                    for (int yy = 0; yy < scale; ++yy) {
                        uint32_t *out =
                            texels + (size_t)(py * scale + yy) * (size_t)(w * scale) + (size_t)px * (size_t)scale;
                        for (int xx = 0; xx < scale; ++xx) {
                            out[xx] = t;
                        }
                    }
                }
            }
            khdays_ui_image_end(sp->image);
        }
        e.id = sprite_ids[index];
        e.screen = engine;
        e.slot = KES_SPRITES | ((a2 >> 10) & 3u) | (mode == 1u ? 1u << KES_SEMI_SHIFT : 0u) |
                 KES_BLOCKY; /* BLOCKY: each of the sprite's pixels made a block of the scale above */
        e.x = (float)x;
        e.y = (float)y;
        e.w = (float)w;
        e.h = (float)h;
        e.image = sp->image;
        khdays_ui_emit(KHDAYS_UI_HUD, &e);
        khdays_ui_left_out_obj(KHDAYS_UI_HUD, engine, i);
        hud_used_obj[engine][i] = 1; /* the probe compares only the OBJs the HUD used */
    }
}

/* --- the unchanged-frame probe (KHDAYS_UI_ALIKE) -------------------------------------
 * Everything emit() asks of the DS, compared with what it was when it last emitted:
 * the palettes, each engine's display control, the sprites' OAM, and every BG layer
 * with the whole map its pieces read -- beside the marks its own overlays make of
 * themselves (minimap.cpp, kh2_hp_hud.cpp, the banners and gauges). 0: nothing moved,
 * its elements and left-out bits stand as they were (elements.c). */
/* KHDAYS_PROFILE: hud.c has no tracing helpers of its own; these mirror text.c's, gated on
 * KHDAYS_PROFILE_HUD so the diagnostics cost nothing in a normal build's run. */
static int hud_profiling(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHDAYS_PROFILE_HUD") != NULL;
    return on;
}

static void hud_say(const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    fprintf(stderr, "ui hud: %s\n", line);
    khdays_log("ui hud: %s", line);
#ifdef KHDAYS_SWITCH
    {
        extern void log_present(const char *fmt, ...);
        log_present("ui hud: %s", line);
    }
#endif
}

static unsigned hud_probe_version;
static int hud_probe_scale;
static uint32_t hud_probe_palette[2], hud_probe_dispcnt[2];
static int hud_probe_there[2][4];
static KhdaysBgLayer hud_probe_layer[2][4];
static uint8_t *hud_probe_map[2][4];
/* cpu_trim (hud_window.h): the tiles' bytes beside the map, for the narrow compare's window */
static uint8_t *hud_probe_chars[2][4];
extern int khdays_switch_cpu_trim_on(void); /* host/switch/compose2d_deko3d.c: cpu_trim's ab turn */
int khdays_ui_situation_plain(void);        /* ui/elements.h: a tutorial's or a movie's frames keep today's compare */
static uint8_t hud_probe_oam[2][0x400];

/* An OBJ the HUD did not use last time may since have moved into one of its pieces, and then it
 * must be drawn. Same visibility and centre-point tests as emit_sprites, for the unused OBJs
 * only; anything it finds defeats the replay so emit() picks it up. */
static int hud_obj_entered(int engine)
{
    static const uint8_t obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
    static const uint8_t obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
    const uint8_t *oam = (const uint8_t *)KHDAYS_W(0x07000000u + (uint32_t)engine * 0x400u);
    const uint32_t dispcnt = IO32(engine ? 0x1000u : 0u);
    if (!(dispcnt & 0x1000u))
        return 0; /* no sprites shown on this screen at all */
    for (int i = 0; i < 128; ++i) {
        if (hud_used_obj[engine][i])
            continue; /* already compared byte for byte in hud_probe */
        const uint32_t a0 = (uint32_t)(oam[8 * i] | oam[8 * i + 1] << 8);
        const uint32_t a1 = (uint32_t)(oam[8 * i + 2] | oam[8 * i + 3] << 8);
        const uint32_t shape = a0 >> 14, size = a1 >> 14, mode = (a0 >> 10) & 3u;
        const int colors256 = (a0 >> 13) & 1;
        if ((a0 & 0x100u) || (a0 & 0x200u) || shape == 3u || mode >= 2u ||
            (colors256 && (dispcnt & 0x80000000u)))
            continue; /* hidden, or a kind emit_sprites never draws */
        int x = (int)(a1 & 0x1ffu), y = (int)(a0 & 0xffu);
        x = x >= 256 ? x - 512 : x;
        y = y >= 192 ? y - 256 : y;
        const int w = obj_w[shape][size], h = obj_h[shape][size];
        for (int n = 0; n < PIECE_COUNT; ++n) {
            const Piece *piece = &pieces_table[n];
            if (piece->screen != engine || piece->label || piece->party_slot)
                continue; /* labels draw no OBJs; the party pieces use their own box */
            if (x + w / 2 >= piece->x0 && x + w / 2 < piece->x1 && y + h / 2 >= piece->y0 &&
                y + h / 2 < piece->y1)
                return 1;
        }
    }
    return 0;
}

static int hud_probe(void)
{
    /* KHDAYS_PROFILE: the probe compares a lot at once (palettes, display control, all of OAM,
     * every BG layer and its whole map). Without naming the check that moved there is no way to
     * tell a HUD that genuinely changed from one defeated by the game's own sprites animating. */
    if (khdays_ui_part_version(KHDAYS_UI_HUD) != hud_probe_version || khdays_ui_scale() != hud_probe_scale) {
        if (hud_profiling())
            hud_say("hud_probe: defeated by version/scale");
        return 1;
    }
    for (int e = 0; e < 2; ++e) {
        if (khdays_ui_palette_hash(e) != hud_probe_palette[e] || IO32(e ? 0x1000u : 0u) != hud_probe_dispcnt[e]) {
            if (hud_profiling())
                hud_say("hud_probe: defeated by palette/dispcnt (engine %d)", e);
            return 1;
        }
        /* Only the OBJs the HUD used can change what it draws. The game's own sprites animate
         * every frame, so comparing all of OAM (as this did) meant the replay never held.
         * hud_used_obj is from the last emit; an OBJ it does not mark was outside every piece
         * then. One that has since moved *into* a piece is caught by hud_obj_entered() below. */
        const uint8_t *oam = (const uint8_t *)KHDAYS_W(0x07000000u + (uint32_t)e * 0x400u);
        for (int i = 0; i < 128; ++i) {
            if (!hud_used_obj[e][i])
                continue;
            if (memcmp(oam + 8 * i, hud_probe_oam[e] + 8 * i, 8) != 0) {
                if (hud_profiling()) {
                    static int said_oam;
                    if (!said_oam) {
                        said_oam = 1;
                        hud_say("hud_probe: defeated by a used OBJ (engine %d obj %d)", e, i);
                    }
                }
                return 1;
            }
        }
        if (hud_obj_entered(e)) {
            if (hud_profiling()) {
                static int said_enter;
                if (!said_enter) {
                    said_enter = 1;
                    hud_say("hud_probe: defeated by an OBJ newly inside a piece (engine %d)", e);
                }
            }
            return 1;
        }
        for (int bg = 0; bg < 4; ++bg) {
            KhdaysBgLayer l;
            const int there = khdays_bg_text_layer(e, bg, &l);
            if (there != hud_probe_there[e][bg] ||
                (there && memcmp(&l, &hud_probe_layer[e][bg], sizeof(l)) != 0)) {
                if (hud_profiling()) {
                    static const char *said_layer;
                    const char *which = there != hud_probe_there[e][bg] ? "presence" :
                        l.map != hud_probe_layer[e][bg].map ? "map-base" :
                        l.chars != hud_probe_layer[e][bg].chars ? "chars-base" :
                        l.wt != hud_probe_layer[e][bg].wt ? "wt" :
                        l.ht != hud_probe_layer[e][bg].ht ? "ht" :
                        l.hofs != hud_probe_layer[e][bg].hofs ? "hofs" :
                        l.vofs != hud_probe_layer[e][bg].vofs ? "vofs" :
                        l.colors256 != hud_probe_layer[e][bg].colors256 ? "colors256" : "priority";
                    if (which != said_layer) {
                        said_layer = which;
                        hud_say("hud_probe: defeated by layer %s (engine %d bg %d)", which, e, bg);
                    }
                }
                return 1;
            }
            if (there) {
                const uint8_t *map = khdays_bg_memory(e, l.map);
                int same;
                if (khdays_switch_cpu_trim_on() && khdays_ui_situation_plain()) {
                    /* cpu_trim's cut (hud_window.h): the window of entries the pieces read at this
                     * scroll, and the tiles those entries point at -- a write anywhere else in the
                     * layer cannot change what a piece emits and must not cost the emit. A
                     * tutorial's or a movie's frames take today's compare below */
                    const uint8_t *chars = khdays_bg_memory(e, l.chars);
                    same = map != NULL && chars != NULL && hud_probe_map[e][bg] != NULL &&
                           hud_probe_chars[e][bg] != NULL &&
                           khdays_hud_window_same(hud_probe_map[e][bg], map, l.wt, l.ht, l.hofs, l.vofs,
                                                  hud_probe_chars[e][bg], chars, KHDAYS_HUD_CHARS_SPAN);
                } else {
                    same = map != NULL &&
                           memcmp(map, hud_probe_map[e][bg], (size_t)l.wt * (size_t)l.ht * 2u) == 0;
                }
                if (!same) {
                    if (hud_profiling()) {
                        static int said_map;
                        if (!said_map) {
                            said_map = 1;
                            hud_say("hud_probe: defeated by map contents (engine %d bg %d)", e, bg);
                        }
                    }
                    return 1;
                }
            }
        }
    }
    return 0;
}

static void hud_probe_take(void)
{
    hud_probe_version = khdays_ui_part_version(KHDAYS_UI_HUD);
    hud_probe_scale = khdays_ui_scale();
    for (int e = 0; e < 2; ++e) {
        hud_probe_palette[e] = khdays_ui_palette_hash(e);
        hud_probe_dispcnt[e] = IO32(e ? 0x1000u : 0u);
        memcpy(hud_probe_oam[e], KHDAYS_W(0x07000000u + (uint32_t)e * 0x400u), 0x400);
        for (int bg = 0; bg < 4; ++bg) {
            const int there = khdays_bg_text_layer(e, bg, &hud_probe_layer[e][bg]);
            hud_probe_there[e][bg] = there;
            if (!there) {
                continue;
            }
            const size_t bytes = (size_t)hud_probe_layer[e][bg].wt * (size_t)hud_probe_layer[e][bg].ht * 2u;
            const uint8_t *map = khdays_bg_memory(e, hud_probe_layer[e][bg].map);
            uint8_t *grown = map != NULL ? (uint8_t *)realloc(hud_probe_map[e][bg], bytes) : NULL;
            if (grown == NULL) {
                hud_probe_there[e][bg] = 0; /* no room to hold it: the part is asked again */
                continue;
            }
            hud_probe_map[e][bg] = grown;
            memcpy(hud_probe_map[e][bg], map, bytes);
            /* cpu_trim's narrow compare also holds the tiles' bytes (hud_window.h); only kept while
             * the cut runs (the save costs 64 KB a layer), so a window that starts with the lever's
             * ab turn takes today's compare until the first re-emit keeps them */
            if (khdays_switch_cpu_trim_on() && khdays_ui_situation_plain()) {
                const uint8_t *chars = khdays_bg_memory(e, hud_probe_layer[e][bg].chars);
                uint8_t *grown_chars = chars != NULL ? (uint8_t *)realloc(hud_probe_chars[e][bg], KHDAYS_HUD_CHARS_SPAN) : NULL;
                if (grown_chars != NULL) {
                    hud_probe_chars[e][bg] = grown_chars;
                    memcpy(hud_probe_chars[e][bg], chars, KHDAYS_HUD_CHARS_SPAN);
                } else {
                    free(hud_probe_chars[e][bg]);
                    hud_probe_chars[e][bg] = NULL;
                }
            } else {
                free(hud_probe_chars[e][bg]);
                hud_probe_chars[e][bg] = NULL;
            }
        }
    }
}

static void emit(void)
{
    static KhdaysSteps steps;
    khdays_steps_begin(&steps);
    affine_census();
    if (++hw_frames >= 300u) { /* HUDWHY: the lines each 300 frames */
        hw_frames = 0u;
        hud_why_log();
    }
    memset(hud_used_obj, 0, sizeof(hud_used_obj)); /* rebuilt below; the probe reads it */
    khdays_steps_step(&steps, "start");
    khdays_minimap_emit();
    khdays_steps_step(&steps, "minimap");
    khdays_ui_kh2_enemy_emit();
    khdays_ui_kh2_mission_2d_emit(); /* the port's: a KH2 boss's mission's timer and counters */
    khdays_ui_kh2_hp_prepare();
    khdays_ui_kh2_party_prepare();
    khdays_ui_kh2_labels_prepare();
    khdays_ui_character_portraits_prepare(); /* a mod's character's own, before the KH2 one takes the cells */
    khdays_ui_kh2_portrait_prepare();
    khdays_steps_step(&steps, "kh2 parts");
    int party_there = 0;
    for (int n = 0; n < PIECE_COUNT; ++n) {
        int there = 0;
        for (int bg = 0; bg < 4; ++bg) {
            KhdaysBgLayer l;
            if (((pieces_table[n].layers >> bg) & 1u) && khdays_bg_text_layer(pieces_table[n].screen, bg, &l)) {
                there |= emit_piece(n, bg, &l);
            }
        }
        if (there || strcmp(pieces_table[n].id, "hud.portrait") == 0) {
            emit_sprites(n, there);
        }
        khdays_steps_step(&steps, pieces_table[n].id);
        if (there && strcmp(pieces_table[n].id, "hud.mission") == 0 && !khdays_ui_mission_panel_owns()) {
            khdays_ui_badges_emit(); /* the port's own addition to the panel, above it */
            khdays_steps_step(&steps, "badges");
        }
        party_there |= there && strcmp(pieces_table[n].id, "hud.portrait") == 0;
    }
    khdays_ui_character_portraits_emit();
    khdays_steps_step(&steps, "portraits");
    khdays_ui_kh2_portrait_emit();
    khdays_ui_kh2_labels_emit();
    khdays_ui_player_names_emit(party_there); /* the port's: the players' names in multiplayer */
    khdays_ui_reaction_command_emit();        /* the port's: a KH2 enemy's reaction command offered */
    khdays_ui_crowns_emit();                  /* the port's: the crowns on the story's day list */
    khdays_ui_save_numbers_emit();            /* the port's: the files' numbers on the game's save lists */
    khdays_ui_autosave_notice_emit();         /* the port's: an autosave written or failed */
    khdays_ui_room_icons_emit();              /* the port's: the rooms' signal and lock on the game's list */
    khdays_steps_step(&steps, "the port's own");
    hud_probe_take(); /* what its inputs are now, for the frames that hold */
    khdays_steps_step(&steps, "probe");
    khdays_steps_end(&steps, "HUD", 8.0);
}

void khdays_ui_hud_init(void)
{
    const char *text = getenv("KHDAYS_TRACE_HUD");
    int room = 0;
    for (int n = 0; n < PIECE_COUNT; ++n) {
        for (int bg = 0; bg < 4; ++bg) {
            shown[n][bg].image = -1;
        }
    }
    for (int e = 0; e < 2; ++e) {
        for (int i = 0; i < 128; ++i) {
            sprites[e][i].image = -1;
        }
    }
    khdays_ui_register(KHDAYS_UI_HUD, emit);
    khdays_ui_register_probe(KHDAYS_UI_HUD, hud_probe);
    if (khdays_ui_mode(KHDAYS_UI_HUD) != KHDAYS_UI_OFF) {
        khdays_origin_want(); /* whether a piece is there depends on its characters' files */
    }
    for (const char *s = text; s != NULL && *s != '\0';) {
        char *end;
        const unsigned long f = strtoul(s, &end, 10);
        if (end == s) {
            break;
        }
        if (trace_count == room) {
            uint32_t *grown;
            room = room ? room * 2 : 8;
            grown = (uint32_t *)realloc(trace_frames, (size_t)room * sizeof(uint32_t));
            if (grown == NULL) {
                return;
            }
            trace_frames = grown;
        }
        trace_frames[trace_count++] = (uint32_t)f;
        khdays_origin_want(); /* the tiles' files are reported with the groups */
        s = end;
        while (*s == ' ' || *s == ',') {
            ++s;
        }
    }
}

/* A group's tiles by file: each file once, with a count (the list grows). */
typedef struct FileCount {
    const char *file;
    int cells;
} FileCount;

static FileCount *files;
static int file_count, file_room;

static void count_file(const char *file)
{
    for (int i = 0; i < file_count; ++i) {
        if (files[i].file == file || (file != NULL && files[i].file != NULL && strcmp(files[i].file, file) == 0)) {
            ++files[i].cells;
            return;
        }
    }
    if (file_count == file_room) {
        const int room = file_room ? file_room * 2 : 8;
        FileCount *grown = (FileCount *)realloc(files, (size_t)room * sizeof(FileCount));
        if (grown == NULL) {
            return;
        }
        files = grown;
        file_room = room;
    }
    files[file_count].file = file;
    files[file_count].cells = 1;
    ++file_count;
}

static void trace_layer(uint32_t frame, int engine, int bg, const KhdaysBgLayer *l)
{
    static uint32_t entries[GH][GW]; /* (static: at VBlank the stack is the game's, so keep it small) */
    static int group[GH][GW];
    static int stack[GW * GH][2];
    int groups = 0;
    const int fx = l->hofs & 7, fy = l->vofs & 7;
    for (int j = 0; j < GH; ++j) {
        for (int i = 0; i < GW; ++i) {
            const uint32_t e = khdays_bg_map_entry(engine, l, (l->hofs >> 3) + i, (l->vofs >> 3) + j);
            entries[j][i] = e;
            group[j][i] = khdays_bg_cell_shows(engine, l, e) ? 0 : -1;
        }
    }
    for (int j = 0; j < GH; ++j) {
        for (int i = 0; i < GW; ++i) {
            int x0 = i, y0 = j, x1 = i, y1 = j, cells = 0, sp = 0;
            uint32_t tmin = 0x3ff, tmax = 0, pals = 0;
            if (group[j][i] != 0) {
                continue;
            }
            ++groups;
            group[j][i] = groups;
            file_count = 0;
            stack[sp][0] = i, stack[sp][1] = j, ++sp;
            while (sp > 0) {
                const int ci = stack[sp - 1][0], cj = stack[sp - 1][1];
                const uint32_t e = entries[cj][ci];
                --sp;
                ++cells;
                x0 = ci < x0 ? ci : x0, x1 = ci > x1 ? ci : x1;
                y0 = cj < y0 ? cj : y0, y1 = cj > y1 ? cj : y1;
                tmin = (e & 0x3ffu) < tmin ? (e & 0x3ffu) : tmin;
                tmax = (e & 0x3ffu) > tmax ? (e & 0x3ffu) : tmax;
                pals |= 1u << (e >> 12);
                count_file(khdays_bg_origin(engine, l->chars + (e & 0x3ffu) * (l->colors256 ? 64u : 32u)));
                for (int d = 0; d < 4; ++d) {
                    const int ni = ci + (d == 0) - (d == 1), nj = cj + (d == 2) - (d == 3);
                    if (ni >= 0 && ni < GW && nj >= 0 && nj < GH && group[nj][ni] == 0) {
                        group[nj][ni] = groups;
                        stack[sp][0] = ni, stack[sp][1] = nj, ++sp;
                    }
                }
            }
            {
                char line[1024];
                size_t at;
                const int px0 = x0 * 8 - fx, py0 = y0 * 8 - fy, px1 = (x1 + 1) * 8 - fx, py1 = (y1 + 1) * 8 - fy;
                snprintf(line, sizeof(line),
                         "hud: frame %u, engine %c BG%d (priority %d): dots %d,%d-%d,%d, map cells %d,%d %dx%d, %d "
                         "cells, characters %u-%u, palettes %04x",
                         frame, engine ? 'B' : 'A', bg, l->priority, px0, py0, px1, py1, ((l->hofs >> 3) + x0) % l->wt,
                         ((l->vofs >> 3) + y0) % l->ht, x1 - x0 + 1, y1 - y0 + 1, cells, tmin, tmax, pals);
                at = strlen(line);
                for (int k = 0; k < file_count && at < sizeof(line) - 1; ++k) {
                    at += (size_t)snprintf(line + at, sizeof(line) - at, "%s %s x%d", k ? "," : "; from",
                                           files[k].file != NULL ? files[k].file : "(no file)", files[k].cells);
                }
                fprintf(stderr, "%s\n", line);
                khdays_log("%s", line);
            }
        }
    }
}

void khdays_ui_hud_vblank(uint32_t frame)
{
    int listed = 0;
    for (int n = 0; n < trace_count && !listed; ++n) {
        listed = trace_frames[n] == frame;
    }
    if (!listed) {
        return;
    }
    for (int engine = 0; engine < 2; ++engine) {
        for (int bg = 0; bg < 4; ++bg) {
            KhdaysBgLayer l;
            if (khdays_bg_text_layer(engine, bg, &l)) {
                trace_layer(frame, engine, bg, &l);
            }
        }
    }
}
