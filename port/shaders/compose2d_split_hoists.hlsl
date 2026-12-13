// compose2d_split.hlsl with gpu2d_hoists: the layer walk, the OAM scan and the fold's plan capture
// their per-dot work once per dot (compose.h's KD_HOIST_* / KD_GPU2D_HOISTS), each place paying only
// what varies with the place (KD_SUB_X/Y). Pixel-identical to compose2d_split.hlsl on every frame
// (tools/tests/gpu2d_split_proof.c's builds); it only changes what a dot's places cost. The PC never
// builds a pass of it.
#define KD_GPU2D_SPLIT
#define KD_GPU2D_HOISTS
#include "compose2d.hlsl"
