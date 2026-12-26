/* A mod's polygons into a list (khdays_g3d_mod_polygon): clipped at the near plane with their true
 * depth, sky layers behind everything in painting order, nothing lost at the far plane, vertex alpha
 * kept; a KH2 effect's triangles drawn within a model's draw leave its polygons' keys as they were. The
 * clip space is Days's field's: z = w - 0.2 (near plane at w 0.1, no far plane).
 *   ctest --test-dir build/port/obj-x64 -R khdays-mod-polygon --output-on-failure */
#include "../gfx/g3d.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);                                                    \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* A point of the field's clip space: x and y, and its distance w. */
static KhdaysG3dClipVertex at(float x, float y, float w)
{
    const KhdaysG3dClipVertex v = {x, y, w - 0.2f, w, 31, 31, 31, 0, 0, 1};
    return v;
}

static const uint32_t BOTH_SIDES = (31u << 16) | 0xc0u;

static void sequence_hud_bounds(void)
{
    const KhdaysG3dClipVertex box[4] = {{-0.9f, 1.2f, -0.95f, 1, 63, 63, 63, 0, 0, 1},
                                        {-0.5f, 1.2f, -0.95f, 1, 63, 63, 63, 128, 0, 1},
                                        {-0.5f, 0.7f, -0.95f, 1, 63, 63, 63, 128, 128, 1},
                                        {-0.9f, 0.7f, -0.95f, 1, 63, 63, 63, 0, 128, 1}};
    for (int kind = 0; kind < 3; ++kind) {
        khdays_g3d_reset();
        khdays_g3d_set_hud(kind != 0);
        if (kind == 2)
            khdays_g3d_mod_polygon(box, 4, BOTH_SIDES, 0, 7, 1, 0);
        else
            khdays_g3d_sequence_polygon(box, 4, BOTH_SIDES, 7, 20);
        const uint32_t swap = 0;
        khdays_g3d_command(0x50, &swap);
        khdays_g3d_vblank();
        const KhdaysG3dList *list = khdays_g3d_shown();
        CHECK(list->npolys == 1);
        if (list->npolys == 1)
            CHECK(kind == 1 ? list->polys[0].ymin < -19 : list->polys[0].ymin >= 0);
        KhdaysG3dList replay = {0};
        CHECK(khdays_g3d_finish(list, NULL, &replay));
        CHECK(replay.npolys == 1);
        if (replay.npolys == 1)
            CHECK(kind == 1 ? replay.polys[0].ymin < -19 : replay.polys[0].ymin >= 0);
        khdays_g3d_list_free(&replay);
    }
}

static void native_triangle(unsigned alpha, unsigned id)
{
    const uint32_t attr = (alpha << 16) | (id << 24) | 0xc0u, begin = 0;
    const uint32_t vertices[3][2] = {{0xf800f800u, 0}, {0xf8000800u, 0}, {0x08000000u, 0}};
    khdays_g3d_command(0x29, &attr);
    khdays_g3d_command(0x40, &begin);
    for (int i = 0; i < 3; ++i)
        khdays_g3d_command(0x23, vertices[i]);
    khdays_g3d_command(0x41, NULL);
}

/* dual_ds_models: a replaced model's own polygons keep KHDAYS_G3D_CAPTURE_ONLY in the list drawn, in the one before
 * clipping and in a list finished again from it, a clipped one and one past the DS's RAM too; the game's other polygons
 * and the mod's never have it. */
static void capture_only(void)
{
    const KhdaysG3dClipVertex v[3] = {at(-5, -5, 10), at(5, -5, 10), at(0, 5, 10)};
    const uint32_t swap = 0;
    const int many = 2100; /* past KHDAYS_G3D_DS_POLYS */
    khdays_g3d_reset();
    native_triangle(31, 1); /* the room's */
    khdays_g3d_set_capture_only(1);
    for (int i = 0; i < many; ++i)
        native_triangle(31, 2);
    khdays_g3d_set_capture_only(0);
    khdays_g3d_mod_polygon(v, 3, BOTH_SIDES, 0, -1, 0, 0);
    native_triangle(31, 3);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *l = khdays_g3d_shown();
    KhdaysG3dList again = {0};
    CHECK(khdays_g3d_finish(l, NULL, &again));
    const KhdaysG3dList *lists[2] = {l, &again};
    for (int k = 0; k < 2; ++k) {
        int marked = 0, wrong = 0, beyond = 0;
        for (int i = 0; i < lists[k]->npolys; ++i) {
            const KhdaysG3dPolygon *p = &lists[k]->polys[i];
            const int ds_body = (p->flags & KHDAYS_G3D_MOD) == 0 && (p->attr >> 24 & 63u) == 2u;
            const int has = (p->flags & KHDAYS_G3D_CAPTURE_ONLY) != 0;
            marked += has;
            beyond += has && (p->flags & KHDAYS_G3D_BEYOND_DS) != 0;
            wrong += has != ds_body;
        }
        CHECK(lists[k]->npolys == many + 3);
        CHECK(marked == many && wrong == 0 && beyond > 0);
    }
    int marked = 0;
    for (int i = 0; i < l->npre; ++i)
        marked += (l->pre[i].flags & KHDAYS_G3D_CAPTURE_ONLY) != 0;
    CHECK(marked == many);
    khdays_g3d_list_free(&again);
    khdays_g3d_reset();
}

static void marker_order(void)
{
    khdays_g3d_reset();
    khdays_g3d_set_marker(1);
    native_triangle(31, 1);
    khdays_g3d_set_marker(0);
    native_triangle(16, 2);
    khdays_g3d_set_marker(1);
    const KhdaysG3dClipVertex v[3] = {at(-5, -5, 10), at(5, -5, 10), at(0, 5, 10)};
    khdays_g3d_sequence_polygon(v, 3, BOTH_SIDES | (5u << 24), 7, 19);
    khdays_g3d_set_marker(0);
    native_triangle(31, 3);
    const uint32_t swap = 0;
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *shown = khdays_g3d_shown();
    CHECK(shown->npolys == 4);
    for (unsigned sort = 0; sort < 2; ++sort) {
        KhdaysG3dList seed = *shown, replay = {0};
        seed.swap_params = sort;
        CHECK(khdays_g3d_finish(&seed, NULL, &replay));
        CHECK(replay.npolys == 4);
        for (int i = 0; i < replay.npolys; ++i) {
            const KhdaysG3dPolygon *p = &replay.polys[i];
            CHECK(((p->flags & KHDAYS_G3D_MARKER) != 0) == (i >= 2));
            CHECK(!(p->flags & (KHDAYS_G3D_HUD | KHDAYS_G3D_OVER_2D)));
        }
        CHECK(((replay.polys[2].attr >> 24) & 63u) == 1);
        CHECK(replay.polys[3].pltt == 19);
        khdays_g3d_list_free(&replay);
    }
}

