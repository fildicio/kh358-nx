// Fix 4, the elements as the GPU's quads (compose2d_deko3d.c, settings.ini hd_2d_quads): the vertex stage.
// Six vertices a quad (two triangles; the corners 0 1 2 2 1 3: top-left, bottom-left, top-right, top-right, bottom-left,
// bottom-right). No vertex buffer: the Base uniform says the draw's first record in the list (a band draw's
// own slot's range, zero for the over-picture quads) and gl_VertexID the record and its corner within it. The
// quads are the list at the description's end (compose2d_deko3d.c's QUAD_AT): their count, the N as a float, then nine words a quad -- its left, top, right and
// bottom (DS pixels, floats), its texels a DS pixel across and down (floats), its texels across | down << 16, its first
// texel's word in hd, and its kind (bit 0: direct colour; bits 1-3: the slot layer's extended palette slot).
// A DS column x and row y are x / 128 - 1 and 1 - y / 96 in clip space (row 0 at the top, as native3d_deko3d.c's to_clip).
#version 460

layout(binding = 0, std430) readonly buffer desc
{
    uint _m0[];
} desc_1;

layout(binding = 0, std140) uniform Base
{
    uint _rec; /* the draw's first record in the list, a band draw's slot's own range; zero draws the list's front */
} base;

layout(location = 0) flat out uint quad;
layout(location = 1) out vec2 ds; /* the corner's place, DS pixels: the fragment's texel is at its own */

#define QUAD_AT 63488u
#define QUAD_HEAD 2u
#define QUAD_WORDS 9u

void main()
{
    const uint v = uint(gl_VertexID);
    const uint k = base._rec + v / 6u;
    const uint c = v % 6u;
    const uint corner = c < 2u ? c : ((c == 2u || c == 3u) ? 2u : (c == 4u ? 1u : 3u));
    const uint b = QUAD_AT + QUAD_HEAD + k * QUAD_WORDS;
    const float x = uintBitsToFloat(desc_1._m0[b + ((corner & 1u) != 0u ? 2u : 0u)]);
    const float y = uintBitsToFloat(desc_1._m0[b + ((corner & 2u) != 0u ? 3u : 1u)]);
    gl_Position = vec4(x / 128.0 - 1.0, 1.0 - y / 96.0, 0.0, 1.0);
    quad = k;
    ds = vec2(x, y);
}
