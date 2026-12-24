/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_3d_once_skin's gate (port/host/switch/native3d_once.h) proved on the host against the port's own pixel
 * algebra -- no deko3d, no game data, no GPU. The model plays, per pixel, exactly what the draws compute:
 *
 * - polygon_alpha (port/shaders/g3d_polygon.hlsli): a mod polygon's alpha is round(attr x its vertex alpha
 *   there), a skinned row's alpha the skin kernel wrote (skin_lean.comp: a blended mesh's corner colour
 *   alpha / 255, every other mesh's 1.0). model_load.cpp decides the blending and marks a mesh translucent
 *   (KhdaysG3dPolygon's translucent, g3d.h) when it is blend mode or (a file that does not say) holds a
 *   texel or vertex colour part way;
 * - native3d_hd.hlsl's modulation: a = expand(texel alpha) x expand(polygon alpha) in 5 bits, so a is 31
 *   only when both are 31 (and 0 when either is 0, at the low end within a step of this model's divide) --
 *   the alpha test discards a == 0 in both draws, the first draw takes a == 31 (PIXELS_OPAQUE) and the
 *   second the rest (PIXELS_TRANSLUCENT);
 * - the drawn texture's texels sampled as hd_blend samples a replacement (g3d_polygon.hlsli): the four
 *   texels around the place, alpha distance-weighted. Cut-out texels (each clear or whole) are what
 *   opaque_replacement refuses while hd_3d_cutout is off -- a smoothed one mixes them into in-between
 *   alpha -- so the claims here take that lever as off (the state the gate is proved in).
 *
 * So proved:
 * 1. the truth: for every kind of polygon the run feeds a skinned polygon's gate, the gate says yes only
 *    when its second draw would draw no pixel (every pixel's alpha 0 or 31), and every clause's refusal
 *    has its polygon whose second draw does draw pixels;
 * 2. the picture: random scenes of overlapping polygons drawn as the run draws them (every opaque draw
 *    first, then every translucent one) come out pixel for pixel the same with the gate skipping second
 *    draws as without it -- the "no visible change" claim;
 * 3. and the sabotage must be caught: -DKHDAYS_ONCE_SKIN_SABOTAGE's gate (native3d_once.h) trusts every
 *    polygon and is caught on a vertex alpha or a texel letting a translucent pixel through.
 *
 *   cc -std=c11 -O2 -Wall -Wextra -Werror -o /tmp/native3d_once_test tools/tests/native3d_once_test.c && \
 *       /tmp/native3d_once_test                                                   # prints PASS
 *   cc -std=c11 -O2 -DKHDAYS_ONCE_SKIN_SABOTAGE=1 -o /tmp/native3d_once_sabotage \
 *       tools/tests/native3d_once_test.c && /tmp/native3d_once_sabotage           # must print FAIL, exit 1
 */
#include "../../port/host/switch/native3d_once.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

/* ---- the port's own algebra ---- */

enum { TEX = 4 };   /* the texture's texels, TEX x TEX */
enum { SIDE = 24 }; /* the framebuffer's pixels, SIDE x SIDE */
#define OPAQUE 31   /* a pixel's alpha: 31 its opaque draw's, 1..30 its translucent draw's */

typedef struct Poly {
    int attr;                     /* its polygon alpha, 0..31 (a fade's end: 0) */
    unsigned char va[3];          /* its corners' vertex colour alpha, 0..255 (the rows' source) */
    int mode;                     /* its material's glTF alpha mode: 0 opaque, 1 mask, 2 unknown, 3 blend */
    unsigned char tex[TEX * TEX]; /* the drawn texture's texels' alpha, 0..255 */
    int textured;
    int write2;                   /* its translucent draw writes depth (the attr's 0x800) */
    /* derived as model_load.cpp derives them */
    int blended; /* its vertex alpha scales (VertexAlpha::blended): its rows carry the corner alphas */
    int mark;    /* KhdaysG3dPolygon's translucent (g3d.h, khdays_g3d_mod_translucent) */
} Poly;

static int partial(unsigned char a)
{
    return a >= 8 && a < 248; /* part way (model_load.cpp, opaque_replacement's "in between") */
}

static void derive(Poly *p)
{
    int partial_tex = 0, partial_va = 0;
    for (int k = 0; k < TEX * TEX; ++k) {
        partial_tex |= partial(p->tex[k]);
    }
    for (int k = 0; k < 3; ++k) {
        partial_va |= partial(p->va[k]);
    }
    /* a mesh is translucent in blend mode, or -- a file that does not say -- with anything part way */
    const int mesh_translucent = p->mode == 3 || (p->mode == 2 && (partial_tex || partial_va));
    /* its vertex alpha blends across its polygons only when the mesh is translucent (and not opaque's
     * ignored, nor an unknown's with whole vertex colours) */
    p->blended = p->mode != 0 && !(p->mode == 2 && !partial_va) && mesh_translucent;
    p->mark = (p->attr > 0 && p->attr < 31) || mesh_translucent;
}

/* a skinned row's alpha (models.cpp's own rows and skin_lean.comp's kernel rows): 1.0 unless blended */
static float row_alpha(const Poly *p, int corner)
{
    return p->blended ? (float)p->va[corner] / 255.0f : 1.0f;
}

/* opaque_replacement's answer (native3d_deko3d.c) with hd_3d_cutout off: every texel whole in the shader's
 * 5 bits. A cut-out (each clear or whole) is refused too: its smoothed texels mix clear into whole */
static int whole(const Poly *p)
{
    if (!p->textured) {
        return 1;
    }
    for (int k = 0; k < TEX * TEX; ++k) {
        if (p->tex[k] < 248) {
            return 0;
        }
    }
    return 1;
}

/* the texel sampled at (u, v), as hd_blend (g3d_polygon.hlsli): the four texels around the place,
 * distance-weighted, alpha 0..31 in and out */
static float sampled(const Poly *p, float u, float v)
{
    const float fu = u - 0.5f, fv = v - 0.5f;
    const int x0 = (int)(fu < 0.0f ? fu - 1.0f : fu), y0 = (int)(fv < 0.0f ? fv - 1.0f : fv);
    const float du = fu - (float)x0, dv = fv - (float)y0;
    float alpha = 0.0f;
    for (int k = 0; k < 4; ++k) {
        const int kx = k & 1, ky = k >> 1;
        const float w = (kx != 0 ? du : 1.0f - du) * (ky != 0 ? dv : 1.0f - dv);
        const int x = ((x0 + kx) % TEX + TEX) % TEX, y = ((y0 + ky) % TEX + TEX) % TEX;
        alpha += w * (float)(p->textured ? p->tex[y * TEX + x] >> 3 : 31);
    }
    return alpha;
}

/* one pixel's final alpha (native3d_hd.hlsl): polygon_alpha's round(attr x row alpha) modulated by the
 * texel's; 31 only when both whole, 0 when either clear */
static int pixel_alpha(const Poly *p, float row, float texel)
{
    const int pa = (int)((float)p->attr * row + 0.5f);
    const int ta = (int)(texel + 0.5f);
    if (pa == 0 || ta == 0) {
        return 0;
    }
    return pa == OPAQUE && ta == OPAQUE ? OPAQUE : pa * ta / OPAQUE;
}

/* the triangle's pixels at (px, py): inside (barycentric), and its corner-interpolated row alpha and (u, v) */
typedef struct Sample {
    int inside;
    float row, u, v, z;
} Sample;

static Sample sample_at(const Poly *p, const float xy[3][2], const float z[3], const float uv[3][2], int px, int py)
{
    const float x = (float)px + 0.5f, y = (float)py + 0.5f;
    const float ax = xy[1][0] - xy[0][0], ay = xy[1][1] - xy[0][1], bx = xy[2][0] - xy[0][0],
                by = xy[2][1] - xy[0][1];
    const float d = ax * by - ay * bx;
    Sample s;
    float b0, b1, b2;
    s.inside = 0;
    s.row = s.u = s.v = s.z = 0.0f;
    if (d == 0.0f) {
        return s;
    }
    b1 = ((x - xy[0][0]) * by - (y - xy[0][1]) * bx) / d;
    b2 = (ax * (y - xy[0][1]) - ay * (x - xy[0][0])) / d;
    b0 = 1.0f - b1 - b2;
    if (b0 < 0.0f || b1 < 0.0f || b2 < 0.0f) {
        return s;
    }
    s.inside = 1;
    s.row = b0 * row_alpha(p, 0) + b1 * row_alpha(p, 1) + b2 * row_alpha(p, 2);
    s.u = b0 * uv[0][0] + b1 * uv[1][0] + b2 * uv[2][0];
    s.v = b0 * uv[0][1] + b1 * uv[1][1] + b2 * uv[2][1];
    s.z = b0 * z[0] + b1 * z[1] + b2 * z[2];
    return s;
}

/* the scene's picture: colour and depth. A draw paints its opaque pixels (a == 31) with its colour and its
 * depth, its translucent ones (1..30) blended over what lies under, depth tested (LESS) and written only
 * when the polygon says so (write2) */
typedef struct Picture {
    unsigned char colour[SIDE * SIDE];
    float depth[SIDE * SIDE];
} Picture;

static void picture_clear(Picture *pic)
{
    memset(pic->colour, 0, sizeof(pic->colour));
    for (int i = 0; i < SIDE * SIDE; ++i) {
        pic->depth[i] = 1e30f;
    }
}

static void draw(Picture *pic, const Poly *p, const float xy[3][2], const float z[3], const float uv[3][2],
                 int pixels, unsigned char colour)
{
    /* pixels: 1 the opaque draw's (PIXELS_OPAQUE), 2 the translucent one's (PIXELS_TRANSLUCENT) */
    for (int py = 0; py < SIDE; ++py) {
        for (int px = 0; px < SIDE; ++px) {
            const Sample s = sample_at(p, xy, z, uv, px, py);
            int a;
            if (!s.inside) {
                continue;
            }
            a = pixel_alpha(p, s.row, sampled(p, s.u, s.v));
            if (a == 0 || (pixels == 1 && a != OPAQUE) || (pixels == 2 && a == OPAQUE)) {
                continue;
            }
            if (s.z >= pic->depth[py * SIDE + px]) {
                continue;
            }
            if (pixels == 1) {
                pic->colour[py * SIDE + px] = colour;
                pic->depth[py * SIDE + px] = s.z;
            } else {
                const float s2 = ((float)a + 1.0f) / 32.0f; /* native3d_hd.hlsl's blend factor */
                pic->colour[py * SIDE + px] =
                    (unsigned char)((float)pic->colour[py * SIDE + px] * (1.0f - s2) + (float)colour * s2 + 0.5f);
                if (p->write2) {
                    pic->depth[py * SIDE + px] = s.z;
                }
            }
        }
    }
}

/* the run's draw order (native3d_deko3d.c flush_run): every polygon's opaque draw first, then every
 * translucent one; `skip` is the gate's answer per polygon (hd_3d_once_skin: no second draw for it) */
static void scene_picture(Picture *pic, const Poly *ps, const float xys[][3][2], const float zs[][3],
                          const float uvs[][3][2], const int *skip, int n)
{
    picture_clear(pic);
    for (int k = 0; k < n; ++k) {
        draw(pic, &ps[k], xys[k], zs[k], uvs[k], 1, (unsigned char)(32 + k * 16));
    }
    for (int k = 0; k < n; ++k) {
        if (!skip[k]) {
            draw(pic, &ps[k], xys[k], zs[k], uvs[k], 2, (unsigned char)(32 + k * 16));
        }
    }
}

/* the call site's gate question (native3d_deko3d.c): can this skinned polygon's second draw be skipped */
static int once_for(const Poly *p)
{
    return khdays_native3d_once_skin(p->attr == OPAQUE, p->mark, p->textured, whole(p));
}

/* whether its second draw does draw a pixel (wherever it lands: the claim is about its pixels, not about
 * what other polygons cover) */
static int draws_something(const Poly *p, const float xy[3][2], const float z[3], const float uv[3][2])
{
    for (int py = 0; py < SIDE; ++py) {
        for (int px = 0; px < SIDE; ++px) {
            const Sample s = sample_at(p, xy, z, uv, px, py);
            int a;
            if (!s.inside) {
                continue;
            }
            a = pixel_alpha(p, s.row, sampled(p, s.u, s.v));
            if (a > 0 && a != OPAQUE) {
                return 1;
            }
        }
    }
    return 0;
}

/* a polygon's corners: a big triangle over the framebuffer, its texture spread over it */
static void place(float xy[3][2], float z[3], float uv[3][2], float scale, float at, float depth)
{
    xy[0][0] = at;
    xy[0][1] = at;
    xy[1][0] = at + scale;
    xy[1][1] = at;
    xy[2][0] = at;
    xy[2][1] = at + scale;
    z[0] = z[1] = z[2] = depth;
    uv[0][0] = 0.0f;
    uv[0][1] = 0.0f;
    uv[1][0] = (float)TEX;
    uv[1][1] = 0.0f;
    uv[2][0] = 0.0f;
    uv[2][1] = (float)TEX;
}

static unsigned rng = 0x12345678u;

static unsigned roll(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void random_poly(Poly *p)
{
    /* the material's mode decides what its texels keep (model_load.cpp): an opaque material's are all
     * whole, a mask's each clear or whole, one that does not say keeps them as they are */
    p->mode = (int)(roll() & 3u);
    p->attr = (roll() & 1u) != 0u ? OPAQUE : (int)(roll() % 31u);
    for (int k = 0; k < 3; ++k) {
        p->va[k] = (unsigned char)(roll() & 255u);
    }
    for (int k = 0; k < TEX * TEX; ++k) {
        unsigned a = roll() & 255u;
        if (p->mode == 0) {
            a = 248u + (a & 7u);
        } else if (p->mode == 1) {
            a = a < 128u ? 0u : 255u;
        }
        p->tex[k] = (unsigned char)a;
    }
    p->textured = (roll() & 3u) != 0u;
    p->write2 = (roll() & 1u) != 0;
    derive(p);
}

int main(void)
{
    float xy[3][2], z[3], uv[3][2];
    Poly p;

    /* 1. the truth: the gate says yes only when the second draw draws nothing, and every refusal has its
     * polygon whose second draw does draw pixels (each gate clause's own counterexample) */
    place(xy, z, uv, 20.0f, 2.0f, 0.5f);

    memset(&p, 0, sizeof(p));
    p.attr = OPAQUE;
    p.mode = 0;
    p.va[0] = p.va[1] = p.va[2] = 255;
    memset(p.tex, 255, sizeof(p.tex));
    p.textured = 1;
    derive(&p);
    check(once_for(&p), "a whole polygon is drawn once");
    check(!draws_something(&p, xy, z, uv), "a whole polygon's second draw draws nothing");

    p.attr = 30; /* its own alpha scales every pixel's */
    derive(&p);
    check(!once_for(&p), "a polygon whose alpha is 30 is drawn twice");
    check(draws_something(&p, xy, z, uv), "and its second draw does draw pixels");

    p.attr = OPAQUE;
    p.mode = 3; /* its vertex alpha scales the pixels between its corners */
    p.va[0] = 128;
    derive(&p);
    check(!once_for(&p), "a blended vertex alpha is drawn twice");
    check(draws_something(&p, xy, z, uv), "and its second draw does draw pixels");

    p.mode = 2; /* one that does not say, with a texel part way */
    p.va[0] = 255;
    p.tex[5] = 128;
    derive(&p);
    check(!once_for(&p), "a texel part way is drawn twice");
    check(draws_something(&p, xy, z, uv), "and its second draw does draw pixels");

    p.mode = 1; /* a mask's cut-out: its smoothed texels mix clear into whole */
    memset(p.tex, 0, sizeof(p.tex));
    p.tex[0] = 255;
    derive(&p);
    check(!once_for(&p), "a cut-out is drawn twice with hd_3d_cutout off");
    check(draws_something(&p, xy, z, uv), "and its second draw does draw pixels");

    p.textured = 0;
    derive(&p);
    check(once_for(&p), "untextured it is drawn once (its texels play no part)");

    /* 2. random facts: the gate says yes only when no translucent pixel exists */
    for (int i = 0; i < 20000; ++i) {
        random_poly(&p);
        if (once_for(&p)) {
            check(!draws_something(&p, xy, z, uv), "the gate let through a polygon with translucent pixels");
        }
    }

    /* 3. the picture: random scenes of overlapping polygons, the gate's skipping and not, the same */
    for (int i = 0; i < 2000; ++i) {
        Poly ps[4];
        float xys[4][3][2], zs[4][3], uvs[4][3][2];
        int skip[4], none[4] = {0, 0, 0, 0}, n = 1 + (int)(roll() & 3u);
        Picture full, gated;
        for (int k = 0; k < n; ++k) {
            random_poly(&ps[k]);
            place(xys[k], zs[k], uvs[k], 8.0f + (float)(roll() % 16u), (float)(roll() % 20u) - 4.0f,
                  (float)(roll() % 20u) / 20.0f);
            skip[k] = once_for(&ps[k]);
        }
        scene_picture(&full, ps, xys, zs, uvs, none, n);
        scene_picture(&gated, ps, xys, zs, uvs, skip, n);
        if (memcmp(&full, &gated, sizeof(full)) != 0) {
            check(0, "the gate changed a scene's picture");
        }
    }

    if (failures != 0) {
        printf("FAIL (%d)\n", failures);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
