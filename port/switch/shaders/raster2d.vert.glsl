// RASTER2D (settings.ini raster2d, port/host/switch/raster2d_draw.h): the single-target 2D raster's vertex stage.
// One instanced quad per 8x8 tile of a text BG layer or a sprite, drawn back to front into the picture's image.
// Everything comes from VERTEX BUFFERS -- the six corners (buffer 0) and one 16-byte record an instance (buffer 1,
// divisor 1: the tile's place, its character address, its flags); NO gl_VertexID / gl_InstanceID anywhere (the CB1
// miscompile, STUDY-2D-RASTER section 5). The record is built on the CPU (raster2d_draw.c, which also decodes the
// map entry and applies the flips' bits to the flags): this stage only places the quad in DS dots and hands the
// fragment its tile. The screen is 256 x 192 DS dots whatever the picture's scale (the viewport is the picture).
#version 460

layout(location = 0) in vec2 corner; /* buffer 0: the quad's corner in tile space (0..1) */
layout(location = 1) in uvec4 inst;  /* buffer 1 (divisor 1): sx + 8, sy + 8, the character byte address, the flags */

layout(location = 0) flat out uvec2 tile;   /* the character address, the flags */
layout(location = 1) flat out ivec2 origin; /* the tile's top-left, DS dots (negative at the screen's top/left) */
layout(location = 2) out vec2 loc;          /* the place inside the tile, 0..8, in DS dots (unflipped) */

void main()
{
    tile = uvec2(inst.z, inst.w);
    origin = ivec2(int(inst.x) - 8, int(inst.y) - 8);
    loc = corner * 8.0;
    const float x = float(origin.x) + loc.x;
    const float y = float(origin.y) + loc.y;
    gl_Position = vec4(x / 128.0 - 1.0, 1.0 - y / 96.0, 0.0, 1.0);
}
