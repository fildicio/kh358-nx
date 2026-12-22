// depth_prepass (native3d_deko3d.c): a solid HD room polygon's depth alone, before the picture's pass -- no colour,
// no texture, nothing read: the rasterizer writes the depth (the same vertex shader as its colour pass, so the same
// depth to the bit), and the colour pass then shades only the pixels that end nearest (LEQUAL against it).
#version 460
layout(early_fragment_tests) in;
void main()
{
}