/* A texture set apart from a model's draw carries its bank in PLTT_BASE above the DS's 13 bits
 * (runtime/display/texture_banks.h): its polygon is drawn from the bank with the palette's own bits; the next
 * texture, untagged, is the DS's VRAM's again. */
static void banked_pltt(void)
{
    const uint32_t param = 0x20u | 4u << 26; /* 256 colours */
    const uint32_t tagged = 0x2u | KHDAYS_G3D_PLTT_BANK_TAG | 3u << 16, plain = 0x2u, swap = 0;
    khdays_g3d_reset();
    khdays_g3d_command(0x2a, &param);
    khdays_g3d_command(0x2b, &tagged);
    native_triangle(31, 1);
    khdays_g3d_command(0x2a, &param);
    khdays_g3d_command(0x2b, &plain);
    native_triangle(31, 2);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *l = khdays_g3d_shown();
    CHECK(l->npolys == 2);
    for (int i = 0; i < l->npolys; ++i) {
        const KhdaysG3dPolygon *p = &l->polys[i];
        const int banked = ((p->attr >> 24) & 63u) == 1;
        CHECK(p->pltt == 2);
        CHECK(p->replacement == (banked ? KHDAYS_G3D_BANK_REPLACEMENT(3) : -1));
    }
}

/* The polygon `n` of the list shown: its nearest and farthest depth (z / w). */
/* A KH2 enemy's effects are drawn with its model (in its model's draw), as many triangles as their tick has:
 * the model's polygons keep their places in the draw whatever the effects' count, the effects' are keyed as
 * loose ones -- the picture between two lists (g3d_interp.c) took a model's triangle for another as an
 * effect grew, and Cerberus came apart in pieces as it landed. */
static void effect_keys(void)
{
    static const int resource = 0;
    const KhdaysG3dClipVertex model[3] = {at(-1, -1, 10), at(1, -1, 10), at(0, 1, 10)};
    const KhdaysG3dClipVertex spark[3] = {at(-0.1f, 0, 5), at(0.1f, 0, 5), at(0, 0.2f, 5)};
    for (int sparks = 1; sparks <= 3; sparks += 2) {
        khdays_g3d_reset();
        khdays_g3d_draw_begin(&resource);
        khdays_g3d_mod_polygon(model, 3, BOTH_SIDES, 0, -1, 0, 0);
        for (int k = 0; k < sparks; ++k)
            khdays_g3d_effect_polygon(spark, 3, -1, 0x48, 0);
        khdays_g3d_mod_polygon(model, 3, BOTH_SIDES, 0, -1, 0, 0);
        khdays_g3d_draw_end();
        const uint32_t swap = 0;
        khdays_g3d_command(0x50, &swap);
        khdays_g3d_vblank();
        const KhdaysG3dList *l = khdays_g3d_shown();
        CHECK(l != NULL && l->npre == 2 + sparks);
        if (l == NULL || l->npre != 2 + sparks)
            continue;
        uint32_t ordinal = 0;
        for (int32_t i = 0; i < l->npre; ++i) {
            if (l->pre[i].flags & KHDAYS_G3D_EFFECT) {
                CHECK(l->pre_info[i].draw == 0); /* none of the model's */
            } else {
                CHECK(l->pre_info[i].draw != 0 && l->pre_info[i].ordinal == ordinal++);
            }
        }
    }
}

static int depths(const KhdaysG3dList *l, int n, float *nearest, float *farthest)
{
    if (n >= l->npolys) {
        return 0;
    }
    const KhdaysG3dPolygon *p = &l->polys[n];
    *nearest = 2, *farthest = -2;
    for (int i = 0; i < p->count; ++i) {
        const float z = l->verts[p->first + i].z;
        *nearest = z < *nearest ? z : *nearest;
        *farthest = z > *farthest ? z : *farthest;
    }
    return 1;
}

/* A tint (khdays_g3d_set_tint: KH2's lights) multiplies the colours of the game's polygons and the mods' drawn while
 * it is on, held to 63, never the HUD's nor KH2's effects'; reset leaves none. */
static void tinted(void)
{
    const KhdaysG3dClipVertex v[3] = {at(-5, -5, 10), at(5, -5, 10), at(0, 5, 10)}; /* 31 each */
    const uint32_t swap = 0, colour = 31u | 31u << 5 | 31u << 10;
    khdays_g3d_reset();
    khdays_g3d_set_tint(0.5f, 1.0f, 3.0f);
    khdays_g3d_mod_polygon(v, 3, BOTH_SIDES, 0, -1, 0, 0);
    khdays_g3d_command(0x20, &colour); /* a game polygon's colour: 31 (63 in 6 bits) */
    native_triangle(31, 1);
    khdays_g3d_set_hud(1);
    khdays_g3d_mod_polygon(v, 3, BOTH_SIDES, 0, -1, 0, 0);
    khdays_g3d_set_hud(0);
    khdays_g3d_effect_polygon(v, 3, -1, 0x44, 0);
    khdays_g3d_set_tint(1.0f, 1.0f, 1.0f);
    khdays_g3d_mod_polygon(v, 3, BOTH_SIDES, 0, -1, 0, 0);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *l = khdays_g3d_shown();
    CHECK(l->npolys == 5);
    int tinted_mods = 0, plain = 0, games = 0;
    for (int i = 0; i < l->npolys; ++i) {
        const KhdaysG3dPolygon *p = &l->polys[i];
        const KhdaysG3dVertex *o = &l->verts[p->first];
        if (!(p->flags & KHDAYS_G3D_MOD)) {
            ++games; /* 63 x 0.5 rounded; 63 x 3 held to 63 */
            CHECK(o->r == 32.0f && o->g == 63.0f && o->b == 63.0f);
        } else if (o->r > 15.4f && o->r < 15.6f) {
            ++tinted_mods;
            CHECK(!(p->flags & (KHDAYS_G3D_HUD | KHDAYS_G3D_EFFECT)) && o->g == 31.0f && o->b == 63.0f);
        } else {
            ++plain; /* the HUD's, the effect's and the one drawn after the tint ended */
            CHECK(o->r == 31.0f && o->g == 31.0f && o->b == 31.0f);
        }
    }
    CHECK(games == 1 && tinted_mods == 1 && plain == 3);
    khdays_g3d_set_tint(0.0f, 0.0f, 0.0f);
    khdays_g3d_reset();
    khdays_g3d_mod_polygon(v, 3, BOTH_SIDES, 0, -1, 0, 0);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    l = khdays_g3d_shown();
    CHECK(l->npolys == 1 && l->verts[l->polys[0].first].r == 31.0f);
}

