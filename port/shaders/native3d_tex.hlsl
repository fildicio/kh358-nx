// native3d.hlsl's ps_main() reading the replacements' texels through the texture cache (a buffer texture) instead
// of plain buffer loads: the Switch's hd_texcache (native3d_deko3d.c).
#define NATIVE3D_HD_TEXELS
#include "native3d.hlsl"
