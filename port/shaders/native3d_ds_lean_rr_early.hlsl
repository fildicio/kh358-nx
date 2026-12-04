// hd_3d_ds_wrap's native3d_ds_lean_early.hlsl ps_main() for the polygons repeating both ways, flipping neither (NATIVE3D_DS_WRAP_REPEAT in
// native3d_hd.hlsl): no per-pixel wrap choice.
#define NATIVE3D_EARLY
#define NATIVE3D_SLIM_DS
#define NATIVE3D_DS_LEAN
#define NATIVE3D_DS_WRAP_REPEAT
#include "native3d_hd.hlsl"
