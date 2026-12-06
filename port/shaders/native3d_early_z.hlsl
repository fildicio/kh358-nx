// native3d_fast_z.hlsl's ps_main() with the depth and stencil tests before the shading: hd_3d_early's, for the
// translucent draws that write no depth (native3d_deko3d.c).
#define NATIVE3D_EARLY
#define NATIVE3D_RASTER_DEPTH
#define NATIVE3D_HD_TEXELS
#define NATIVE3D_VRAM_TEXELS
#include "native3d.hlsl"
