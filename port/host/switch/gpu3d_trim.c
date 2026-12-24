/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "gpu3d_trim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../gfx/elements.h"
#include "../../gfx/g3d.h"
#include "../../gfx/sequence_image.h"
#include "../../runtime/display/frame_package.h"
#include "../../runtime/mods/textures.h"
#include "../render/gfx_render.h"

void log_present(const char *format, ...);

/* The kept inputs: the scalars in one struct copied whole (its pointers zeroed first), every array
 * in a heap block kept to the largest seen (dyntext's way) -- so no size is assumed here, each
 * compare is exactly the bytes the pass read last time. Any failed proof says "different" and the
 * pass runs as before. */
typedef struct Bytes {
    void *at;
    uint32_t have, want;
} Bytes;

static void keep(Bytes *b, const void *src, uint32_t n)
{
    if (n > b->have) {
        void *grown = realloc(b->at, n);
        if (grown == NULL) {
            b->want = 0;
            return;
        }
        b->at = grown;
        b->have = n;
    }
    if (n > 0 && src != NULL) {
        memcpy(b->at, src, n);
    }
    b->want = n;
}

/* tools/tests/gpu3d_trim_test.c drives this on the host: when set, every byte compare goes
 * through it, so the test can prove each one bites (the sabotage lesson). */
static int (*host_bytes)(const void *a, const void *b, size_t n);

void khdays_gpu3d_trim_host_hook(int (*bytes)(const void *, const void *, size_t))
{
    host_bytes = bytes;
}

static int same(const void *a, const void *b, size_t n)
{
    return host_bytes != NULL ? host_bytes(a, b, n) : memcmp(a, b, n) == 0;
}

static int kept_same(const Bytes *b, const void *src, uint32_t n)
{
    return b->want == n && (n == 0 || (b->at != NULL && same(b->at, src, n)));
}

/* The texture ids whose versions the pixels read: the polygons' replacements (each a
 * runtime/mods/textures.h id, or a bank's / none) -- the version kept with the id at keep time,
 * never read live on both sides (a bump must move one side only: the memcmp lesson) */
typedef struct TexId {
    uint32_t id, version;
} TexId;

static void ids_of(const KhdaysG3dList *list, TexId *out, int *nout)
{
    int n = 0;
    for (int i = 0; i < list->npolys && i < KHDAYS_G3D_DS_POLYS; ++i) {
        const int32_t id = list->polys[i].replacement;
        if (id >= 0 && n < 1024) {
            out[n].id = (uint32_t)id;
            out[n].version = khdays_textures_version(id);
            ++n;
        }
    }
    *nout = n;
}

static int ids_same(const TexId *a, int na, const TexId *b, int nb)
{
    if (na != nb) {
        return 0;
    }
    for (int i = 0; i < na; ++i) {
        if (a[i].id != b[i].id || a[i].version != b[i].version) {
            return 0;
        }
    }
    return 1;
}

/* ---- the 3D's inputs ---- */

static struct {
    int have;
    int window, columns, origin, scale;
    float skin_place[3];
    KhdaysG3dList list; /* the scalars (pointers and slots zeroed: the arrays are the keeps) */
    TexId tex_ids[1024];
    int ntex_ids;
    Bytes settings, io3d, disp3dcnt, tex_version, texpal_version, sequence3d_images;
    Bytes polys, verts, pre, pre_info, pre_verts, skin;
} k3;

static void list_scalars(KhdaysG3dList *out, const KhdaysG3dList *in)
{
    *out = *in;
    out->polys = NULL;
    out->polys_slot = 0;
    out->verts = NULL;
    out->verts_slot = 0;
    out->pre = NULL;
    out->pre_slot = 0;
    out->pre_info = NULL;
    out->pre_info_slot = 0;
    out->pre_verts = NULL;
    out->pre_verts_slot = 0;
}

