// hd_3d_ds_decode (the Switch's native3d_deko3d.c): the DS's own textures a picture's slim DS polygons draw
// (native3d_ds_slim.hlsl), each decoded once into a word a texel by g3d_texels.hlsli's texel() (RGB 5 bits each in
// bits 0-14, alpha 0-31 in bits 16-20), so a pixel reads one word instead of decoding its texel (two to six
// dependent reads of the texture and palette slots). One thread a texel.
//
// `jobs`: word 0 how many, word 1 the texels in all; from byte 16, four words a job: its TEXIMAGE_PARAM, its
// PLTT_BASE, its first texel's word in `texels` (the jobs in that order) and its width's log2. A job's texels row
// after row, s across, unwrapped (the pixel wraps its coordinates as texel() would).

ByteAddressBuffer vram : register(t0, space0);
ByteAddressBuffer jobs : register(t1, space0);
RWByteAddressBuffer texels : register(u2, space0);

#include "g3d_texels.hlsli"

[numthreads(64, 1, 1)]
void cs_main(uint3 id : SV_DispatchThreadID)
{
    const uint2 header = jobs.Load2(0u);
    if (id.x >= header.y) {
        return;
    }
    // the last job starting at or before this texel
    uint lo = 0u, hi = header.x - 1u;
    while (lo < hi) {
        const uint mid = (lo + hi + 1u) >> 1;
        if (jobs.Load(16u + mid * 16u + 8u) <= id.x) {
            lo = mid;
        } else {
            hi = mid - 1u;
        }
    }
    const uint4 job = jobs.Load4(16u + lo * 16u);
    const uint local = id.x - job.z;
    texels.Store(id.x * 4u, texel(job.x, job.y, (int)(local & ((1u << job.w) - 1u)), (int)(local >> job.w)));
}
