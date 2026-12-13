// compose2d_split.hlsl with gpu2d_empty: an HD tile or element image read only where it is clear (hd_deko3d.c's
// summaries, host/switch/hd_empty.h) gives its 0 without marking the dot, so the dots pass can call it PRE_SAME
// and the pixels pass composes it once, not at each place. Pixel-identical to compose2d_split.hlsl
// (tools/tests/gpu2d_empty_proof.sh). Switch only: the summaries live in hd_deko3d.c's buffer.
#define KD_GPU2D_SPLIT
#define KD_EMPTY_MAP
#include "compose2d.hlsl"
