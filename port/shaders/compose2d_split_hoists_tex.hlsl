// compose2d_split_hoists.hlsl reading the replacements' texels through the texture cache (a buffer
// texture, COMPOSE2D_HD_TEXELS) instead of plain buffer loads: gpu2d_split and gpu2d_hoists with
// hd_2d_texcache (compose2d_deko3d.c). The PC never builds a pass of it.
#define KD_GPU2D_SPLIT
#define KD_GPU2D_HOISTS
#define COMPOSE2D_HD_TEXELS
#include "compose2d.hlsl"
