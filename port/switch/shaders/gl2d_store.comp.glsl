// gl2d_store.comp — the gl2d store pass (the SwitchGL migration's Step 5): the split
// form's own store, kd_split's whole per-pixel semantics over the raster's two targets.
//
// The raster accumulates the frame's things into two RGBA8 targets (the plan's own
// "two-target draw"): K -- every thing's (colour x coverage) with the premultiplied-over
// blend, the 3D's quad black -- and W -- the same draws with the 3D's quad white
// (kd_split's own with/without: the compose run twice, the 3D black then white). This
// pass makes the DS's split store of them:
//
//   the coverage a = K's alpha (the things' union, the 3D's included); the 2D's own part
//   beyond the 3D a_2d = (a - c3)/(1 - c3) with c3 the 3D's own share (layer3d's alpha);
//   where a_2d == 0 and the 3D is translucent over the backdrop (the blendw's backdrop
//   second-target bit), kd_split's own early return: the backdrop darkened by eva = a3/2,
//   the alpha 1 + eva x 254 rounded -- the exact words kd_split returns;
//   else the general tail: the K unmuliplied (the DS's K is the composed colour, not the
//   premultiplied accumulation), F = W's unmuliplied green minus K's (kd_split's own
//   arithmetic), the alpha 1 + round(F x 254 / 255); where nothing shows (a == 0),
//   kd_split's 0 -- black, alpha 0, not shown over the 3D.
//
// The uniform page: N, the desc's KD_BACKDROP word (the early return's kb), the desc's
// KD_BLEND word (the backdrop second-target bit, bit 13), and the hofs3d (the 3D's own
// alpha at the pixel's column). The inputs: the K and W images (bound as the compute's
// targets, the quads2d_fix.comp pattern -- an rgba8 image read and written whole), the
// layer3d buffer, and N.
#version 460

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0, rgba8) readonly uniform image2D k_image; /* the accumulated stack */
layout(binding = 1, rgba8) readonly uniform image2D w_image; /* the same, the 3D white */
layout(binding = 2, std430) readonly buffer layer3d_buf
{
    uint _m0[];
} layer3d_; /* the 3D's own image, 256 x 192 words */

layout(binding = 0, std140) uniform Store
{
    uint _scale;     /* N */
    uint _backdrop;  /* the desc's KD_BACKDROP word, BGR555 */
    uint _blend;     /* the desc's KD_BLEND word (bit 13: the backdrop a second target) */
    uint _hofs3d;    /* the 3D's scroll, over 512 dots */
} st_;

layout(binding = 3, rgba8) writeonly uniform image2D out_image; /* the split store's out */

/* A BGR555 channel as 8 bits (kd_fine's own: c x 8 + c >> 2). */
float ch8(uint c)
{
    return float((c << 3) | (c >> 2)) / 255.0;
}

/* A BGR555 colour as the 24-bit rgb888 word (compose.h's kd_fine, line for line): the split
   store's own backdrop read. */
uint kd_fine(uint bgr555)
{
    uint acc = 0u;
    uint n;
    for (n = 0u; n < 3u; ++n) {
        const uint c = (bgr555 >> (5u * n)) & 31u;
        acc |= ((c << 3) | (c >> 2)) << (8u * n);
    }
    return acc;
}

void main()
{
    const uint n = st_._scale;
    const ivec2 out_px = ivec2(gl_GlobalInvocationID.xy);
    if (out_px.x >= int(256u * n) || out_px.y >= int(192u * n)) {
        return;
    }
    const vec4 k = imageLoad(k_image, out_px);
    const vec4 w = imageLoad(w_image, out_px);
    const int x = int(float(out_px.x) / float(n));
    const int row = int(float(out_px.y) / float(n));
    const uint sx = (uint(x) + st_._hofs3d) & 511u;
    const uint p = sx < 256u ? layer3d_._m0[row * 256 + int(sx)] : 0u;
    const float a3 = float((p >> 24) & 31u) / 31.0; /* the 3D's own share at the pixel */
    const float a = k.a;                            /* the things' union, the 3D included */
    const float c3 = a3;

    if (a <= 0.0) {
        imageStore(out_image, out_px, vec4(0.0, 0.0, 0.0, 0.0)); /* kd_split's 0: not shown */
        return;
    }
    /* the 2D's own coverage beyond the 3D: a = 1 - (1 - c3)(1 - a_2d) */
    const float a_2d = c3 < 1.0 ? (a - c3) / (1.0 - c3) : 0.0;
    /* kd_split's early return: the 3D translucent over the backdrop, the backdrop a named
     * second target -- the backdrop's own colour darkened by eva, alpha 1 + eva x 254.
     * kd_split's own arithmetic: each kd_fine channel of the backdrop word, the channel
     * less its eva share in integer math (c x (16 - eva) / 16), the alpha rounded. */
    if (a_2d <= 0.0 && c3 > 0.0 && c3 < 1.0 && ((st_._blend >> 13) & 1u) != 0u) {
        const uint eva = ((p >> 24) & 31u) / 2u;
        const uint bd = kd_fine(st_._backdrop & 0x7fffu); /* the backdrop as 8 bits, RGB */
        const uint share = 16u - eva;
        imageStore(out_image, out_px,
                   vec4(float(((bd >> 0) & 255u) * share / 16u) / 255.0,
                        float(((bd >> 8) & 255u) * share / 16u) / 255.0,
                        float(((bd >> 16) & 255u) * share / 16u) / 255.0,
                        float(1u + (eva * 254u + 127u) / 255u) / 255.0));
        return;
    }
    /* the general tail: the K unmuliplied (the DS's composed colour), F = the W's green
     * less the K's (kd_split's own arithmetic on the composed greens), the alpha
     * 1 + round(F x 254 / 255). The W target's coverage is the K's own: every draw but
     * the 3D's writes the same alpha to both, and the 3D's too. */
    {
        const vec3 K = k.rgb / a; /* the unmultiplied colour */
        const float wg = w.g / a;  /* the white's surviving green, unmuliplied the same */
        const float kg = K.g;
        const float f = wg > kg ? (wg - kg) * 255.0 : 0.0;
        imageStore(out_image, out_px, vec4(K, float(1u + (uint(f) * 254u + 127u) / 255u) / 255.0));
    }
}