int khdays_gpu3d_trim_3d_same(const KhdaysTrim3dInputs *in)
{
    const KhdaysG3dList *l = in->list;
    KhdaysG3dList scalars;
    TexId ids[1024];
    int nids = 0;
    if (in->p->situation.tutorial != 0 || in->p->situation.movie != 0) {
        return 0; /* a tutorial's page or the game's movie: today's behaviour (the ghost lesson) */
    }
    if (!k3.have || k3.window != in->window || in->columns != k3.columns || in->origin != k3.origin ||
        in->scale != k3.scale) {
        return 0;
    }
    list_scalars(&scalars, l);
    ids_of(l, ids, &nids);
    return same(&k3.list, &scalars, sizeof scalars) &&
           kept_same(&k3.settings, in->settings, in->settings_len) &&
           kept_same(&k3.io3d, in->p->io3d, (uint32_t)sizeof in->p->io3d) &&
           kept_same(&k3.disp3dcnt, &in->p->disp3dcnt, (uint32_t)sizeof in->p->disp3dcnt) &&
           kept_same(&k3.tex_version, in->p->tex_version, (uint32_t)sizeof in->p->tex_version) &&
           kept_same(&k3.texpal_version, in->p->texpal_version, (uint32_t)sizeof in->p->texpal_version) &&
           kept_same(&k3.sequence3d_images, in->p->sequence3d_images,
                     (uint32_t)sizeof in->p->sequence3d_images) &&
           kept_same(&k3.polys, l->polys, (uint32_t)l->npolys * (uint32_t)sizeof(KhdaysG3dPolygon)) &&
           kept_same(&k3.verts, l->verts, (uint32_t)l->nverts * (uint32_t)sizeof(KhdaysG3dVertex)) &&
           kept_same(&k3.pre, l->pre, (uint32_t)l->npre * (uint32_t)sizeof(KhdaysG3dPolygon)) &&
           kept_same(&k3.pre_info, l->pre_info, (uint32_t)l->npre * (uint32_t)sizeof(KhdaysG3dPreInfo)) &&
           kept_same(&k3.pre_verts, l->pre_verts,
                     (uint32_t)l->npre_verts * (uint32_t)sizeof(KhdaysG3dPreVertex)) &&
           kept_same(&k3.skin, in->skin, in->skin_len) &&
           ids_same(k3.tex_ids, k3.ntex_ids, ids, nids);
}

void khdays_gpu3d_trim_3d_keep(const KhdaysTrim3dInputs *in)
{
    const KhdaysG3dList *l = in->list;
    list_scalars(&k3.list, l);
    k3.window = in->window;
    k3.columns = in->columns;
    k3.origin = in->origin;
    k3.scale = in->scale;
    keep(&k3.settings, in->settings, in->settings_len);
    keep(&k3.io3d, in->p->io3d, (uint32_t)sizeof in->p->io3d);
    keep(&k3.disp3dcnt, &in->p->disp3dcnt, (uint32_t)sizeof in->p->disp3dcnt);
    keep(&k3.tex_version, in->p->tex_version, (uint32_t)sizeof in->p->tex_version);
    keep(&k3.texpal_version, in->p->texpal_version, (uint32_t)sizeof in->p->texpal_version);
    keep(&k3.sequence3d_images, in->p->sequence3d_images, (uint32_t)sizeof in->p->sequence3d_images);
    keep(&k3.polys, l->polys, (uint32_t)l->npolys * (uint32_t)sizeof(KhdaysG3dPolygon));
    keep(&k3.verts, l->verts, (uint32_t)l->nverts * (uint32_t)sizeof(KhdaysG3dVertex));
    keep(&k3.pre, l->pre, (uint32_t)l->npre * (uint32_t)sizeof(KhdaysG3dPolygon));
    keep(&k3.pre_info, l->pre_info, (uint32_t)l->npre * (uint32_t)sizeof(KhdaysG3dPreInfo));
    keep(&k3.pre_verts, l->pre_verts, (uint32_t)l->npre_verts * (uint32_t)sizeof(KhdaysG3dPreVertex));
    keep(&k3.skin, in->skin, in->skin_len);
    ids_of(l, k3.tex_ids, &k3.ntex_ids);
    k3.have = 1;
}

/* ---- the picture's inputs ---- */

