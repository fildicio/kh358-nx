// compose2d_split_hoists.hlsl with gpu2d_screen_rows: each place walks only the elements whose rows
// reach its output row (compose.h's KD_SCREEN_ROW masks) and captures the fold's plan once per dot
// (KD_HOIST_FOLD). Pixel-identical to compose2d_split.hlsl on every frame (tools/tests/
// gpu2d_split_proof.c's builds); it only changes what the elements' walk costs per place. The PC
// never builds a pass of it.
#define KD_GPU2D_SPLIT
#define KD_GPU2D_SCREEN_ROWS
#define KD_GPU2D_HOISTS
#include "compose2d.hlsl"
