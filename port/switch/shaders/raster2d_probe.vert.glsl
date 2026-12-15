// raster2d_probe's slim tile draw (settings.ini raster2d_probe, STUDY-2D-RASTER's step 1): the
// vertex stage. The micro-benchmark of the tile quads the single-target raster design proposes:
// one instanced quad an 8x8 DS tile scaled to the HD size (section 2: "the vertex stage decodes
// the map entry (tile, flips, palette) per 8x8 tile; the fragment fetches an indexed texel +
// palette"). Everything comes from VERTEX BUFFERS -- the six corners (buffer 0) and one record an
// instance (buffer 1, divisor 1): tile x, tile y and the DS text map entry. NO gl_VertexID /
// gl_InstanceID anywhere: the CB1 miscompile (STUDY section 5, uam's constant-array lowering) and
// the "corners from a vertex buffer" rule; the record's own words carry the instance's identity.
// The map entry is the DS's own text map word (frame.h's KDL map entries): bits 0-9 the tile,
// bit 10 the horizontal flip, bit 11 the vertical flip, bits 12-15 the palette bank.
#version 460

layout(binding = 0, std140) uniform type_Constants
{
    uint width;  /* the throwaway target's texels across (2048) */
    uint height; /* and down (1024): 2,097,152 fragments of 8x8 tiles at 16x16 output texels */
    uint tile;   /* the output texels a tile's side (8 DS dots x the HD scale, 2x: 16) */
} Constants;

layout(location = 0) in vec2 corner; /* buffer 0: the quad's corner in tile space (0..1) */
layout(location = 1) in uvec4 inst;  /* buffer 1 (divisor 1): tile x, tile y, the map entry, 0 */

layout(location = 0) flat out uint tile_no; /* the entry's tile, 0..1023 */
layout(location = 1) flat out uint palette; /* the entry's palette bank, 0..15 */
layout(location = 2) out vec2 uv;           /* the DS texel's place in the tile, 0..8 (flips in) */

void main()
{
    const uint entry = inst.z;
    tile_no = entry & 0x3ffu;
    palette = (entry >> 12) & 0xfu;
    uv = vec2((entry & 0x400u) != 0u ? 1.0 - corner.x : corner.x, /* the entry's flips */
              (entry & 0x800u) != 0u ? 1.0 - corner.y : corner.y) * 8.0;
    const float x = float(inst.x * Constants.tile) + corner.x * float(Constants.tile);
    const float y = float(inst.y * Constants.tile) + corner.y * float(Constants.tile);
    gl_Position = vec4(2.0 * x / float(Constants.width) - 1.0,
                       1.0 - 2.0 * y / float(Constants.height), 0.0, 1.0);
}