static struct {
    int have, window, drew3d, largest, has3d_images;
    uint32_t hd_changes, hd_layout;
    KhdaysOneScreenDraw one; /* the scalars (its pointers zeroed: their bytes are the keeps) */
    TexId tex_ids[1024];
    int ntex_ids;
    Bytes settings, params, shapes, pieces, keys, backdrop;
    Bytes wants, upper, situation, info, wide_columns, wide_pieces;
    Bytes mem2d_version, hd2d_version, layer3d, left_out_cells, left_out_obj, desc2d, palette2d;
    Bytes elements0, elements1, composition, wide, wide_piece;
} kp;

static void one_scalars(KhdaysOneScreenDraw *out, const KhdaysOneScreenDraw *in)
{
    *out = *in;
    out->shapes = NULL;
    out->pieces = NULL;
    out->keys = NULL;
    out->backdrop = NULL;
}

int khdays_gpu3d_trim_pic_same(const KhdaysTrimPicInputs *in)
{
    const KhdaysFramePackage *p = in->p;
    KhdaysOneScreenDraw one;
    TexId ids[1024];
    int nids = 0;
    if (p->situation.tutorial != 0 || p->situation.movie != 0) {
        return 0; /* a tutorial's page or the game's movie: today's behaviour (the ghost lesson) */
    }
    if (!kp.have || kp.window != in->window || kp.drew3d || kp.largest != in->largest ||
        kp.has3d_images != in->has3d_images || in->params_len != kp.params.want ||
        kp.hd_changes != in->hd_changes || kp.hd_layout != in->hd_layout) {
        return 0;
    }
    one_scalars(&one, in->one);
    ids_of(&p->list3d, ids, &nids);
    return same(&kp.one, &one, sizeof one) &&
           kept_same(&kp.settings, in->settings, in->settings_len) &&
           kept_same(&kp.wants, &p->wants, (uint32_t)sizeof p->wants) &&
           kept_same(&kp.upper, &p->upper, (uint32_t)sizeof p->upper) &&
           kept_same(&kp.situation, &p->situation, (uint32_t)sizeof p->situation) &&
           kept_same(&kp.info, p->info, (uint32_t)sizeof p->info) &&
           kept_same(&kp.wide_columns, &p->wide_columns, (uint32_t)sizeof p->wide_columns) &&
           kept_same(&kp.wide_pieces, &p->wide_pieces, (uint32_t)sizeof p->wide_pieces) &&
           kept_same(&kp.mem2d_version, p->mem2d_version, (uint32_t)sizeof p->mem2d_version) &&
           kept_same(&kp.hd2d_version, p->hd2d_version, (uint32_t)sizeof p->hd2d_version) &&
           kept_same(&kp.layer3d, p->layer3d, (uint32_t)sizeof p->layer3d) &&
           kept_same(&kp.left_out_cells, p->left_out_cells, (uint32_t)sizeof p->left_out_cells) &&
           kept_same(&kp.left_out_obj, p->left_out_obj, (uint32_t)sizeof p->left_out_obj) &&
           kept_same(&kp.desc2d, p->desc2d, (uint32_t)sizeof p->desc2d) &&
           kept_same(&kp.palette2d, p->palette2d, (uint32_t)sizeof p->palette2d) &&
           kept_same(&kp.params, in->params, in->params_len) &&
           kept_same(&kp.shapes, in->one->shapes, (uint32_t)in->one->shape_count * 20u * 4u) &&
           kept_same(&kp.pieces, in->one->pieces, (uint32_t)in->one->piece_count * 128u) &&
           kept_same(&kp.keys, in->one->keys, (uint32_t)in->one->key_count * 4u) &&
           kept_same(&kp.backdrop, in->one->backdrop,
                     (uint32_t)(in->one->backdrop_w * in->one->backdrop_h) * 4u) &&
           kept_same(&kp.elements0, p->elements[0].records, p->elements[0].count * KE_WORDS * 4u) &&
           kept_same(&kp.elements1, p->elements[1].records, p->elements[1].count * KE_WORDS * 4u) &&
           kept_same(&kp.composition, p->composition, (uint32_t)sizeof p->composition) &&
           kept_same(&kp.wide, p->wide, (uint32_t)sizeof p->wide) &&
           kept_same(&kp.wide_piece, p->wide_piece, (uint32_t)sizeof p->wide_piece) &&
           ids_same(kp.tex_ids, kp.ntex_ids, ids, nids);
}