/* A GPU-skinned triangle (khdays_g3d_mod_skinned) is in the drawn list, as finish rebuilds it from the
 * pre record: missing there, the native 3D never drew the kernel's rows (Roxas vanished). */
static void skinned_drawn(void)
{
    static const int resource = 0;
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    CHECK(khdays_g3d_mod_skinned(40, BOTH_SIDES, 0, 3, 0, 0, 192) == 1);
    khdays_g3d_draw_end();
    const uint32_t swap = 0;
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *l = khdays_g3d_shown();
    CHECK(l != NULL && l->npre == 1 && l->npolys == 1);
    if (l == NULL || l->npolys != 1)
        return;
    const KhdaysG3dPolygon *p = &l->polys[0];
    CHECK((p->flags & KHDAYS_G3D_SKINNED) && p->first == 40 && p->count == 3 && p->replacement == 3);
    CHECK(p->ymin == 0.0f && p->ymax == 192.0f);
    KhdaysG3dList replay = {0};
    CHECK(khdays_g3d_finish(l, NULL, &replay));
    CHECK(replay.npolys == 1 && memcmp(&replay.polys[0], p, sizeof(*p)) == 0);
    khdays_g3d_list_free(&replay);
}

/* A translucent mesh's triangles skinned by the GPU (khdays_g3d_mod_skinned_keys' slim pass and
 * khdays_g3d_mod_skinned's records) draw exactly as the CPU path's khdays_g3d_mod_polygon would: the
 * same polygons with their Y sort keys bit for bit, in the same order (ties as submitted -- the kernel
 * rows' numbers mean nothing to each other across draws), the backface rule leaving the same triangle
 * out with its place in the ordinal stream kept, and the same keys for what follows the mesh. */
static void skinned_translucent(void)
{
    static const int resource = 0;
    static const uint32_t front_only = (31u << 16) | 0x80u; /* front faces only: a back-facing one drops */
    /* five translucent triangles (translucent_ = 1), one of them the backface rule leaves out. `tie1`
     * and `tie2` have identical keys (the same y, any x) and only their replacement tells them apart.
     * All corners sit well inside the view (|x| and |y| < w): a clipped polygon's keys are its clipped
     * rows' and these records' are their own rows', which is not what this draws */
    const KhdaysG3dClipVertex high[3] = {at(0, -5, 20), at(5, -5, 20), at(0, 0, 20)};
    const KhdaysG3dClipVertex tie1[3] = {at(0, 2, 20), at(5, 2, 20), at(0, 7, 20)};
    const KhdaysG3dClipVertex tie2[3] = {at(-8, 2, 20), at(-3, 2, 20), at(-8, 7, 20)};
    const KhdaysG3dClipVertex back[3] = {at(0, 2, 20), at(0, 7, 20), at(5, 2, 20)}; /* tie1's, wound back */
    const KhdaysG3dClipVertex low[3] = {at(-5, 8, 20), at(0, 8, 20), at(-5, 13, 20)};
    KhdaysG3dList cpu = {0};
    const uint32_t swap = 0;
    float ymin, ymax;

    /* the CPU's own path, in two draws as the skinned one's */
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    khdays_g3d_mod_polygon(high, 3, BOTH_SIDES, 0, 0, 1, 0);
    khdays_g3d_mod_polygon(tie1, 3, BOTH_SIDES, 0, 1, 1, 0);
    khdays_g3d_draw_end();
    khdays_g3d_draw_begin(&resource);
    khdays_g3d_mod_polygon(tie2, 3, BOTH_SIDES, 0, 2, 1, 0);
    khdays_g3d_mod_polygon(back, 3, front_only, 0, 3, 1, 0);
    khdays_g3d_mod_polygon(low, 3, BOTH_SIDES, 0, 4, 1, 0);
    khdays_g3d_draw_end();
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    CHECK(khdays_g3d_list_copy(&cpu, khdays_g3d_shown()));

    /* the GPU's: the same triangles as the meshes it skins, their keys the slim pass's. The second
     * draw's rows (50) start below the first's (300) though its triangles came later */
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    CHECK(khdays_g3d_mod_skinned_keys(high, BOTH_SIDES, &ymin, &ymax) == 1);
    CHECK(khdays_g3d_mod_skinned(300, BOTH_SIDES, 0, 0, 1, ymin, ymax) == 1);
    CHECK(khdays_g3d_mod_skinned_keys(tie1, BOTH_SIDES, &ymin, &ymax) == 1);
    CHECK(khdays_g3d_mod_skinned(303, BOTH_SIDES, 0, 1, 1, ymin, ymax) == 1);
    khdays_g3d_draw_end();
    khdays_g3d_draw_begin(&resource);
    CHECK(khdays_g3d_mod_skinned_keys(tie2, BOTH_SIDES, &ymin, &ymax) == 1);
    CHECK(khdays_g3d_mod_skinned(50, BOTH_SIDES, 0, 2, 1, ymin, ymax) == 1);
    CHECK(khdays_g3d_mod_skinned_keys(back, front_only, &ymin, &ymax) == 0); /* the CPU's finish drops it */
    khdays_g3d_mod_skip(front_only, 1);                                      /* its place kept, no record */
    CHECK(khdays_g3d_mod_skinned_keys(low, BOTH_SIDES, &ymin, &ymax) == 1);
    CHECK(khdays_g3d_mod_skinned(53, BOTH_SIDES, 0, 4, 1, ymin, ymax) == 1);
    khdays_g3d_draw_end();
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *gpu = khdays_g3d_shown();

    /* the drawn lists: the same polygons with the same keys bit for bit (only the SKINNED flag and
     * `first` -- the kernel's rows -- may differ) */
    CHECK(cpu.npolys == 4 && gpu->npolys == 4); /* the back-facing one is in neither */
    CHECK(cpu.npolys == gpu->npolys);
    for (int i = 0; i < cpu.npolys && i < gpu->npolys; ++i) {
        const KhdaysG3dPolygon *a = &cpu.polys[i], *b = &gpu->polys[i];
        CHECK((a->flags & ~KHDAYS_G3D_SKINNED) == (b->flags & ~KHDAYS_G3D_SKINNED));
        CHECK(a->attr == b->attr && a->tex == b->tex && a->pltt == b->pltt);
        CHECK(a->replacement == b->replacement && a->count == b->count && a->translucent == b->translucent);
        CHECK(a->ymin == b->ymin && a->ymax == b->ymax);
    }
    /* the order: by ymin, ties as submitted (tie1 before tie2 whatever their rows' numbers are) */
    if (cpu.npolys == 4 && gpu->npolys == 4) {
        CHECK(cpu.polys[0].replacement == 4 && cpu.polys[1].replacement == 1 && cpu.polys[2].replacement == 2 &&
              cpu.polys[3].replacement == 0);
        CHECK(gpu->polys[0].replacement == 4 && gpu->polys[1].replacement == 1 && gpu->polys[2].replacement == 2 &&
              gpu->polys[3].replacement == 0);
    }
    /* the keys what follows the mesh keeps its place by: the same in both paths (the dropped triangle
     * took its ordinal on the CPU's side, the skip its own on the GPU's) */
    CHECK(cpu.npre == 5 && gpu->npre == 4);
    {
        const int pairs[4][2] = {{0, 0}, {1, 1}, {2, 2}, {4, 3}}; /* (cpu, gpu): the dropped one is 3 */
        for (int k = 0; k < 4; ++k) {
            const KhdaysG3dPreInfo *a = &cpu.pre_info[pairs[k][0]], *b = &gpu->pre_info[pairs[k][1]];
            CHECK(a->draw == b->draw && a->occurrence == b->occurrence && a->ordinal == b->ordinal);
        }
    }
    khdays_g3d_list_free(&cpu);
}

