/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu3d_trim's host test (CUT3D): the exact-equality guard must say "same" only when a redraw
 * would write exactly the kept pixels again, and "different" the moment any input it is built
 * from moves. Proven here on a synthetic frame package with two boxes (the 3D) and a picture of
 * two pieces over a backdrop (the picture pass):
 *   - the same frame again: "same", and the model's redraw comes out bit for bit the kept pixels
 *     (keeping is sound: what the skip keeps IS what the pass would have written);
 *   - a vanishing box / piece and a moving box / piece: "different", and the redraw's pixels
 *     differ (a kept frame here would ghost: the check's teeth);
 *   - a one-byte mutation of every compared input (the lists' words, the registers, the texture
 *     pages' counts, the replacements' versions, the skin batch, the settings, the window, the
 *     picture's sections and draw lists): "different", always;
 *   - a 3D that drew since the picture was kept: the picture is "different" (its images changed).
 * Every byte compare runs through the test's own hook, so -DGPU3D_TRIM_SABOTAGE can weaken one
 * of them (the pre vertices treated as equal -- a guard that forgot them) and this test must then
 * FAIL to call it "different" (tools/tests/gpu3d_trim_test.sh runs both builds and says which).
 *     cc -O2 -std=c11 -Iport/host/switch/include -o build/tests/gpu3dtrim \
 *        tools/tests/gpu3d_trim_test.c port/host/switch/gpu3d_trim.c && ./build/tests/gpu3dtrim  # PASS
 *     cc -O2 -std=c11 -DGPU3D_TRIM_SABOTAGE -Iport/host/switch/include -o build/tests/gpu3dtrim_sab \
 *        tools/tests/gpu3d_trim_test.c port/host/switch/gpu3d_trim.c && ./build/tests/gpu3dtrim_sab
 *                                                                                                  # FAIL */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/gfx/g3d.h"
#include "../../port/host/render/gfx_render.h"
#include "../../port/host/switch/gpu3d_trim.h"
#include "../../port/runtime/display/frame_package.h"
#include "../../port/ui/composition.h"

/* the module's host stubs */
static uint32_t tex_version = 3; /* the replacements' versions (the async DDS load's signal) */

uint32_t khdays_textures_version(int id)
{
    return id >= 0 ? tex_version : 0u;
}

void log_present(const char *format, ...)
{
    (void)format;
}

static int fails;

static void fail(const char *what, const char *why)
{
    ++fails;
    printf("FAIL %s: %s\n", what, why);
}

/* ---- the synthetic frame: two boxes in the 3D, two pieces in the picture ---- */

#define TW 256
#define TH 192

static KhdaysFramePackage p;
static KhdaysG3dPolygon polys[2], pre[2];
static KhdaysG3dVertex verts[8];
static KhdaysG3dPreInfo pre_info[2];
static KhdaysG3dPreVertex pre_verts[8];
static uint32_t records[2][8], shapes[2][20], keys[4], params_buf[16];
static uint8_t pieces[2 * 128], backdrop[8 * 8 * 4];
static uint8_t skin_buf[64];
static uint32_t settings_buf[64];
static KhdaysOneScreenDraw one;

static void box(KhdaysG3dPolygon *poly, KhdaysG3dVertex *at, int x, int y, int w, int h, uint32_t colour)
{
    const float xs[4] = {(float)x, (float)(x + w), (float)x, (float)(x + w)};
    const float ys[4] = {(float)y, (float)y, (float)(y + h), (float)(y + h)};
    poly->first = (int32_t)(at - verts);
    poly->count = 4;
    poly->replacement = 7; /* a texture id: its version is a compared input */
    for (int i = 0; i < 4; ++i) {
        at[i].x = xs[i];
        at[i].y = ys[i];
        at[i].r = (float)((colour >> 16) & 255u);
        at[i].g = (float)((colour >> 8) & 255u);
        at[i].b = (float)(colour & 255u);
    }
}

static void build(void)
{
    memset(&p, 0, sizeof p);
    memset(&one, 0, sizeof one);
    p.wants = 7;
    p.upper = 0;
    p.io3d[5] = 0x44;
    p.disp3dcnt = 0x1234;
    p.tex_version[2] = 9;
    p.texpal_version[1] = 4;
    p.sequence3d_images[0].words[1] = 5;
    p.wide_columns = 3;
    p.wide_pieces = 1;
    p.mem2d_version[7] = 11;
    p.hd2d_version[2] = 6;
    p.layer3d[100] = 0x223344;
    p.left_out_cells[0][3] = 1;
    p.left_out_obj[1][5] = 2;
    p.desc2d[0][9] = 0xdeadbeef;
    p.palette2d[17] = 0x55;
    p.elements[0].count = 2;
    p.elements[0].records = records[0];
    p.elements[1].count = 1;
    p.elements[1].records = records[1];
    records[0][3] = 42;
    ((uint8_t *)p.composition)[12] = 0x99;
    ((uint8_t *)p.wide)[8] = 0x88;
    ((uint8_t *)p.wide_piece)[4] = 0x77;
    memset(&p.situation, 0x21, sizeof p.situation);
    p.situation.tutorial = 0; /* only a real tutorial's page may set these (the ghost lesson) */
    p.situation.movie = 0;
    ((uint8_t *)p.info)[13] = 3;

    box(&polys[0], &verts[0], 20, 20, 40, 40, 0xff0000);
    box(&polys[1], &verts[4], 100, 80, 60, 30, 0x00ff00);
    memcpy(pre, polys, sizeof pre);
    memcpy(pre_verts, verts, sizeof pre_verts);
    for (int i = 0; i < 8; ++i) {
        pre_verts[i].word[0] = 1000 + i;
    }
    pre_info[0].draw = 1;
    pre_info[1].draw = 2;

    p.list3d.npolys = 2;
    p.list3d.nverts = 8;
    p.list3d.npre = 2;
    p.list3d.npre_verts = 8;
    p.list3d.polys = polys;
    p.list3d.verts = verts;
    p.list3d.pre = pre;
    p.list3d.pre_info = pre_info;
    p.list3d.pre_verts = pre_verts;
    p.list3d.swap_params = 5;
    p.list3d.widen = 1.25f;

    one.shapes = &shapes[0][0];
    one.shape_count = 2;
    one.keys = keys;
    one.key_count = 4;
    one.backdrop = backdrop;
    one.backdrop_w = 8;
    one.backdrop_h = 8;
    one.pieces = pieces;
    one.piece_count = 2;
    one.frame = 2;
    one.columns = 256;
    shapes[0][1] = 1.0f;
    keys[2] = 0x102030;
    {
        KhdaysPiece *pc = (KhdaysPiece *)pieces;
        pc[0].rect[0] = 10.0f;
        pc[0].rect[1] = 10.0f;
        pc[0].rect[2] = 50.0f;
        pc[0].rect[3] = 50.0f;
        pc[1].rect[0] = 100.0f;
        pc[1].rect[1] = 60.0f;
        pc[1].rect[2] = 160.0f;
        pc[1].rect[3] = 110.0f;
    }
    memset(backdrop, 0x30, sizeof backdrop);
    memset(skin_buf, 0x11, sizeof skin_buf);
    memset(settings_buf, 0, sizeof settings_buf);
    memset(params_buf, 0x22, sizeof params_buf);
}

/* The model's redraw: the boxes' pixels (a scanline fill of each box's span, its vertex colour)
 * then the picture's pieces over the backdrop -- a whole pass, deterministic in the inputs. */
static void draw3d(const KhdaysG3dList *list, uint32_t *out)
{
    memset(out, 0, (size_t)TW * TH * 4u);
    for (int32_t n = 0; n < list->npolys; ++n) {
        const KhdaysG3dPolygon *poly = &list->polys[n];
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        uint32_t colour;
        for (int32_t v = 0; v < poly->count; ++v) {
            const KhdaysG3dVertex *at = &list->verts[poly->first + v];
            if (at->x < x0) x0 = at->x;
            if (at->x > x1) x1 = at->x;
            if (at->y < y0) y0 = at->y;
            if (at->y > y1) y1 = at->y;
        }
        colour = ((uint32_t)list->verts[poly->first].r << 16) | ((uint32_t)list->verts[poly->first].g << 8) |
                 (uint32_t)list->verts[poly->first].b;
        for (int y = (int)y0; y < (int)y1 && y < TH; ++y) {
            for (int x = (int)x0; x < (int)x1 && x < TW; ++x) {
                if (x >= 0 && y >= 0) {
                    out[(size_t)y * TW + x] = colour;
                }
            }
        }
    }
}

static void drawpic(const KhdaysOneScreenDraw *dr, const uint32_t *three_d, uint32_t *out)
{
    for (int y = 0; y < TH; ++y) {
        for (int x = 0; x < TW; ++x) {
            out[(size_t)y * TW + x] = (uint32_t)backdrop[(size_t)(y & 7) * 8 + (x & 7)] * 0x010101u;
        }
    }
    for (int32_t n = 0; n < dr->piece_count; ++n) {
        const KhdaysPiece *pc = (const KhdaysPiece *)dr->pieces + n;
        for (int y = (int)pc->rect[1]; y < (int)pc->rect[3] && y < TH; ++y) {
            for (int x = (int)pc->rect[0]; x < (int)pc->rect[2] && x < TW; ++x) {
                if (x >= 0 && y >= 0) {
                    out[(size_t)y * TW + x] = 0x404040u | (uint32_t)(n * 16);
                }
            }
        }
    }
    for (int i = 0; i < TW * TH; ++i) { /* the 3D under it (the images the picture samples) */
        if (three_d[i] != 0) {
            out[i] = three_d[i];
        }
    }
}

/* ---- the hook: every byte compare the guard makes goes through here ---- */

static const void *sab_region; /* the sabotage's weakened compare's bytes (GPU3D_TRIM_SABOTAGE) */
static size_t sab_region_n;

static int hook(const void *a, const void *b, size_t n)
{
#ifdef GPU3D_TRIM_SABOTAGE
    /* the guard "forgetting" one compare: the pre vertices' bytes always equal -- a mutation
     * there then slips through, and the check below must fail this build */
    {
        const uint8_t *at = (const uint8_t *)b;
        if (sab_region != NULL && at >= (const uint8_t *)sab_region &&
            at < (const uint8_t *)sab_region + sab_region_n) {
            return 1;
        }
    }
#else
    (void)sab_region;
    (void)sab_region_n;
#endif
    return memcmp(a, b, n) == 0;
}

static void inputs3d(KhdaysTrim3dInputs *in)
{
    memset(in, 0, sizeof *in);
    in->p = &p;
    in->list = &p.list3d;
    in->columns = 256;
    in->origin = 0;
    in->scale = 1;
    in->window = 0;
    in->settings = settings_buf;
    in->settings_len = sizeof settings_buf;
    in->skin = skin_buf;
    in->skin_len = sizeof skin_buf;
}

static uint32_t hd_changes_now, hd_layout_now; /* hd_deko3d.c's counters (khdays_hd_nx_changes/_layout) */

static void inputspic(KhdaysTrimPicInputs *in)
{
    memset(in, 0, sizeof *in);
    in->p = &p;
    in->one = &one;
    in->params = params_buf;
    in->params_len = sizeof params_buf;
    in->window = 0;
    in->largest = 1;
    in->settings = settings_buf;
    in->settings_len = sizeof settings_buf;
    in->hd_changes = hd_changes_now;
    in->hd_layout = hd_layout_now;
}

static void mutate(const char *name, void *at, int what) /* what: 0: 3D, 1: picture */
{
    uint8_t *byte = at;
    const uint8_t was = *byte;
    *byte = (uint8_t)(was ^ 0x5a);
    if (what == 0) {
        KhdaysTrim3dInputs in;
        inputs3d(&in);
        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail(name, "the guard kept the 3D after this input changed (a stale draw would follow)");
        }
    } else {
        KhdaysTrimPicInputs in;
        inputspic(&in);
        if (khdays_gpu3d_trim_pic_same(&in)) {
            fail(name, "the guard kept the picture after this input changed (a stale picture would follow)");
        }
    }
    *byte = was;
}

int main(void)
{
    static uint32_t kept[TW * TH], redraw[TW * TH], pic[TW * TH], pic_redraw[TW * TH];
    KhdaysTrim3dInputs in3;
    KhdaysTrimPicInputs inp;

    build();
    khdays_gpu3d_trim_host_hook(hook);
    sab_region = pre_verts;
    sab_region_n = sizeof pre_verts;

    /* the pass runs on the first frame: its inputs and pixels become the kept ones */
    inputs3d(&in3);
    inputspic(&inp);
    if (khdays_gpu3d_trim_3d_same(&in3) || khdays_gpu3d_trim_pic_same(&inp)) {
        fail("first frame", "nothing is kept yet: the guard must say draw");
    }
    draw3d(&p.list3d, kept);
    khdays_gpu3d_trim_3d_keep(&in3);
    drawpic(&one, kept, pic);
    khdays_gpu3d_trim_pic_keep(&inp);
    khdays_gpu3d_trim_note_3d(0);
    khdays_gpu3d_trim_note_pic(0);

    /* the same frame again: "same", and the redraw is bit for bit the kept pixels (keeping sound) */
    inputs3d(&in3);
    inputspic(&inp);
    if (!khdays_gpu3d_trim_3d_same(&in3)) {
        fail("same frame", "the 3D was redrawn although every input is byte for byte the kept one");
    }
    draw3d(&p.list3d, redraw);
    if (memcmp(kept, redraw, sizeof kept) != 0) {
        fail("same frame", "the model's redraw is not the kept pixels (the compare set is wrong)");
    }
    if (!khdays_gpu3d_trim_pic_same(&inp)) {
        fail("same frame", "the picture was remade although every input is byte for byte the kept one");
    }
    drawpic(&one, kept, pic_redraw);
    if (memcmp(pic, pic_redraw, sizeof pic) != 0) {
        fail("same frame", "the model's picture is not the kept one (the compare set is wrong)");
    }
    khdays_gpu3d_trim_note_3d(1);
    khdays_gpu3d_trim_note_pic(1);

    /* the ghost scenarios: the box / piece vanishes or moves -- the guard must say "different",
     * and the pixels really differ (a kept frame here would be a visible ghost) */
    {
        KhdaysG3dList *l = &p.list3d;
        KhdaysG3dPolygon was_poly = polys[1];
        KhdaysG3dVertex was_vert = verts[5];
        KhdaysPiece was_piece, *pc = (KhdaysPiece *)pieces;

        l->npolys = 1; /* the box vanishes */
        inputs3d(&in3);
        if (khdays_gpu3d_trim_3d_same(&in3)) {
            fail("vanishing box", "the guard kept the 3D after a box left the list");
        }
        draw3d(l, redraw);
        if (memcmp(kept, redraw, sizeof kept) == 0) {
            fail("vanishing box", "the model's pixels did not change (the scenario has no teeth)");
        }
        l->npolys = 2;

        verts[5].x += 1.0f; /* the box moves */
        inputs3d(&in3);
        if (khdays_gpu3d_trim_3d_same(&in3)) {
            fail("moving box", "the guard kept the 3D after a box moved");
        }
        draw3d(l, redraw);
        if (memcmp(kept, redraw, sizeof kept) == 0) {
            fail("moving box", "the model's pixels did not change (the scenario has no teeth)");
        }
        verts[5] = was_vert;

        was_piece = pc[1];
        one.piece_count = 1; /* the piece vanishes */
        inputspic(&inp);
        if (khdays_gpu3d_trim_pic_same(&inp)) {
            fail("vanishing piece", "the guard kept the picture after a piece left it");
        }
        drawpic(&one, kept, pic_redraw);
        if (memcmp(pic, pic_redraw, sizeof pic) == 0) {
            fail("vanishing piece", "the model's picture did not change (the scenario has no teeth)");
        }
        one.piece_count = 2;

        pc[1].rect[0] += 1.0f; /* the piece moves */
        inputspic(&inp);
        if (khdays_gpu3d_trim_pic_same(&inp)) {
            fail("moving piece", "the guard kept the picture after a piece moved");
        }
        drawpic(&one, kept, pic_redraw);
        if (memcmp(pic, pic_redraw, sizeof pic) == 0) {
            fail("moving piece", "the model's picture did not change (the scenario has no teeth)");
        }
        pc[1] = was_piece;

        polys[1] = was_poly;
    }

    /* a 3D that drew since the picture was kept: its images may differ -- the picture redraws */
    khdays_gpu3d_trim_3d_drew();
    inputspic(&inp);
    if (khdays_gpu3d_trim_pic_same(&inp)) {
        fail("3D drew", "the guard kept the picture although a 3D drew after it (its images moved on)");
    }
    khdays_gpu3d_trim_pic_keep(&inp); /* the picture ran again: the veto clears */

    /* the ab flip: the window a kept snapshot belongs to changed -- both passes redraw */
    inputspic(&inp);
    if (!khdays_gpu3d_trim_pic_same(&inp)) {
        fail("ab flip", "the picture was remade with nothing changed");
    }
    inputs3d(&in3);
    in3.window = 1;
    inp.window = 1;
    if (khdays_gpu3d_trim_3d_same(&in3)) {
        fail("ab flip", "the guard kept the 3D across the ab window flip");
    }
    if (khdays_gpu3d_trim_pic_same(&inp)) {
        fail("ab flip", "the guard kept the picture across the ab window flip");
    }
    in3.window = 0;
    inp.window = 0;

    /* the mutation fuzz: every byte the guard compares is one whose change it must catch */
    mutate("3D: list scalars", &p.list3d.swap_params, 0);
    mutate("3D: polys", &polys[0].translucent, 0);
    mutate("3D: verts", &verts[3].z, 0);
    mutate("3D: pre", &pre[1].flags, 0);
    mutate("3D: pre_info", &pre_info[1].draw, 0);
    mutate("3D: pre_verts", &pre_verts[7].word[3], 0);
    mutate("3D: io3d", &p.io3d[5], 0);
    mutate("3D: disp3dcnt", &p.disp3dcnt, 0);
    mutate("3D: tex_version", &p.tex_version[2], 0);
    mutate("3D: texpal_version", &p.texpal_version[1], 0);
    mutate("3D: sequence3d_images", &p.sequence3d_images[0].words[1], 0);
    mutate("3D: skin batch", &skin_buf[17], 0);
    mutate("3D: settings", &settings_buf[3], 0);
    mutate("picture: shapes", &shapes[1][7], 1);
    mutate("picture: keys", &keys[2], 1);
    mutate("picture: pieces", &pieces[37], 1);
    mutate("picture: backdrop", &backdrop[9], 1);
    mutate("picture: params", &params_buf[4], 1);
    mutate("picture: wants", &p.wants, 1);
    mutate("picture: upper", &p.upper, 1);
    mutate("picture: situation", &((uint8_t *)&p.situation)[2], 1);
    mutate("picture: info", &((uint8_t *)p.info)[13], 1);
    mutate("picture: wide_columns", &p.wide_columns, 1);
    mutate("picture: wide_pieces", &p.wide_pieces, 1);
    mutate("picture: mem2d_version", &p.mem2d_version[7], 1);
    mutate("picture: hd2d_version", &p.hd2d_version[2], 1);
    mutate("picture: layer3d", &p.layer3d[100], 1);
    mutate("picture: left_out_cells", &p.left_out_cells[0][3], 1);
    mutate("picture: left_out_obj", &p.left_out_obj[1][5], 1);
    mutate("picture: desc2d", &p.desc2d[0][9], 1);
    mutate("picture: palette2d", &p.palette2d[17], 1);
    mutate("picture: elements", &records[0][3], 1);
    mutate("picture: composition", &((uint8_t *)p.composition)[12], 1);
    mutate("picture: wide", &((uint8_t *)p.wide)[8], 1);
    mutate("picture: wide_piece", &((uint8_t *)p.wide_piece)[4], 1);
    mutate("picture: one scalars", &one.frame, 1);
    mutate("picture: settings", &settings_buf[3], 1);
    {
        /* the HD pictures refilled in place (the mission panel's tiles, a text canvas, the heart counter):
         * every package byte the same, only the pictures' change counter / layout moved -> remake */
        KhdaysTrimPicInputs ip;
        inputspic(&ip);
        if (!khdays_gpu3d_trim_pic_same(&ip)) {
            fail("picture: hd counters", "the unchanged picture was not kept (the control case)");
        }
        ++hd_changes_now;
        inputspic(&ip);
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("picture: hd changes", "the guard kept the picture after an HD picture was refilled in place");
        }
        khdays_gpu3d_trim_pic_keep(&ip);
        ++hd_layout_now;
        inputspic(&ip);
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("picture: hd layout", "the guard kept the picture after the HD pictures' table moved");
        }
        khdays_gpu3d_trim_pic_keep(&ip);
    }
    {
        /* the replacements' versions (the async DDS load's hole): a bump says "different" */
        KhdaysTrim3dInputs in;
        KhdaysTrimPicInputs ip;
        inputs3d(&in);
        inputspic(&ip);
        ++tex_version;
        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail("3D: texture version", "the guard kept the 3D after a replacement's version moved");
        }
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("picture: texture version", "the guard kept the picture after a replacement's version moved");
        }
        --tex_version;
    }
    {
        /* the scalar knobs */
        KhdaysTrim3dInputs in;
        KhdaysTrimPicInputs ip;
        inputs3d(&in);
        inputspic(&ip);
        in.columns = 257;        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail("3D: columns", "the guard kept the 3D at another width");
        }
        inputs3d(&in);
        in.origin = 1;
        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail("3D: origin", "the guard kept the 3D at another origin");
        }
        inputs3d(&in);
        in.scale = 2;
        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail("3D: scale", "the guard kept the 3D at another scale");
        }
        inputspic(&ip);
        ip.largest = 2;
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("picture: largest", "the guard kept the picture at another largest");
        }
        inputspic(&ip);
        ip.has3d_images = 1;
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("picture: has3d_images", "the guard kept the picture with other 3D images given");
        }
    }
    {
        /* a tutorial's page or the game's movie: both passes always run (today's behaviour) */
        KhdaysTrim3dInputs in;
        KhdaysTrimPicInputs ip;
        p.situation.tutorial = 5;
        inputs3d(&in);
        inputspic(&ip);
        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail("tutorial", "the guard kept the 3D on a tutorial's page");
        }
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("tutorial", "the guard kept the picture on a tutorial's page");
        }
        p.situation.tutorial = 0;
        p.situation.movie = 1;
        inputs3d(&in);
        inputspic(&ip);
        if (khdays_gpu3d_trim_3d_same(&in)) {
            fail("movie", "the guard kept the 3D while the game's movie plays");
        }
        if (khdays_gpu3d_trim_pic_same(&ip)) {
            fail("movie", "the guard kept the picture while the game's movie plays");
        }
        p.situation.movie = 0;
    }

    if (fails != 0) {
        printf("gpu3d_trim_test: FAIL (%d)\n", fails);
        return 1;
    }
    printf("gpu3d_trim_test: PASS (same is bit-for-bit, every changed input caught)\n");
    return 0;
}
