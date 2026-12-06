// hd_3d_ds_decode (the Switch's native3d_deko3d.c): the DS's own textures the slim DS polygons draw
// (native3d_ds_slim.hlsl), each decoded once into a word a texel by g3d_texels.hlsli's texel(), so a pixel reads one
// word instead of decoding its texel (two to six dependent reads of the texture and palette slots). A word: R, G, B
// at the pass's precision (g3d_vram.hlsli channel5's) in bytes 0-2, the 5-bit alpha in byte 3, so native3d_ds_lean
// reads it as RGBA8 unorm. One thread a texel.
//
// `jobs`: word 0 how many, word 1 the texels in all, word 2 the pass's `fine` (8 bits a channel); from byte 16, four
// words a job: its TEXIMAGE_PARAM, its
// PLTT_BASE, its first texel's word in `texels` (kept there for the pictures after: hd_3d_ds_cache) and its first
// thread << 4 | its width's log2 (the threads job after job, in that order). A job's texels row after row, s across,
// unwrapped (the pixel wraps its coordinates as texel() would).

ByteAddressBuffer vram : register(t0, space0);
ByteAddressBuffer jobs : register(t1, space0);
RWByteAddressBuffer texels : register(u2, space0);

#include "g3d_texels.hlsli"

uint channel(uint c, uint fine)
{
    return fine != 0u ? (c << 3) | (c >> 2) : c != 0u ? c * 2u + 1u : 0u;
}

[numthreads(64, 1, 1)]
void cs_main(uint3 id : SV_DispatchThreadID)
{
    const uint3 header = jobs.Load3(0u);
    if (id.x >= header.y) {
        return;
    }
    // the last job starting at or before this texel
    uint lo = 0u, hi = header.x - 1u;
    while (lo < hi) {
        const uint mid = (lo + hi + 1u) >> 1;
        if ((jobs.Load(16u + mid * 16u + 12u) >> 4) <= id.x) {
            lo = mid;
        } else {
            hi = mid - 1u;
        }
    }
    const uint4 job = jobs.Load4(16u + lo * 16u);
    const uint local = id.x - (job.w >> 4), log2w = job.w & 15u;
    const uint tx = texel(job.x, job.y, (int)(local & ((1u << log2w) - 1u)), (int)(local >> log2w));
    texels.Store((job.z + local) * 4u, channel(tx & 31u, header.z) | channel((tx >> 5) & 31u, header.z) << 8 |
                                channel((tx >> 10) & 31u, header.z) << 16 | ((tx >> 16) & 31u) << 24);
}