/* A fade that leaves nothing of a triangle (khdays_g3d_set_fade) makes the CPU's polygon and the GPU's
 * record alike: nothing recorded, and no ordinal taken -- what follows the mesh keeps its place. */
static void skinned_faded(void)
{
    static const int resource = 0;
    const KhdaysG3dClipVertex v[3] = {at(0, 2, 20), at(5, 2, 20), at(0, 7, 20)};
    const uint32_t attr = (1u << 16) | 0xc0u; /* its alpha 1: the fade leaves nothing of it */
    const uint32_t swap = 0;
    float ymin, ymax;

    khdays_g3d_reset();
    khdays_g3d_set_fade(0.4f);
    khdays_g3d_draw_begin(&resource);
    khdays_g3d_mod_polygon(v, 3, attr, 0, -1, 1, 0);
    khdays_g3d_mod_polygon(v, 3, BOTH_SIDES, 0, -1, 1, 0);
    khdays_g3d_draw_end();
    khdays_g3d_set_fade(1.0f);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *cpu = khdays_g3d_shown();
    CHECK(cpu->npolys == 1 && cpu->pre_info[0].ordinal == 0); /* nothing for the first, no ordinal left
                                                              * out of the second's place either */

    khdays_g3d_reset();
    khdays_g3d_set_fade(0.4f);
    khdays_g3d_draw_begin(&resource);
    CHECK(khdays_g3d_mod_skinned_keys(v, attr, &ymin, &ymax) == 1);
    CHECK(khdays_g3d_mod_skinned(10, attr, 0, -1, 1, ymin, ymax) == 0); /* a fade left nothing of it */
    CHECK(khdays_g3d_mod_skinned_keys(v, BOTH_SIDES, &ymin, &ymax) == 1);
    CHECK(khdays_g3d_mod_skinned(13, BOTH_SIDES, 0, -1, 1, ymin, ymax) == 1);
    khdays_g3d_draw_end();
    khdays_g3d_set_fade(1.0f);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *gpu = khdays_g3d_shown();
    CHECK(gpu->npolys == 1 && gpu->pre_info[0].ordinal == 0);
}

/* --- gpu_skin_partial: one mesh split per triangle (khdays_g3d_mod_skinned_partial) --------
 * A mesh that fails only the safe box is classified triangle by triangle: one wholly inside the box records the
 * kernel's rows, one crossing a side, the near plane or MOD_FAR goes down the CPU's own path for that triangle
 * alone, one wholly past a side is left out. Whatever the mix, the drawn list must be the CPU path's -- the same
 * polygons, order, keys and places in the ordinal stream -- so every mesh here is run both ways and compared. */

#define PARTIAL_MAX_VERTS 48
#define PARTIAL_MAX_TRIS 16

typedef struct PartialMesh {
    const KhdaysG3dClipVertex *full; /* the full rows (colours, texcoords, alpha): what the CPU path uses */
    uint32_t nverts;
    const uint32_t *indices;
    const uint32_t *tri_attrs; /* 0: triangle_attr left the triangle out */
    uint32_t triangles;
    uint32_t attr, tex;
    int32_t replacement;
    int translucent_, sky;
} PartialMesh;

typedef struct Fetch {
    const PartialMesh *mesh;
    KhdaysG3dClipVertex *slim; /* the kernel's rows: x/y/z/w only, completed per vertex by the callback */
    unsigned char *done;
    uint32_t asked;
} Fetch;

/* Models.cpp's full_row_one: the full row of `vertex`, once (its own memo), as if skinned lazily. */
static void fetch_row(void *ctx, int32_t vertex)
{
    Fetch *f = ctx;
    const uint32_t i = (uint32_t)vertex;
    ++f->asked;
    if (!f->done[i]) {
        f->done[i] = 1;
        f->slim[i] = f->mesh->full[i];
    }
}

/* finish_mod_polygon's backface rule (g3d_geometry.c det_culls), on three separate rows. */
static int rows_det_cull(const KhdaysG3dClipVertex *v0, const KhdaysG3dClipVertex *v1, const KhdaysG3dClipVertex *v2,
                         uint32_t attr)
{
    const double det = (double)v0->x * ((double)v1->y * v2->w - (double)v2->y * v1->w) -
                       (double)v1->x * ((double)v0->y * v2->w - (double)v2->y * v0->w) +
                       (double)v2->x * ((double)v0->y * v1->w - (double)v1->y * v0->w);
    const int front = det > 0;
    return det != 0 && ((front && !(attr & 0x80u)) || (!front && !(attr & 0x40u)));
}

/* A clip row with its own depth. */
static KhdaysG3dClipVertex row(float x, float y, float z, float w)
{
    const KhdaysG3dClipVertex v = {x, y, z, w, 31, 31, 31, 0, 0, 1};
    return v;
}

/* Run `m` down the CPU path's loop (models.cpp) and down khdays_g3d_mod_skinned_partial, then prove the two
 * lists the same: the records' rows at `row_base + 3 a triangle`, the CPU's own polygons, the keys, the sort,
 * and the ordinals with the CPU-only pre records of the backface rule's drops accounted for. */
