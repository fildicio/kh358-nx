// pic_quads' quad path algebra (DESIGN.md, settings.ini pic_quads): what one picture quad computes per
// fragment -- port/gfx/onescreen.h's ko_pixel_at broken into the pieces the rasterised path draws. This
// file is SHARED TEXT: picquads.frag.glsl includes it (gen-dksh.py resolves the include) and
// tools/tests/pic_quads_test.c compiles the same text as C against onescreen.h's ko_pixel walk. It must
// stay valid in both languages: conversions spelled KOQ_F/KOQ_U/KOQ_I (the includer maps them to casts or constructors), no vec types, no structs (the two languages spell
// them differently), no out parameters -- one small result travels in the file's koq_image_out_* globals.
//
// The includer sets up onescreen.h's macro environment first (KO_STEPS: KO_FN, KO_SHAPE, KO_KEY,
// KO_ASFLOAT, KO_FLOOR, KO_ABS, KO_SOURCE and -- what the walk itself does not need -- KO_IMAGE, KO_X3D,
// KO_BACKDROP) and provides the steps with onescreen.h's own signatures (ko_channel, ko_mix, ko_over3d,
// ko_bgr555, ko_weight, ko_taps, ko_rule, ko_float, ko_clamp): the C test takes them from
// port/gfx/onescreen.h's KO_STEPS section, picquads.frag.glsl from its onescreen.h copies (the
// gen-switch-compute.py pattern; ko_bright's /16u is a >> 4u there, the same value on unsigned).
//
// The two laws (DESIGN.md 1): the break -- the shape list runs BACKWARDS as quads with replace-or-
// discard, so the walk's first shown shape (ko_pixel_at's break) is the last replace standing; the
// ground -- every mix the walk does is against `under`, the GROUND at the texel (the 3D where its word
// shows it, else the backdrop), so each quad recomputes its mix against the ground read and replaces
// (never a framebuffer blend: that would use the wrong reference under an overlap).
//
// The images are the one blend (DESIGN.md 3): the walk accumulates them in list order into a
// premultiplied stack (earlier-listed images lie OVER later-listed ones -- each one's contribution is
// attenuated by the ones before it) and composites the stack over the walk's winner at the end. The
// same picture falls out of the backwards draw list: the winner's replace erases the images listed
// after it (the walk broke before them), and the images listed before it premultiply-blend over it in
// reverse list order -- earliest listed last, on top. The KOF_NATIVE_FADE run's opacity folds into the
// run's single image (exact: the walk's mix(out, group at alpha, alpha) with one image is a layer at
// alpha x opacity); a run of more than one image with opacity < 1 cannot fold and falls the frame back
// (pic_quads.h's qualification). The per-draw RGBA8 rounding is the path's only inexactness -- the walk
// rounds its image stack once at the end -- and tools/tests/pic_quads_test.c measures it.
//
// A DS texel's words and colours are 8-bit channels, red in bits 0-7; keys match in the DS's 5 bits a
// channel (ko_bgr555). uam divides integers inexactly: no integer division lives here (ko_bright's
// /16u is the steps' own, and its shader copy shifts).

/* koq_shape_at's packed word: bits 0-23 the colour, bit 24 the shape shows the texel (else the caller
 * discards and what an earlier-drawn quad wrote stands), bits 25-26 `from + 1` (the brightness screen:
 * 0 none -- KOF_3D's and the ground's own -- 1 the upper screen's, 2 the lower's; ko_rule's `from`). */
#define KOQ_SHOWN 0x1000000u

/* What is behind every shape at the texel: the 3D where its word shows it, else the frame's backdrop
 * (ko_pixel_at's `under`, onescreen.h's KO_ENSURE_UNDER). */
KO_FN uint koq_ground_at(uint at_x, uint at_y)
{
    const uint x3d = KO_X3D(at_x, at_y);
    return ((x3d >> 24) & 1u) != 0u ? x3d & 0xffffffu : KO_BACKDROP(at_x, at_y);
}

/* fsr_mask's mark (onescreen.h's KO_MARK3D): 1 where the texel's final colour comes from the 3D layer
 * (the present's masked grow reads it from the picture's alpha byte). The ground's and a KOF_3D
 * shape's mark: the 3D where its word shows it. */
KO_FN uint koq_mark3d_at(uint at_x, uint at_y)
{
    return (KO_X3D(at_x, at_y) >> 24u) & 1u;
}

