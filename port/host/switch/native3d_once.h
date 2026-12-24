/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_3d_once_skin: whether a GPU-skinned two-pass polygon's second, translucent draw is sure to draw nothing,
 * so the run may skip it (native3d_deko3d.c; its no_translucent_pixels answers the same question for a polygon
 * whose rows are the list's). Plain C on purpose: the Switch build and the host test
 * (tools/tests/native3d_once_test.c) compile the same function, so what the test proves is what runs.
 *
 * The pixel algebra it rests on (port/shaders/g3d_polygon.hlsli polygon_alpha and polygon_color): a mod
 * polygon's pixel alpha is its attr alpha (31: whole) times its vertex alpha there (a skinned row's, the skin
 * kernel's), times the texel's, 0..31. A two-pass polygon draws its 31-pixels in its first draw and its
 * 1..30-pixels in its second, translucent one (a 0-pixel is discarded in both), so the second draw draws
 * nothing when no pixel's alpha can land in 1..30:
 *
 * - `alpha31`: the polygon's own alpha is 31. The run takes only those (native3d_deko3d.c); a lesser one
 *   scales every pixel's alpha down into the translucent range at whole-vertex, whole-texel places;
 * - `translucent`: KhdaysG3dPolygon's mark (g3d.h). Clear means the polygon's alpha is whole (its attr's
 *   1..30 would mark it) and its mesh's vertex alpha never scales -- only a blended mesh's corner colours
 *   write the rows' alpha (models.cpp's own rows, skin_lean.comp's kernel rows: 1.0 otherwise) -- and its
 *   texture and vertex colours hold nothing part way (model_load.cpp marks such a mesh translucent at load);
 * - `textured`: the polygon draws with a texture at all (a skinned triangle's is its replacement's, or none);
 * - `replacement_whole`: opaque_replacement's answer (native3d_deko3d.c) for that texture: every texel whole
 *   in the shader's 5 bits, so no sampled alpha is in between -- smoothed texels and smaller copies included.
 */
#ifndef KHDAYS_NATIVE3D_ONCE_H
#define KHDAYS_NATIVE3D_ONCE_H

/* Whether a two-pass polygon's first, opaque draw is sure to draw nothing: its corners' alpha all under whole
 * (`kind` KHDAYS_G3D_TRANSLUCENT_FAINT, g3d.h), so no pixel's reaches 31 whatever its texture. */
static inline int khdays_native3d_faint_skin(int kind)
{
#ifdef KHDAYS_FAINT_SABOTAGE
    return kind != 0; /* the host test's: a mixed triangle's whole pixels lost */
#else
    return kind == 2;
#endif
}

#ifdef KHDAYS_ONCE_SKIN_SABOTAGE
/* the host test's sabotages (tools/tests/native3d_once_test.c, native3d_once_test.sh): each must be caught.
 * 1 trusts every polygon the run feeds it, only looking at its own alpha; 2 skips the texture (a texel
 * with in-between alpha drawn once); 3 skips the translucent mark (a translucent mesh drawn once). */
static inline int khdays_native3d_once_skin(int alpha31, int translucent, int textured, int replacement_whole)
{
#if KHDAYS_ONCE_SKIN_SABOTAGE == 2
    (void)textured;
    (void)replacement_whole;
    return alpha31 != 0 && translucent == 0;
#elif KHDAYS_ONCE_SKIN_SABOTAGE == 3
    return alpha31 != 0 && (textured == 0 || replacement_whole != 0) && translucent >= 0;
#else
    (void)translucent;
    (void)textured;
    (void)replacement_whole;
    return alpha31 != 0;
#endif
}
#else
static inline int khdays_native3d_once_skin(int alpha31, int translucent, int textured, int replacement_whole)
{
    return alpha31 != 0 && translucent == 0 && (textured == 0 || replacement_whole != 0);
}
#endif

#endif
