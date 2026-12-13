// pic_raster's picture quads (onescreen_deko3d.c, settings.ini pic_raster): the vertex stage. Six vertices a
// quad (two triangles; the corners 0 1 2 2 1 3: top-left, bottom-left, top-right, top-right, bottom-left,
// bottom-right). No vertex buffer -- quads2d.vert.glsl's pattern: the Base uniform says the draw's first
// record in the lists' words (one shape index a record, 0xffffffff the ground) and gl_VertexID the record
// and its corner within it. The records run the shape list backwards (port/gfx/onescreen_raster.h): each
// shape's fragment replaces the texel or discards, so the walk's "first shape shown gives the texel"
// (port/gfx/onescreen.h's ko_pixel_at break) is the last replace standing. The shape's quad keeps one output
// texel of slack (the walk's test is inclusive, px <= x2; the raster's right and bottom edges are not), the
// fragment discards the slack itself. A DS column x and row y are 2 x scale / width - 1 and
// 1 - 2 y scale / height in clip space (row 0 at the top, as quads2d.vert.glsl's and native3d's to_clip).
#version 460

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} shapes;

layout(binding = 0, std140) uniform Base
{
    uint _rec; /* the draw's first record in the lists' words */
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

void main()
{
    const uint v = uint(gl_VertexID);
    const uint k = base._rec + v / 6u;
    const uint c = v % 6u;
    const uint corner = c < 2u ? c : ((c == 2u || c == 3u) ? 2u : (c == 4u ? 1u : 3u));
    const uint s = shapes._m0[k];
    float x1, y1, x2, y2;
    if (s == 0xffffffffu)
    {
        x1 = 0.0;
        y1 = 0.0;
        x2 = float(Params.width) / float(Params.scale);
        y2 = float(Params.height) / float(Params.scale);
    }
    else
    {
        const float e = 1.0 / float(Params.scale); // one output texel of slack
        x1 = uintBitsToFloat(shapes._m0[s * 20u + 5u]) - e;
        y1 = uintBitsToFloat(shapes._m0[s * 20u + 6u]) - e;
        x2 = uintBitsToFloat(shapes._m0[s * 20u + 7u]) + e;
        y2 = uintBitsToFloat(shapes._m0[s * 20u + 8u]) + e;
    }
    const float x = (corner & 1u) != 0u ? x2 : x1;
    const float y = (corner & 2u) != 0u ? y2 : y1;
    gl_Position = vec4(2.0 * x * float(Params.scale) / float(Params.width) - 1.0,
                       1.0 - 2.0 * y * float(Params.scale) / float(Params.height), 0.0, 1.0);
    shape = s;
    ds = vec2(x, y);
}
