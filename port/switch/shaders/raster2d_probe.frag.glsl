// raster2d_probe's slim tile draw: the fragment stage -- the real BG tile's own lookup, the thing
// the measurement is of: an indexed texel (the tile's 4-bit indices, 8 rows of 8 nibbles = 8 words
// a tile in the synthetic DS-shaped sheet) then its palette colour (16 banks of 16 BGR555-style
// entries packed as RGBA8 words). The data is synthetic (the probe never reads the game's VRAM or
// palettes -- it must never touch anything the picture uses), the SHAPE is the DS's: the same
// indexed-texel + palette fetch raster2d.frag would do for a plain KDK_TEXT layer. Transparent
// index 0 reads as alpha 0 (the DS's rule); nothing reads the throwaway target either way.
#version 460

layout(binding = 0, std430) readonly buffer type_Tiles
{
    uint _m0[];
} tiles;

layout(binding = 1, std430) readonly buffer type_Palette
{
    uint _m0[];
} palette;

layout(location = 0) flat in uint tile_no;
layout(location = 1) flat in uint pal;
layout(location = 2) in vec2 uv;

layout(location = 0) out vec4 out_color;

void main()
{
    const ivec2 t = clamp(ivec2(floor(uv)), ivec2(0), ivec2(7)); /* the DS texel in the tile */
    const uint word = tiles._m0[tile_no * 8u + uint(t.y)];
    const uint idx = (word >> (uint(t.x) * 4u)) & 0xfu;
    const uint rgba = palette._m0[pal * 16u + idx];
    out_color = vec4(float(rgba & 0xffu) / 255.0, float((rgba >> 8) & 0xffu) / 255.0,
                     float((rgba >> 16) & 0xffu) / 255.0, idx != 0u ? 1.0 : 0.0);
}
