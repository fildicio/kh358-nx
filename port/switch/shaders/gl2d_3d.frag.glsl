// gl2d_3d.frag — the gl2d 3D-share program's fragment stage (the SwitchGL migration's
// Step 5): the 3D layer's own quad in the split form's over-composition. kd_split composes
// the 3D as a colourless cover (its colour is the picture pass's own, added by the F
// factor) -- so the 3D's quad writes BLACK with its coverage to the K target, and WHITE
// with the same coverage to the W target (kd_split's own with/without: the compose run
// twice, the 3D black then white; the store pass's F is their difference, exactly
// kd_split's arithmetic). The coverage is the 3D's own alpha from the layer3d image
// (bits 24-28, 0-31 of 31), at the pixel's own 3D column (KD_HOFS3D's scroll over 512).
//
// Two outputs, two targets, the same blend the things' draws use (One/InvSrcAlpha, the
// premultiplied over): k += (0,0,0,a) and w += (a,a,a,a).
#version 460

layout(binding = 0, std430) readonly buffer layer3d_buf
{
    uint _m0[];
} layer3d_; /* the 3D's own image, 256 x 192 words (the port's compose source) */

layout(binding = 0, std140) uniform Threed
{
    uint _scale;  /* N */
    uint _hofs3d; /* the 3D layer's scroll, over 512 dots (KD_HOFS3D) */
} td_;

layout(location = 0) out vec4 out_k; /* the K target: the 3D as black, its coverage */
layout(location = 1) out vec4 out_w; /* the W target: the 3D as white, the same coverage */

void main()
{
    const uint n = td_._scale;
    const int x = int((gl_FragCoord.x - 0.5) / float(n));
    const int row = int((gl_FragCoord.y - 0.5) / float(n));
    const uint sx = (uint(x) + td_._hofs3d) & 511u;
    if (sx >= 256u) {
        discard; /* outside the 3D's columns: nothing of it shows here */
    }
    const uint p = layer3d_._m0[row * 256 + int(sx)];
    const float a = float((p >> 24) & 31u) / 31.0;
    if (a == 0.0) {
        discard;
    }
    out_k = vec4(0.0, 0.0, 0.0, a);
    out_w = vec4(a, a, a, a);
}