static void partial_matches_cpu(const PartialMesh *m, int32_t row_base)
{
    static const int resource = 0;
    const uint32_t swap = 0;
    KhdaysG3dClipVertex slim[PARTIAL_MAX_VERTS];
    unsigned char past[PARTIAL_MAX_VERTS], done[PARTIAL_MAX_VERTS], det[PARTIAL_MAX_TRIS];
    int inside[PARTIAL_MAX_TRIS];
    uint32_t expect_past = 0, expect_records = 0, expect_polygons = 0, expect_gpu_pre = 0, expect_cpu_pre = 0;
    uint32_t t, i;
    float side_x = 0.0f, side_y = 0.0f;
    KhdaysG3dList cpu = {0};
    const KhdaysG3dList *gpu;
    CHECK(m->nverts <= PARTIAL_MAX_VERTS && m->triangles <= PARTIAL_MAX_TRIS);

    khdays_g3d_set_fade(1.0f);
    /* the sides of a model draw: the safe box is their half */
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    CHECK(khdays_g3d_mod_cull_sides(&side_x, &side_y) == 1 && side_x > 0.0f && side_y > 0.0f);
    khdays_g3d_draw_end();

    /* each triangle's side (wholly past a view side, inside the safe box, crossing it) */
    for (i = 0; i < m->nverts; ++i) {
        past[i] = (unsigned char)khdays_g3d_mod_past_sides(m->full[i].x, m->full[i].y, m->full[i].w, side_x, side_y);
        done[i] = 0;
    }
    for (t = 0; t < m->triangles; ++t) {
        const uint32_t a = m->tri_attrs[t];
        const uint32_t i0 = m->indices[t * 3], i1 = m->indices[t * 3 + 1], i2 = m->indices[t * 3 + 2];
        inside[t] = -1;
        det[t] = 0;
        if (a == 0)
            continue; /* triangle_attr left it out: no record, no ordinal */
        if ((past[i0] & past[i1] & past[i2]) != 0) {
            ++expect_past;
            continue;
        }
        ++expect_cpu_pre; /* the CPU path records a pre for every non-past triangle... */
        inside[t] = khdays_g3d_mod_skinned_inside(m->full[i0].x, m->full[i0].y, m->full[i0].z, m->full[i0].w, side_x,
                                                  side_y) &&
                    khdays_g3d_mod_skinned_inside(m->full[i1].x, m->full[i1].y, m->full[i1].z, m->full[i1].w, side_x,
                                                  side_y) &&
                    khdays_g3d_mod_skinned_inside(m->full[i2].x, m->full[i2].y, m->full[i2].z, m->full[i2].w, side_x,
                                                  side_y);
        det[t] = (unsigned char)rows_det_cull(&m->full[i0], &m->full[i1], &m->full[i2], a);
        if (!inside[t]) {
            ++expect_polygons; /* the CPU's own path for this triangle alone */
            ++expect_gpu_pre;
            continue;
        }
        if (!det[t]) {
            ++expect_records; /* the kernel's rows */
            ++expect_gpu_pre;
        } /* a dropped one: the CPU's pre only, the GPU takes the ordinal alone */
    }

    /* the CPU's loop: what models.cpp does with the same triangles */
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    {
        uint32_t past_view = 0;
        for (t = 0; t < m->triangles; ++t) {
            const uint32_t a = m->tri_attrs[t];
            const uint32_t i0 = m->indices[t * 3], i1 = m->indices[t * 3 + 1], i2 = m->indices[t * 3 + 2];
            KhdaysG3dClipVertex tri[3];
            if (a == 0)
                continue;
            if ((past[i0] & past[i1] & past[i2]) != 0) {
                ++past_view;
                continue;
            }
            if (past_view != 0) {
                khdays_g3d_mod_skip(a, past_view);
                past_view = 0;
            }
            tri[0] = m->full[i0];
            tri[1] = m->full[i1];
            tri[2] = m->full[i2];
            khdays_g3d_mod_polygon(tri, 3, a, m->tex, m->replacement, m->translucent_, m->sky);
        }
        if (past_view != 0)
            khdays_g3d_mod_skip(m->attr, past_view); /* the CPU loop's tail, the mesh's own attributes */
    }
    khdays_g3d_draw_end();
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    CHECK(khdays_g3d_list_copy(&cpu, khdays_g3d_shown()));

    /* the split: the slim rows first (their colours and texture coordinates unknown), then the full rows the
     * crossing triangles' corners ask for */
    memcpy(slim, m->full, sizeof(KhdaysG3dClipVertex) * m->nverts);
    for (i = 0; i < m->nverts; ++i) {
        slim[i].r = slim[i].g = slim[i].b = slim[i].s = slim[i].t = slim[i].a = 0.0f;
    }
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    {
        Fetch fetch = {m, slim, done, 0};
        KhdaysG3dModPartial made = {0};
        CHECK(khdays_g3d_mod_skinned_partial(slim, past, m->indices, m->tri_attrs, (int32_t)m->triangles, row_base,
                                             side_x, side_y, m->attr, m->tex, m->replacement, m->translucent_,
                                             m->sky, 0, fetch_row, &fetch, &made) == 1);
        /* the callback is asked for each crossing triangle's three corners, and skins each vertex once */
        CHECK(fetch.asked == expect_polygons * 3);
        CHECK(made.rows == (int32_t)expect_records && made.polygons == (int32_t)expect_polygons &&
              made.left == (int32_t)expect_past);
    }
    khdays_g3d_draw_end();
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    gpu = khdays_g3d_shown();
    CHECK(gpu != NULL);
    if (gpu == NULL) {
        khdays_g3d_list_free(&cpu);
        return;
    }

    /* the pre streams: one record a non-past triangle but the GPU's dropped inside ones (their place in the
     * ordinal stream taken by a skip and no record), the ordinals the same whatever the path */
    CHECK(cpu.npre == (int32_t)expect_cpu_pre);
    CHECK(gpu->npre == (int32_t)expect_gpu_pre);
    {
        int32_t ci = 0, gi = 0, records = 0;
        uint32_t ordinal = 0;
        for (t = 0; t < m->triangles; ++t) {
            const uint32_t a = m->tri_attrs[t];
            const uint32_t i0 = m->indices[t * 3], i1 = m->indices[t * 3 + 1], i2 = m->indices[t * 3 + 2];
            if (a == 0)
                continue;
            if ((past[i0] & past[i1] & past[i2]) != 0) {
                ++ordinal; /* its place kept by the skip */
                continue;
            }
            if (inside[t] && det[t]) {
                /* the CPU's pre record only; the GPU's skip keeps the place */
                if (ci < cpu.npre)
                    CHECK(cpu.pre_info[ci].ordinal == ordinal);
                ++ci;
                ++ordinal;
                continue;
            }
            if (ci >= cpu.npre || gi >= gpu->npre) {
                CHECK(!"pre stream shorter than the triangles");
                ++ci;
                ++gi;
                ++ordinal;
                continue;
            }
            CHECK(cpu.pre_info[ci].ordinal == ordinal && gpu->pre_info[gi].ordinal == ordinal);
            CHECK(cpu.pre_info[ci].draw == gpu->pre_info[gi].draw);
            CHECK(cpu.pre_info[ci].occurrence == gpu->pre_info[gi].occurrence);
            CHECK(cpu.pre[ci].attr == gpu->pre[gi].attr && cpu.pre[ci].tex == gpu->pre[gi].tex);
            CHECK(cpu.pre[ci].replacement == gpu->pre[gi].replacement);
            CHECK(cpu.pre[ci].translucent == gpu->pre[gi].translucent);
            CHECK((cpu.pre[ci].flags & ~KHDAYS_G3D_SKINNED) == (gpu->pre[gi].flags & ~KHDAYS_G3D_SKINNED));
            CHECK(cpu.pre[ci].count == gpu->pre[gi].count);
            if (inside[t]) {
                CHECK((gpu->pre[gi].flags & KHDAYS_G3D_SKINNED) != 0);
                CHECK(gpu->pre[gi].first == row_base + (int32_t)t * 3);
                CHECK(gpu->pre[gi].count == 3);
                ++records;
            } else {
                CHECK(!(gpu->pre[gi].flags & KHDAYS_G3D_SKINNED));
            }
            ++ci;
            ++gi;
            ++ordinal;
        }
        CHECK(ci == cpu.npre && gi == gpu->npre);
        CHECK(records == (int32_t)expect_records);
    }

    /* the drawn lists: the same polygons, keys and sort (a translucent mesh's, so the keys decide), the CPU
     * crossing polygons' vertices bit for bit -- proven against rows the callback completed, not `slim`'s */
    CHECK(cpu.npolys == gpu->npolys);
    for (int p = 0; p < cpu.npolys && p < gpu->npolys; ++p) {
        const KhdaysG3dPolygon *a = &cpu.polys[p], *b = &gpu->polys[p];
        CHECK((a->flags & ~KHDAYS_G3D_SKINNED) == (b->flags & ~KHDAYS_G3D_SKINNED));
        CHECK(a->attr == b->attr && a->tex == b->tex && a->pltt == b->pltt);
        CHECK(a->replacement == b->replacement && a->count == b->count && a->translucent == b->translucent);
        CHECK(a->ymin == b->ymin && a->ymax == b->ymax);
        if (b->flags & KHDAYS_G3D_SKINNED) {
            CHECK(a->count == 3 && b->count == 3); /* an inside triangle, unclipped: its rows are the kernel's */
        } else {
            CHECK(memcmp(&cpu.verts[a->first], &gpu->verts[b->first],
                         sizeof(KhdaysG3dVertex) * (size_t)a->count) == 0);
        }
    }
    khdays_g3d_list_free(&cpu);
}

