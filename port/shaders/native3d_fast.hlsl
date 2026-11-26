// native3d.hlsl's ps_main() reading the DS's texture memory and the replacements through the texture cache (buffer
// textures) instead of plain buffer loads: the Switch's hd_3d_cache (native3d_deko3d.c).
#define NATIVE3D_HD_TEXELS
#define NATIVE3D_VRAM_TEXELS
#include "native3d.hlsl"
