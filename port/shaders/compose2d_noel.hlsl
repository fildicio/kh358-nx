// compose2d.hlsl with the elements' walk compiled out (compose.h's KD_NO_ELEMENTS): the smaller shader the
// Switch's hd_2d_split picks for an engine whose frame has no element records at all (desc2d's KD_ELEMENTS 0,
// so no bands and no quads either) -- with none, the walk's code is dead weight the big shader still pays in
// registers and scratch. Identical to the full shader on every such frame (compose2d_deko3d.c proves the count
// before it chooses). The PC never builds a pass of it.
#define KD_NO_ELEMENTS
#include "compose2d.hlsl"