/* The two predicates the split is built on: the four sides and the box's boundaries. */
/* gpu_skin_guard: one triangle through khdays_g3d_mod_skinned_partial with the guard on or off. Returns made. */
static KhdaysG3dModPartial guard_one(const KhdaysG3dClipVertex full[3], int translucent_, int guard)
{
    static const int resource = 0;
    static const uint32_t idx3[3] = {0, 1, 2};
    static const uint32_t both = (31u << 16) | 0xc0u;
    static const uint32_t attrs[1] = {both};
    static const uint32_t tex = (7u << 26) | (7u << 23) | (7u << 20) | (1u << 17) | (1u << 16);
    const PartialMesh m = {full, 3, idx3, attrs, 1, both, tex, 5, translucent_, 0};
    KhdaysG3dClipVertex slim[3];
    unsigned char past[3], done[3] = {0, 0, 0};
    float side_x = 0.0f, side_y = 0.0f;
    KhdaysG3dModPartial made = {0};
    khdays_g3d_set_fade(1.0f);
    khdays_g3d_reset();
    khdays_g3d_draw_begin(&resource);
    CHECK(khdays_g3d_mod_cull_sides(&side_x, &side_y) == 1);
    for (int i = 0; i < 3; ++i) {
        slim[i] = full[i];
        past[i] = (unsigned char)khdays_g3d_mod_past_sides(full[i].x, full[i].y, full[i].w, side_x, side_y);
    }
    {
        Fetch fetch = {&m, slim, done, 0};
        CHECK(khdays_g3d_mod_skinned_partial(slim, past, idx3, attrs, 1, 300, side_x, side_y, both, tex, 5,
                                             translucent_, 0, guard, fetch_row, &fetch, &made) == 1);
    }
    khdays_g3d_draw_end();
    return made;
}

