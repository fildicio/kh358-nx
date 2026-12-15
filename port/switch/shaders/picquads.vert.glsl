// pic_quads' whole picture (onescreen_deko3d.c, settings.ini pic_quads): the vertex stage. Six vertices a
// quad (two triangles; the corners 0 1 2 2 1 3: top-left, bottom-left, top-right, top-right, bottom-left,
// bottom-right). No vertex buffer -- picquad.vert.glsl's own pattern: the Base uniform says the draw's
// record stream in the lists' words and gl_VertexID the record and its corner within it. The stream's
// first word is the draw's config (bit 0: fold the brightness rule into every fragment -- the frame has no
// image shapes), then the records, one shape index a record, 0xffffffff the ground, the ground FIRST and
// the shape list BACKWARDS after it (port/gfx/pic_quads.h's khdays_pic_quads_records): the draw order is
// the walk's priority order, "replace or discard" (picquads.frag) leaves the first shape shown at the
// texel standing -- ko_pixel_at's break (port/gfx/onescreen.h). The shape's quad keeps one output texel of
// slack (the walk's test is inclusive, px <= x2; the raster's right and bottom edges are not), the
// fragment discards the slack itself, and the quad covers the shape's REACH, not just its
// destination rectangle: a KOF_REPEAT_X/Y shape reaches every column/row (port/gfx/onescreen.h), so
// its quad spans the whole picture on the repeat's axis (picquads_rect.glsl -- shared text with the
// CPU model, tools/tests/pic_quads_test.c; 15 Dec's world-selector bar was its destination rectangle
// only, the repeated band never rasterised). A DS column x and row y are 2 x scale / width - 1 and
// 1 - 2 y scale / height in clip space (row 0 at the top, as quads2d.vert.glsl's and native3d's to_clip).
#version 460

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} shapes;

layout(binding = 0, std140) uniform Base
{
    uint _rec; /* the draw's record stream's config word in the lists' words (the records follow) */
} base;

layout(binding = 1, std140) uniform type_Params /* the block's name must differ from its instance's (uam) */
{
    uint scale;
    uint width;
    uint height;
    uint has3d;
    uint disp3dcnt;
    uint swap_params;
    uint clear_color;
    uint clear_depth;
    uint fog_color;
    uint fog_offset;
    uint fine;
    uint shape_count;
    uvec4 edge_colors;
    uvec4 fog_table[2];
    uint frame;
    uint rule;
    uint masters;
    uint backdrop;
    uint a_upper;
    uint backdrop_w;
    uint backdrop_h;
    uint hide3d;
    float backdrop_scale;
    float backdrop_x;
    float backdrop_y;
    uint piece_count;
    uint is_animated;
    uint unused2; // the 2D's N (0: the picture's)
    uint cull;
    uint lists;
    uint scale3d;
    uint width3d;
    uint height3d;
    uint smooth3d;
    uint hud3d;
    uint list_tiles_x;
    uint over2d;
    uint shape_cache;
    uint piece_cache;
    uint key_cache;
    uint fast;
    uint unused7; // hd_2d_text: bit 1 the upper's text, bit 2 the lower's
    uint split_lean;
    uint split_full;
} Params;

layout(location = 0) flat out uint shape; /* the record's shape index, 0xffffffff the ground */
layout(location = 1) out vec2 ds; /* the corner's place, DS dots: the fragment's texel is at its own */
layout(location = 2) flat out uint cfg; /* the draw's config word (bit 0: fold the brightness rule) */

// the shared record-rect rule (picquads_rect.glsl: shared text with tools/tests/pic_quads_test.c's
// model of this draw -- the two must not drift) in its macro environment
#define KO_FN
#define KOQ_WORD(i, w) shapes._m0[(i) * 20u + (w)]
#define KOQ_FLOAT(i, w) uintBitsToFloat(shapes._m0[(i) * 20u + (w)])
#define KO_FLAGS 0u
#define KO_DST_X1 5u
#define KO_DST_Y1 6u
#define KO_DST_X2 7u
#define KO_DST_Y2 8u
#define KOF_REPEAT_X 0x40u
#define KOF_REPEAT_Y 0x80u
#include "picquads_rect.glsl"

void main()
{
    const uint v = uint(gl_VertexID);
    const uint k = base._rec + 1u + v / 6u;
    const uint c = v % 6u;
    const uint corner = c < 2u ? c : ((c == 2u || c == 3u) ? 2u : (c == 4u ? 1u : 3u));
    const uint s = shapes._m0[k];
    koq_record_rect(s, 1.0 / float(Params.scale), float(Params.width) / float(Params.scale),
                    float(Params.height) / float(Params.scale));
    const float x = (corner & 1u) != 0u ? koq_rect_x2 : koq_rect_x1;
    const float y = (corner & 2u) != 0u ? koq_rect_y2 : koq_rect_y1;
    gl_Position = vec4(2.0 * x * float(Params.scale) / float(Params.width) - 1.0,
                       1.0 - 2.0 * y * float(Params.scale) / float(Params.height), 0.0, 1.0);
    shape = s;
    ds = vec2(x, y);
    cfg = shapes._m0[base._rec];
}
