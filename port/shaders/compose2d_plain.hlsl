// compose2d.hlsl with the elements' walk AND the HD reads compiled out (KD_NO_ELEMENTS, compose2d.hlsl's
// COMPOSE2D_NO_HD): the smallest shader, hd_2d_split's pick for an engine whose frame has no element records
// and no HD map entry in its own areas -- plain DS 2D, sprites and the 3D only. Identical to the full shader
// on every such frame (compose2d_deko3d.c proves both before it chooses; an element's image is a replacement,
// which is why an element-free engine alone is not enough). The PC never builds a pass of it.
#define KD_NO_ELEMENTS
#define COMPOSE2D_NO_HD
#include "compose2d.hlsl"