/* The KOF_NATIVE_FADE run holding image shape `i` at the texel (the walk's `group`/`group_alpha` state,
 * onescreen.h's ko_pixel_at): the run id is the shape's own for a fade shape and 0 for a plain one (so
 * plain images share run id 0 with a fade run numbered 0), the state crosses non-image shapes, and --
 * like the walk, whose reach test `continue`s before the state update -- an image that does not reach
 * the texel leaves it alone. The run's opacity is the opacity of the shape that STARTED the run; a
 * single-image run folds it into that image's alpha (pic_quads.h falls frames with wider runs back). */
KO_FN float koq_group_alpha(float px, float py, uint i)
{
    uint group = 0xffffffffu;
    float group_alpha = 1.0f;
    uint k;
    for (k = 0u; k <= i; ++k) {
        const uint flags = KO_SHAPE(k, KO_FLAGS);
        uint next_group;
        if ((flags & KOF_IMAGE) == 0u) {
            continue;
        }
        if (!((px >= ko_float(k, KO_DST_X1) && px <= ko_float(k, KO_DST_X2)) ||
              (flags & KOF_REPEAT_X) != 0u) ||
            !((py >= ko_float(k, KO_DST_Y1) && py <= ko_float(k, KO_DST_Y2)) ||
              (flags & KOF_REPEAT_Y) != 0u)) {
            continue; /* the walk's reach test: no run-state change from a shape that shows nothing here */
        }
        next_group = (flags & KOF_NATIVE_FADE) != 0u ? KO_SHAPE(k, KO_IMAGE_GROUP) : 0u;
        if (next_group != group) {
            group = next_group;
            group_alpha = (flags & KOF_NATIVE_FADE) != 0u ? ko_float(k, KO_IMAGE_ALPHA) : 1.0f;
        }
    }
    return group_alpha;
}

/* One KOF_IMAGE shape's fragment: its premultiplied contribution over what is under it (onescreen.h's
 * ko_pixel_at image branch). koq_image_at sets koq_image_out_rgb (8 bits a channel) and returns the
 * layer's alpha (source alpha times ko_weight and the run's opacity). The walk's samples images at
 * fx+src with no repeat/mirror/round handling (the image branch runs before them) -- kept. */
KO_FN uint koq_image_out_rgb;
KO_FN float koq_image_out_a;
KO_FN uint koq_image_out_clear; /* 1 when the image drops the walk's `through`: its content is at this
                                * texel and the mark (koq_mark3d_at's rule) must clear */

KO_FN float koq_image_at(float px, float py, uint i)
{
    const uint flags = KO_SHAPE(i, KO_FLAGS);
    const float x1 = ko_float(i, KO_DST_X1), y1 = ko_float(i, KO_DST_Y1);
    const float x2 = ko_float(i, KO_DST_X2), y2 = ko_float(i, KO_DST_Y2);
    const float sx = ko_float(i, KO_SCALE_X), sy = ko_float(i, KO_SCALE_Y);
    float fx, fy;
    uint t;
    koq_image_out_rgb = 0u;
    koq_image_out_a = 0.0f;
    koq_image_out_clear = 0u;
    if (!(((px >= x1 && px <= x2) || (flags & KOF_REPEAT_X) != 0u) &&
          ((py >= y1 && py <= y2) || (flags & KOF_REPEAT_Y) != 0u))) {
        return 0.0f;
    }
    fx = (px - x1) / sx;
    fy = (py - y1) / sy;
    t = KO_IMAGE(KO_SHAPE(i, KO_KEYS), fx + ko_float(i, KO_SRC_X), fy + ko_float(i, KO_SRC_Y));
    koq_image_out_rgb =
        (flags & KOF_DIM) != 0u ? ko_mix(0u, t & 0xffffffu, ko_float(i, KO_OPACITY)) : t & 0xffffffu;
    {
        const float a = KOQ_F((t >> 24)) / 255.0f * ((flags & KOF_WEIGHT) != 0u ? ko_weight(i, px, py) : 1.0f);
        const float group_alpha = koq_group_alpha(px, py, i);
        koq_image_out_a = a * group_alpha;
        /* the walk's through for this image's run is 1.0f - (1.0f - group_through) * group_alpha
         * (onescreen.h's fold) -- with the run's own one image that is this very expression, and a run
         * of more than one image runs at opacity 1 (pic_quads.h's qualify) where it drops below 1 iff
         * one image's own does. "drops below 1" is the mark clear -- and in floats it is NOT `a > 0`:
         * an alpha the 1.0f - a rounds away clears nothing (the fuzz catches the difference) */
        koq_image_out_clear = (1.0f - (1.0f - (1.0f - a)) * group_alpha) < 1.0f ? 1u : 0u;
    }
    return koq_image_out_a;
}