void khdays_gpu3d_trim_pic_keep(const KhdaysTrimPicInputs *in)
{
    const KhdaysFramePackage *p = in->p;
    one_scalars(&kp.one, in->one);
    kp.window = in->window;
    kp.largest = in->largest;
    kp.has3d_images = in->has3d_images;
    kp.hd_changes = in->hd_changes;
    kp.hd_layout = in->hd_layout;
    kp.drew3d = 0;
    keep(&kp.settings, in->settings, in->settings_len);
    keep(&kp.wants, &p->wants, (uint32_t)sizeof p->wants);
    keep(&kp.upper, &p->upper, (uint32_t)sizeof p->upper);
    keep(&kp.situation, &p->situation, (uint32_t)sizeof p->situation);
    keep(&kp.info, p->info, (uint32_t)sizeof p->info);
    keep(&kp.wide_columns, &p->wide_columns, (uint32_t)sizeof p->wide_columns);
    keep(&kp.wide_pieces, &p->wide_pieces, (uint32_t)sizeof p->wide_pieces);
    keep(&kp.mem2d_version, p->mem2d_version, (uint32_t)sizeof p->mem2d_version);
    keep(&kp.hd2d_version, p->hd2d_version, (uint32_t)sizeof p->hd2d_version);
    keep(&kp.layer3d, p->layer3d, (uint32_t)sizeof p->layer3d);
    keep(&kp.left_out_cells, p->left_out_cells, (uint32_t)sizeof p->left_out_cells);
    keep(&kp.left_out_obj, p->left_out_obj, (uint32_t)sizeof p->left_out_obj);
    keep(&kp.desc2d, p->desc2d, (uint32_t)sizeof p->desc2d);
    keep(&kp.palette2d, p->palette2d, (uint32_t)sizeof p->palette2d);
    keep(&kp.params, in->params, in->params_len);
    keep(&kp.shapes, in->one->shapes, (uint32_t)in->one->shape_count * 20u * 4u);
    keep(&kp.pieces, in->one->pieces, (uint32_t)in->one->piece_count * 128u);
    keep(&kp.keys, in->one->keys, (uint32_t)in->one->key_count * 4u);
    keep(&kp.backdrop, in->one->backdrop, (uint32_t)(in->one->backdrop_w * in->one->backdrop_h) * 4u);
    keep(&kp.elements0, p->elements[0].records, p->elements[0].count * KE_WORDS * 4u);
    keep(&kp.elements1, p->elements[1].records, p->elements[1].count * KE_WORDS * 4u);
    keep(&kp.composition, p->composition, (uint32_t)sizeof p->composition);
    keep(&kp.wide, p->wide, (uint32_t)sizeof p->wide);
    keep(&kp.wide_piece, p->wide_piece, (uint32_t)sizeof p->wide_piece);
    ids_of(&p->list3d, kp.tex_ids, &kp.ntex_ids);
    kp.have = 1;
}

void khdays_gpu3d_trim_3d_drew(void)
{
    kp.drew3d = 1;
}

/* ---- the windows' counters and line ---- */

static uint32_t frames3d, kept3d_n, framespic, keeppic_n;

void khdays_gpu3d_trim_note_3d(int kept)
{
    ++frames3d;
    kept3d_n += kept != 0;
}

void khdays_gpu3d_trim_note_pic(int kept)
{
    ++framespic;
    keeppic_n += kept != 0;
}

void khdays_gpu3d_trim_stats_log(const char *label)
{
    log_present("gpu3d_trim: %s, 3D kept %u of %u frames, picture kept %u of %u (CUT3D)",
                label, kept3d_n, frames3d, keeppic_n, framespic);
    frames3d = kept3d_n = framespic = keeppic_n = 0;
}
