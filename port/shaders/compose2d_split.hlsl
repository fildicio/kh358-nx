// compose2d.hlsl with gpu2d_split: the pixels pass composed one DS dot per thread (cs_main's place
// loop) and the elements' five walks merged into one pass per place (compose.h's kd_element_fold,
// KD_GPU2D_SPLIT). Pixel-identical to compose2d.hlsl on every frame (tools/gpu2d_split_proof.c);
// it only changes what the pixels pass pays per placed dot. The PC never builds a pass of it.
#define KD_GPU2D_SPLIT
#include "compose2d.hlsl"