KO_FN uint koq_shape_out_mark; /* the fragment's fsr_mask mark when the shape gives the texel: the 3D's
                               * for a KOF_3D shape (it shows the 3D itself), else none (a 2D shape's
                               * texel won: no 3D mark, onescreen.h's KO_MARK3D) */

/* One non-image shape's fragment -- ko_pixel_at's own iteration for shape `i` (its body from the reach
 * test to the break) with the walk around it left out: the shape either gives the texel (KOQ_SHOWN set,
 * the caller replaces with the colour) or does not reach/show it (0, the caller discards and what
 * earlier-drawn quads wrote stands -- the walk goes on). `over2d` is ko_pixel's own (1: the 3D word's
 * bit 25 blends its colour over the winner; 0: skips the read -- the quads' frames require 0). */
KO_FN uint koq_shape_at(float px, float py, float texel, uint i, uint at_x, uint at_y, uint a_upper, uint over2d)
{
    const uint flags = KO_SHAPE(i, KO_FLAGS);
    const float x1 = ko_float(i, KO_DST_X1), y1 = ko_float(i, KO_DST_Y1);
    const float x2 = ko_float(i, KO_DST_X2), y2 = ko_float(i, KO_DST_Y2);
    const float sx = ko_float(i, KO_SCALE_X), sy = ko_float(i, KO_SCALE_Y);
    const float w = ko_float(i, KO_SRC_W), h = ko_float(i, KO_SRC_H);
    float fx, fy;
    uint colour;
    koq_shape_out_mark = 0u;
    if (!(((px >= x1 && px <= x2) || (flags & KOF_REPEAT_X) != 0u) &&
          ((py >= y1 && py <= y2) || (flags & KOF_REPEAT_Y) != 0u))) {
        return 0u;
    }
    if ((flags & KOF_3D) != 0u) {
        /* the picture's 3D itself where the shape is (a field behind a page, dimmed with `dim`): the
         * ground's own colour, `from` -1 (the ground's), and the walk breaks here -- and the ground's
         * own mark: the texel's colour is the 3D's wherever the 3D is (KO_MARK3D's rule) */
        const uint under = koq_ground_at(at_x, at_y);
        koq_shape_out_mark = koq_mark3d_at(at_x, at_y);
        return ((flags & KOF_DIM) != 0u ? ko_mix(0u, under, ko_float(i, KO_OPACITY)) : under) | KOQ_SHOWN;
    }
    fx = (px - x1) / sx;
    fy = (py - y1) / sy;
    {
        /* the output texel's two sides in the source's dots, turned over as the shape turns it */
        float ax = texel / sx, ay = 0.0f, bx = 0.0f, by = texel / sy;
        if ((flags & KOF_ROUND) != 0u) {
            /* its corners: outside the quarter circle, what is under the shape */
            const float r = ko_float(i, KO_ROUND);
            const float dx = r - (fx < w - fx ? fx : w - fx), dy = r - (fy < h - fy ? fy : h - fy);
            if (dx > 0.0f && dy > 0.0f && dx * dx + dy * dy > r * r) {
                return 0u;
            }
        }
        if ((flags & (KOF_REPEAT_X | KOF_REPEAT_Y)) != 0u) {
            const float lx = (x2 - x1) / sx, ly = (y2 - y1) / sy;
            if ((flags & KOF_REPEAT_X) != 0u && lx > 0.0f) {
                fx = fx - lx * KO_FLOOR(fx / lx);
            }
            if ((flags & KOF_REPEAT_Y) != 0u && ly > 0.0f) {
                fy = fy - ly * KO_FLOOR(fy / ly);
            }
        }
        if ((flags & KOF_MIRROR_X) != 0u) {
            fx = w - fx;
            ax = -ax;
        }
        if ((flags & KOF_MIRROR_Y) != 0u) {
            fy = h - fy;
            by = -by;
        }
        {
            /* the source texels the output texel covers, averaged (below) */
            const uint nx = ko_taps(sx), ny = ko_taps(sy), lower = (flags & KOF_LOWER) != 0u ? 1u : 0u;
            const uint from_a = (lower != 0u) == (a_upper == 0u) ? 1u : 0u;
            const float src_x = ko_float(i, KO_SRC_X), src_y = ko_float(i, KO_SRC_Y);
            float sum0 = 0.0f, sum1 = 0.0f, sum2 = 0.0f;
            uint shown_count = 0u, j, m, k;
            for (j = 0u; j < nx; ++j) {
                for (m = 0u; m < ny; ++m) {
                    const float u = (KOQ_F(j) + 0.5f) / KOQ_F(nx) - 0.5f, v = (KOQ_F(m) + 0.5f) / KOQ_F(ny) - 0.5f;
                    float qx = fx + u * ax + v * bx, qy = fy + u * ay + v * by;
                    uint got, shown, c;
                    if (nx * ny > 1u) {
                        /* the footprint stays inside the source rectangle, not on its neighbours */
                        qx = ko_clamp(qx, 0.0f, w - 0.001f);
                        qy = ko_clamp(qy, 0.0f, h - 0.001f);
                    }
                    got = KO_SOURCE(lower, src_x + qx, src_y + qy);
                    /* not shown over the 3D, or a colour made transparent: what is under the shape */
                    shown = (flags & KOF_FORCE) != 0u || (got >> 24) != 0u ? 1u : 0u;
#ifndef PIC_QUADS_SABOTAGE
                    for (k = 0u; k < KO_SHAPE(i, KO_KEY_COUNT); ++k) {
                        if (ko_bgr555(got) == KO_KEY_AT(i, k)) {
                            shown = 0u;
                        }
                    }
#else
                    (void)k; /* the sabotage: the colour keys ignored */
#endif
                    if (shown != 0u) {
                        if (from_a != 0u && (got >> 24) != 0u) {
                            c = ko_over3d(got, KO_X3D(at_x, at_y));
                        } else {
                            c = got & 0xffffffu;
                        }
                        if ((flags & KOF_SEE_THROUGH) != 0u &&
                            ko_bgr555(got) == (KO_SHAPE(i, KO_SEE_THROUGH) & 0x7fffu)) {
                            /* that colour over what is under the shape, at its opacity */
                            c = ko_mix(koq_ground_at(at_x, at_y), c,
                                       KOQ_F(((KO_SHAPE(i, KO_SEE_THROUGH) >> 16) & 255u)) / 255.0f);
                        }
                        ++shown_count;
                    } else {
                        c = koq_ground_at(at_x, at_y);
                    }
                    sum0 += KOQ_F(ko_channel(c, 0u));
                    sum1 += KOQ_F(ko_channel(c, 1u));
                    sum2 += KOQ_F(ko_channel(c, 2u));
                }
            }
            if (shown_count == 0u) {
                return 0u; /* nothing of it shown here: the walk goes on */
            }
            {
                const float n = KOQ_F((nx * ny));
                colour = KOQ_U((sum0 / n + 0.5f)) | (KOQ_U((sum1 / n + 0.5f)) << 8) | (KOQ_U((sum2 / n + 0.5f)) << 16);
            }
        }
    }
    if ((flags & KOF_DIM) != 0u) {
        colour = ko_mix(0u, colour, ko_float(i, KO_OPACITY)); /* toward black, whatever is under it */
    }
    if ((flags & KOF_WEIGHT) != 0u) {
        colour = ko_mix(koq_ground_at(at_x, at_y), colour, ko_weight(i, px, py));
    }
    if (over2d != 0u) {
        const uint x3d = KO_X3D(at_x, at_y);
        if (((x3d >> 25) & 1u) != 0u) {
            colour = ko_mix(colour, x3d & 0xffffffu, KOQ_F(((x3d >> 26) & 31u)) / 31.0f);
            /* a 3D drawn over all the 2D won where it covers the texel whole (its alpha 31) and the 3D
             * is there; a half-covering blend keeps the 2D's mark (KO_MARK3D's rule, line for line) */
            koq_shape_out_mark =
                ((x3d >> 26) & 31u) == 31u && ((x3d >> 24) & 1u) != 0u ? 1u : 0u;
        }
    }
    return colour | KOQ_SHOWN | (((flags & KOF_LOWER) != 0u ? 2u : 1u) << 25);
}

