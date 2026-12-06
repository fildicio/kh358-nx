// B2, the elements as band images (compose2d_deko3d.c): the bands' atlas cleared before their draws.
// Each BG slot's band is a block of the atlas, 256 x 192 at the head's N; the head (BAND_AT) says which
// slot takes which block and the rectangle the frame's elements draw into, unioned with the last
// composed frame's, so a place an element left cannot show the elements that were there before. The
// submit writes that rectangle into this pass's uniform and dispatches only its extent -- the whole
// atlas is never walked, the clear is as small as what a frame draws (the first build cleared it all,
// 98,304 groups a frame, and jammed the GPU); the compose never reads past the same rectangle.
// A thread a texel, the dispatch the rectangle's.
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0, std140) uniform Rect
{
    uvec4 r; /* the slot's drawn rectangle, atlas texels: x0, y0, then x1/y1 one past the last */
} u;

layout(binding = 0, rgba8) uniform image2D bands;

void main()
{
    const uvec2 p = u.r.xy + gl_GlobalInvocationID.xy;
    if (p.x >= u.r.z || p.y >= u.r.w) {
        return; /* the rectangle's edge, not a multiple of the group's size */
    }
    imageStore(bands, ivec2(p), vec4(0.0));
}