static void skin_guard(void)
{
    const KhdaysG3dClipVertex left[3] = {row(-12, 0, 5, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    const KhdaysG3dClipVertex wide[3] = {row(-81, 0, 5, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    const KhdaysG3dClipVertex near_[3] = {row(0, 0, -12, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    const KhdaysG3dClipVertex far_[3] = {row(0, 0, 10.5f, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    KhdaysG3dModPartial made;
    /* the band: 8 times the safe box (|x| <= w at sides 2), in front of the camera, before MOD_FAR */
    CHECK(khdays_g3d_mod_skinned_guarded(12.0f, 0.0f, 5.0f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_skinned_guarded(80.0f, -80.0f, 5.0f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_skinned_guarded(80.5f, 0.0f, 5.0f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_skinned_guarded(0.0f, 0.0f, -10.5f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_skinned_guarded(0.0f, 0.0f, 10.5f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_skinned_guarded(0.0f, 0.0f, 0.0f, -1.0f, 2.0f, 2.0f) == 0);
    /* opaque, crossing a side: the kernel's rows with the guard, the CPU's polygon without */
    made = guard_one(left, 0, 1);
    CHECK(made.rows == 1 && made.polygons == 0);
    made = guard_one(left, 0, 0);
    CHECK(made.rows == 0 && made.polygons == 1);
    /* translucent: its keys are the clipped polygon's, so the CPU's whatever the guard */
    made = guard_one(left, 1, 1);
    CHECK(made.rows == 0 && made.polygons == 1);
    /* past the band, the near plane or MOD_FAR: still the CPU's */
    made = guard_one(wide, 0, 1);
    CHECK(made.rows == 0 && made.polygons == 1);
    made = guard_one(near_, 0, 1);
    CHECK(made.rows == 0 && made.polygons == 1);
    made = guard_one(far_, 0, 1);
    CHECK(made.rows == 0 && made.polygons == 1);
}

static void partial_predicates(void)
{
    CHECK(khdays_g3d_mod_past_sides(0.0f, 0.0f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_past_sides(20.0f, 0.0f, 10.0f, 2.0f, 2.0f) == 0); /* on the side, not past it */
    CHECK(khdays_g3d_mod_past_sides(21.0f, 0.0f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_past_sides(-21.0f, 0.0f, 10.0f, 2.0f, 2.0f) == 2);
    CHECK(khdays_g3d_mod_past_sides(0.0f, 21.0f, 10.0f, 2.0f, 2.0f) == 4);
    CHECK(khdays_g3d_mod_past_sides(0.0f, -21.0f, 10.0f, 2.0f, 2.0f) == 8);
    CHECK(khdays_g3d_mod_past_sides(21.0f, -21.0f, 10.0f, 2.0f, 2.0f) == 9); /* the right side and the bottom */
    CHECK(khdays_g3d_mod_skinned_inside(10.0f, 0.0f, 5.0f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_skinned_inside(10.5f, 0.0f, 5.0f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_skinned_inside(0.0f, -10.0f, 5.0f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_skinned_inside(0.0f, -10.5f, 5.0f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_skinned_inside(0.0f, 0.0f, -10.0f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_skinned_inside(0.0f, 0.0f, -10.5f, 10.0f, 2.0f, 2.0f) == 0);
    CHECK(khdays_g3d_mod_skinned_inside(0.0f, 0.0f, 9.99f, 10.0f, 2.0f, 2.0f) == 1);
    CHECK(khdays_g3d_mod_skinned_inside(0.0f, 0.0f, 10.5f, 10.0f, 2.0f, 2.0f) == 0);
}

/* One mesh per case, then a mixed one: the sides, the near plane, MOD_FAR, the box's inside, a triangle wholly
 * past each side, one that clips away entirely, the backface rule's drop, triangle_attr's, and skips batched
 * round the records. */
static void skin_partial(void)
{
    static const uint32_t both = (31u << 16) | 0xc0u, front_only = (31u << 16) | 0x80u;
    static const uint32_t tex = (7u << 26) | (7u << 23) | (7u << 20) | (1u << 17) | (1u << 16);
    static const uint32_t idx3[3] = {0, 1, 2};
    static const uint32_t both_attrs[1] = {both};
    /* all three corners inside the safe box */
    const KhdaysG3dClipVertex inside[3] = {row(-2, 0, 5, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    /* one corner past a side of the view's clip box (|x| or |y| by w), the triangle crossing it */
    const KhdaysG3dClipVertex left[3] = {row(-12, 0, 5, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    const KhdaysG3dClipVertex right[3] = {row(12, 0, 5, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    const KhdaysG3dClipVertex top[3] = {row(0, 12, 5, 10), row(-2, 0, 5, 10), row(2, 0, 5, 10)};
    const KhdaysG3dClipVertex bottom[3] = {row(0, -12, 5, 10), row(-2, 0, 5, 10), row(2, 0, 5, 10)};
    /* one corner past the near plane (z < -w): the CPU path clips it */
    const KhdaysG3dClipVertex near_[3] = {row(0, 0, -12, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    /* one corner past MOD_FAR (0.9999 w) but before w: kept and its depth clamped, as the CPU path does */
    const KhdaysG3dClipVertex far_[3] = {row(0, 0, 10.5f, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    /* wholly past one side (every corner beyond the cull margin's 2 w): left out, its place kept */
    const KhdaysG3dClipVertex past_left[3] = {row(-25, 0, 5, 10), row(-22, 1, 5, 10), row(-23, 3, 5, 10)};
    const KhdaysG3dClipVertex past_right[3] = {row(25, 0, 5, 10), row(22, 1, 5, 10), row(23, 3, 5, 10)};
    const KhdaysG3dClipVertex past_top[3] = {row(0, 25, 5, 10), row(1, 22, 5, 10), row(3, 23, 5, 10)};
    const KhdaysG3dClipVertex past_bottom[3] = {row(0, -25, 5, 10), row(1, -22, 5, 10), row(3, -23, 5, 10)};
    /* past the clip box's side (x < -w) but within the cull margin (x > -2 w): not left out, and the clip pass
     * keeps nothing of it -- no polygon either way, its pre record and ordinal on the CPU's side */
    const KhdaysG3dClipVertex clips_away[3] = {row(-19, 0, 5, 10), row(-15, 1, 5, 10), row(-17, 3, 5, 10)};
    /* the backface rule's drop: a front-facing triangle only, the first wound back (inside the box) */
    const KhdaysG3dClipVertex back_wound[6] = {row(0, 3, 5, 10),  row(2, 0, 5, 10),  row(-2, 0, 5, 10),
                                                      row(-2, 0, 5, 10), row(2, 0, 5, 10), row(0, 3, 5, 10)};
    static const uint32_t back_attrs[2] = {front_only, front_only};
    static const uint32_t back_idx[6] = {0, 1, 2, 3, 4, 5};
    /* every case in one mesh, skips batched round the records (the last batch after the last record: the
     * tail's flush), and one triangle triangle_attr left out on the way */
    const KhdaysG3dClipVertex mixed[27] = {
        row(-2, 0, 5, 10),  row(2, 0, 5, 10),   row(0, 3, 5, 10),   /* inside */
        row(-12, 0, 5, 10), row(2, 0, 5, 10),   row(0, 3, 5, 10),   /* left crossing */
        row(25, 0, 5, 10),  row(22, 1, 5, 10),  row(23, 3, 5, 10),  /* wholly past the right */
        row(0, 0, 5, 10),   row(0, 0, 5, 10),   row(0, 0, 5, 10),   /* triangle_attr's */
        row(0, 0, -12, 10), row(2, 0, 5, 10),   row(0, 3, 5, 10),   /* the near plane */
        row(0, -25, 5, 10), row(1, -22, 5, 10), row(3, -23, 5, 10), /* wholly past the bottom */
        row(0, 0, 10.5f, 10), row(3, 0, 5, 10), row(0, 4, 5, 10),   /* MOD_FAR */
        row(-3, 1, 5, 10),  row(3, 1, 5, 10),   row(0, 4, 5, 10),   /* inside */
        row(-25, 0, 5, 10), row(-22, 1, 5, 10), row(-23, 3, 5, 10)  /* wholly past the left: the tail */
    };
    static const uint32_t mixed_idx[27] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,
                                           14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26};
    static const uint32_t mixed_attrs[9] = {both, both, both, 0, both, both, both, both, both};
    const PartialMesh meshes[] = {
        {inside, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {left, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {right, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {top, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {bottom, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {near_, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {far_, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {past_left, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {past_right, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {past_top, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {past_bottom, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {clips_away, 3, idx3, both_attrs, 1, both, tex, 5, 1, 0},
        {back_wound, 6, back_idx, back_attrs, 2, front_only, tex, 5, 1, 0},
        {mixed, 27, mixed_idx, mixed_attrs, 9, both, tex, 5, 1, 0},
    };
    /* each one-triangle case again with its corners rotated (the winding kept): the corner that crosses must
     * be found wherever it sits in the triangle, not only first */
    static const uint32_t rotations[2][3] = {{1, 2, 0}, {2, 0, 1}};
    int32_t row_base = 300;
    for (unsigned k = 0; k < sizeof(meshes) / sizeof(meshes[0]); ++k) {
        partial_matches_cpu(&meshes[k], row_base);
        row_base += 900; /* the next mesh's kernel rows: each its own range */
        if (meshes[k].triangles == 1) {
            for (unsigned r = 0; r < 2; ++r) {
                PartialMesh turned = meshes[k];
                turned.indices = rotations[r];
                partial_matches_cpu(&turned, row_base);
                row_base += 900;
            }
        }
    }
}

int main(void)
{
    khdays_g3d_reset();
    /* 0: a sky's triangle from in front of the camera to behind it (KH2's dome around the room): set
     * behind before the cut, its cut corner came out at the near plane and hid the room */
    const KhdaysG3dClipVertex around[3] = {at(-30, -10, 50), at(30, -10, 50), at(0, -10, -60)};
    khdays_g3d_mod_polygon(around, 3, BOTH_SIDES, 0, -1, 0, 1);
    /* 1 and 2: the dome, then the clouds painted after it though farther: the clouds stay in front */
    const KhdaysG3dClipVertex dome[3] = {at(-100, 50, 300), at(100, 50, 300), at(0, 150, 300)};
    const KhdaysG3dClipVertex clouds[3] = {at(-200, 100, 600), at(200, 100, 600), at(0, 300, 600)};
    khdays_g3d_mod_polygon(dome, 3, BOTH_SIDES, 0, -1, 0, 1);
    khdays_g3d_mod_polygon(clouds, 3, BOTH_SIDES, 0, -1, 0, 2);
    /* 3: a room's wall far away, beyond the sky's distance: in front of the sky all the same */
    const KhdaysG3dClipVertex wall[3] = {at(-500, -500, 1000), at(500, -500, 1000), at(0, 500, 1000)};
    khdays_g3d_mod_polygon(wall, 3, BOTH_SIDES, 0, -1, 0, 0);
    /* 4: a room's floor reaching past a nearer far plane (z > w at one corner): kept, that corner at the
     * far plane's depth -- the DS's rule had hidden it whole */
    const KhdaysG3dClipVertex floor_[3] = {
        {-5, -5, 3, 5, 31, 31, 31, 0, 0, 1}, {5, -5, 3, 5, 31, 31, 31, 0, 0, 1}, {0, -5, 40, 30, 31, 31, 31, 0, 0, 1}};
    khdays_g3d_mod_polygon(floor_, 3, BOTH_SIDES, 0, -1, 0, 0);
    /* 5: a glow fading to its edge (KH2's sun): each vertex's alpha kept, and a corner cut by the left of
     * the view takes the alpha between its two (1 to 0, cut at four tenths: 0.6) */
    KhdaysG3dClipVertex glow[3] = {at(-20, 0, 10), at(5, 0, 10), at(5, 5, 10)};
    glow[1].a = glow[2].a = 0;
    khdays_g3d_mod_polygon(glow, 3, BOTH_SIDES, 0, -1, 1, 0);
    const uint32_t swap = 0;
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    const KhdaysG3dList *l = khdays_g3d_shown();
    CHECK(l != NULL && l->npolys == 6);
    if (l == NULL) {
        return 1;
    }
    float near0 = 0, far0 = 0, near1 = 0, far1 = 0, near2 = 0, far2 = 0, near3 = 0, far3 = 0, near4 = 0, far4 = 0;
    CHECK(depths(l, 0, &near0, &far0) && near0 >= 0.99989f && far0 <= 0.99996f);
    CHECK(depths(l, 1, &near1, &far1) && depths(l, 2, &near2, &far2) && far2 < near1);
    CHECK(near1 >= 0.99989f && far1 <= 0.99996f && near2 >= 0.99989f);
    CHECK(depths(l, 3, &near3, &far3) && far3 < 0.9999f && far3 < near2);
    CHECK(depths(l, 4, &near4, &far4) && far4 <= 0.99991f && near4 < 0.7f);
    if (l->npolys == 6) {
        const KhdaysG3dPolygon *p = &l->polys[5]; /* translucent: drawn last */
        int cut = 0, clear = 0, whole = 0;
        for (int i = 0; i < p->count; ++i) {
            const float a = l->verts[p->first + i].a;
            cut += a > 0.59f && a < 0.61f;
            clear += a == 0.0f;
            whole += a == 1.0f;
        }
        CHECK(cut == 2 && clear == 2 && whole == 0);
    }
    khdays_g3d_reset();
    khdays_g3d_sequence_polygon(glow, 3, BOTH_SIDES, 7, 19);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    l = khdays_g3d_shown();
    CHECK(l->npolys == 1 && (l->polys[0].flags & KHDAYS_G3D_SEQUENCE));
    CHECK(l->polys[0].pltt == 19 && l->polys[0].replacement == 7);
    KhdaysG3dList replay = {0};
    CHECK(khdays_g3d_finish(l, NULL, &replay));
    CHECK(replay.npolys == 1 && replay.polys[0].pltt == 19 && (replay.polys[0].flags & KHDAYS_G3D_SEQUENCE));
    khdays_g3d_list_free(&replay);
    capture_only();
    marker_order();
    sequence_hud_bounds();
    effect_keys();
    banked_pltt();
    tinted();
    skinned_drawn();
    skinned_translucent();
    skinned_faded();
    partial_predicates();
    skin_partial();
    skin_guard();
    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    printf("mod polygons: all checks passed\n");
    return 0;
}