/* The quad path's whole picture as a CPU model (tools/tests/pic_quads_test.c's reference twin of the
 * draw -- the rasterised quads' geometry included: KOQ_RECORD_COVERS gates each record by the vertex
 * stage's emission, picquads_rect.glsl): KOQ_RECORD(k) reads the draw's k-th record -- a shape index, 0xffffffff the ground record --
 * for k < record_count (the records' own count: the ground's included). The records run the shape list
 * backwards; the ground writes first, each later record replaces (a shown shape) or premultiply-blends
 * (an image) over what the records before it left. The image blend models the framebuffer: the
 * fragment's premultiplied output quantised to 8 bits, then src x ONE + dst x (1 - src alpha) rounded
 * back to 8 bits per draw (the walk rounds its stack once -- the model's whole deviation from ko_pixel).
 * `from` tracks the walk's: the winner's (KOF_LOWER ? 1 : 0), -1 where the ground or a KOF_3D shape
 * gave the texel, and -- when no shape gave it and an image contributed (the walk's `if (from < 0)
 * from = image_from`) -- the first contributing image's own screen. */
#ifdef KOQ_RECORD
KO_FN uint koq_mark; /* the frame's fsr_mask mark at the texel: what the picture's alpha byte must hold */

KO_FN uint koq_pixel_at(float px, float py, float texel, uint at_x, uint at_y, uint record_count, uint rule,
                        uint masters, float half, uint a_upper, uint over2d)
{
    uint result = koq_ground_at(at_x, at_y);
    int from = -1;
    int image_from = -1;
    uint contributed = 0u;
    float mark = KOQ_F(koq_mark3d_at(at_x, at_y)); /* the records' mark, drawn in order: a replace writes
                                                    * its own, a contributing image clears it (and a
                                                    * later replace erases that clear with the image) */
    uint k;
    for (k = 0u; k < record_count; ++k) {
        const uint s = KOQ_RECORD(k);
#ifdef KOQ_RECORD_COVERS
        /* the vertex stage's emission (picquads_rect.glsl): a record whose quad covers no fragment
         * of this texel never runs here -- what the earlier-drawn records wrote stands. The test
         * defines this; the fragment stage rasterises instead and leaves it out */
        if (!KOQ_RECORD_COVERS(s)) {
            continue;
        }
#endif
        if (s == 0xffffffffu) {
            result = koq_ground_at(at_x, at_y);
            from = -1;
            mark = KOQ_F(koq_mark3d_at(at_x, at_y));
            continue;
        }
        if ((KO_SHAPE(s, KO_FLAGS) & KOF_IMAGE) != 0u) {
            const float a = koq_image_at(px, py, s);
            if (a > 0.0f) {
                /* premultiplied over with the framebuffer's rounding: src quantised to 8 bits first */
                const uint sr = KOQ_U((KOQ_F((koq_image_out_rgb & 255u)) * a + 0.5f));
                const uint sg = KOQ_U((KOQ_F(((koq_image_out_rgb >> 8) & 255u)) * a + 0.5f));
                const uint sb = KOQ_U((KOQ_F(((koq_image_out_rgb >> 16) & 255u)) * a + 0.5f));
                const uint sa = KOQ_U((a * 255.0f + 0.5f));
                const float keep = KOQ_F((255u - sa)) / 255.0f;
                result = (KOQ_U((KOQ_F(sr) + KOQ_F((result & 255u)) * keep + 0.5f)) & 255u) |
                         ((KOQ_U((KOQ_F(sg) + KOQ_F(((result >> 8) & 255u)) * keep + 0.5f)) & 255u) << 8) |
                         ((KOQ_U((KOQ_F(sb) + KOQ_F(((result >> 16) & 255u)) * keep + 0.5f)) & 255u) << 16);
                contributed = 1u;
                image_from = (KO_SHAPE(s, KO_FLAGS) & KOF_LOWER) != 0u ? 1 : 0;
            }
            if (koq_image_out_clear != 0u) {
#ifdef PIC_QUADS_SABOTAGE_ALPHA /* the sabotage: the alpha factors left as the colour's (ONE,
                                * INV_SRC_ALPHA) -- the mark OVERS instead of clearing, so a covered
                                * 3D texel keeps its mark and the walk's do not */
                mark = a + (1.0f - a) * mark;
#else
                mark = 0.0f; /* the images' pixels cover part of the texel: 2D content in it */
#endif
            }
            continue;
        }
        {
            const uint r = koq_shape_at(px, py, texel, s, at_x, at_y, a_upper, over2d);
            if ((r & KOQ_SHOWN) != 0u) {
                result = r & 0xffffffu;
                from = KOQ_I(((r >> 25) & 3u)) - 1;
#ifdef PIC_QUADS_SABOTAGE_ALPHA
                mark = KOQ_F(koq_shape_out_mark) + (1.0f - KOQ_F(koq_shape_out_mark)) * mark;
#else
                mark = KOQ_F(koq_shape_out_mark);
#endif
            }
        }
    }
    if (from < 0 && contributed != 0u) {
        from = image_from;
    }
    koq_mark = mark >= 0.5f ? 1u : 0u; /* the present reads the byte at 0.5 (present_fsr_mask.frag.glsl) */
    return ko_rule(result, from, rule, masters, px, half);
}
#endif /* KOQ_RECORD */
