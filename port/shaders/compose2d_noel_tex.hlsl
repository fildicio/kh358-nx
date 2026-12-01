// compose2d_noel.hlsl with the replacements read through the texture cache (compose2d_tex.hlsl's
// hd_2d_texcache): hd_2d_split's pick for an element-free engine when the texcache lever is on.
#define COMPOSE2D_HD_TEXELS
#define KD_NO_ELEMENTS
#include "compose2d.hlsl"
