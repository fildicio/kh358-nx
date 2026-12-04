// hd_3d_ds_wrap's native3d_ds_lean_early.hlsl ps_main() for the polygons clamped both ways (NATIVE3D_DS_WRAP_CLAMP in
// native3d_hd.hlsl): no per-pixel wrap choice.
#define NATIVE3D_EARLY
#define NATIVE3D_SLIM_DS
#define NATIVE3D_DS_LEAN
#define NATIVE3D_DS_WRAP_CLAMP
#include "native3d_hd.hlsl"
