// pic_quads' record quad rectangle (picquads.vert.glsl's emission) as SHARED TEXT: picquads.vert.glsl
// includes it and tools/tests/pic_quads_test.c compiles the same text as C to model what the rasteriser
// actually draws (picquads_math.glsl's koq_pixel_at with KOQ_RECORD_COVERS) -- the two must not drift,
// picquads_math.glsl's own pattern. It must stay valid in both languages: conversions spelled
// KOQ_ASFLOAT, no vec types, no structs, no out parameters -- the rectangle travels in the koq_rect_*
// globals (koq_image_out_*'s pattern).
//
// The one rule a plain destination rectangle gets wrong (15 Dec's world-selector bar, shot-bar-missing
// .jpg): a KOF_REPEAT_X/Y shape reaches EVERY column/row (port/gfx/onescreen.h's reach test -- "its
// source repeated along its rows, across every column"), not just its destination rectangle. Its quad
// must cover the whole span on the repeat's axis (port/host/switch/pic_tilebox.h's reach box does the
// same for the tile lists) or the repeated band is never rasterised and whatever the earlier-drawn
// quads wrote -- the ground -- shows there: the compute walk draws the full-width black bar of
// port/ui/compositions/port_days.txt's `repeat x` shape, the quads drew only its 2.2-dot rectangle.
//
// The includer defines KOQ_WORD(i, w) (the shape i's w-th word), KOQ_FLOAT(i, w) (the word read as a
// float) and has onescreen.h's KO_* / KOF_* words first (picquads.frag.glsl's own copies of them). `e` is one output texel of slack
// (the walk's test is inclusive, px <= x2; the raster's right and bottom edges are not -- the fragment
// discards the slack itself); picture_w/h are the whole picture in DS dots.
KO_FN float koq_rect_x1, koq_rect_y1, koq_rect_x2, koq_rect_y2;

KO_FN void koq_record_rect(uint s, float e, float picture_w, float picture_h)
{
    if (s == 0xffffffffu) {
        koq_rect_x1 = 0.0f;
        koq_rect_y1 = 0.0f;
        koq_rect_x2 = picture_w;
        koq_rect_y2 = picture_h;
        return;
    }
    koq_rect_x1 = KOQ_FLOAT(s, KO_DST_X1) - e;
    koq_rect_y1 = KOQ_FLOAT(s, KO_DST_Y1) - e;
    koq_rect_x2 = KOQ_FLOAT(s, KO_DST_X2) + e;
    koq_rect_y2 = KOQ_FLOAT(s, KO_DST_Y2) + e;
#ifdef PIC_QUADS_SABOTAGE_RECT
    return; /* the sabotage: the destination rectangle only -- a repeat's reach is not emitted */
#endif
    if ((KOQ_WORD(s, KO_FLAGS) & KOF_REPEAT_X) != 0u) {
        koq_rect_x1 = 0.0f;
        koq_rect_x2 = picture_w;
    }
    if ((KOQ_WORD(s, KO_FLAGS) & KOF_REPEAT_Y) != 0u) {
        koq_rect_y1 = 0.0f;
        koq_rect_y2 = picture_h;
    }
}
