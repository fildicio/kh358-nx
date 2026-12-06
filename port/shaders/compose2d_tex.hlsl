// compose2d.hlsl's cs_main() reading the replacements' texels through the texture cache (a buffer texture) instead
// of plain buffer loads: the Switch's hd_2d_texcache (compose2d_deko3d.c). The PC never builds a pass of it.
#define COMPOSE2D_HD_TEXELS
#include "compose2d.hlsl"
