// compose2d_split.hlsl reading the replacements' texels through the texture cache (a buffer
// texture) instead of plain buffer loads: gpu2d_split with hd_2d_texcache (compose2d_deko3d.c).
// The PC never builds a pass of it.
#define KD_GPU2D_SPLIT
#define COMPOSE2D_HD_TEXELS
#include "compose2d.hlsl"
