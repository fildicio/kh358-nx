// compose2d_split_empty.hlsl with hd_hw_tex2d: the HD pictures the 2D reads as real deko3d images
// (compose2d_hwtex.c: each picture uploaded tiled from hd_deko3d.c's block by
// dkCmdBufCopyBufferToImage, its precomputed smaller copies as its mip chain), sampled through a
// bindless handle -- kd_hd_colour's whole walk (the level walk, the 4-16 dependent texel reads,
// the weight sums) becomes one textureLod at the level the walk would pick, a bilinear tap at it.
// The exact reads (kd_hd_index, kd_hd_bitmap, the elements' fold) keep the SSBO path as before:
// the same words, byte for byte. A picture with no image answers the miss and kd_hd_colour's own
// walk runs, so no tile ever reads garbage. nx_hd_sample's body below never runs as written: its
// loads name the parameters' SSA values after dxc's inlining, and gen-switch-compute.py's hw patch
// rewrites the whole cluster in place into the sample (uam never sees this text). Switch only --
// the PC never sets KD_HD_HW. Needs gpu2d_split = on and gpu2d_empty = on (the summaries this
// variant also reads); hd_hw_tex2d = off picks compose2d_split_empty exactly as today.
#define KD_GPU2D_SPLIT
#define KD_EMPTY_MAP
#define KD_HD_HW

// compose2d_hwtex.c's table: one word a replacement id -- its texture handle
// (dkMakeTextureHandle(slot, sampler)), 0: no image. Binding 8, past compose2d.hlsl's seven.
ByteAddressBuffer hw : register(t8, space0);

// nx_hd_sample's miss: kd_hd_colour falls back to its own SSBO walk.
#define KHDAYS_HD_MISS 0x7ffffffeu

uint nx_hd_sample(uint id, uint tile, float u, float v, float ru, float rv)
{
    /* The marker: six loads of the handle table, each naming one parameter (the GLSL patch decodes
     * them and rewrites the cluster into the sample). The constant offsets (+4u..+20u, one a load)
     * keep the six apart when two parameters share a value (kd_hd passes ru == rv), so nothing
     * folds or merges; the addresses are never dereferenced as written. */
    const uint s = hw.Load(id * 4u);
    const uint a = hw.Load(id * 4u + (uint)(u * 65536.0f) * 16u + 4u);
    const uint b = hw.Load(id * 4u + (uint)(v * 65536.0f) * 16u + 8u);
    const uint c = hw.Load(id * 4u + (uint)(ru * 65536.0f) * 16u + 12u);
    const uint d = hw.Load(id * 4u + (uint)(rv * 65536.0f) * 16u + 16u);
    const uint e = hw.Load(id * 4u + tile * 16u + 20u);
    return (s & a & b & c & d & e) | KHDAYS_HD_MISS;
}

#include "compose2d.hlsl"
