// Fix 4, the elements as the GPU's quads (compose2d_deko3d.c, settings.ini hd_2d_quads): the fragment stage.
// The element's texel at the output pixel as compose.h's kd_element_texel reads it (the nearest texel at the pixel's
// centre, DS pixels): a direct image's colour and alpha; an indexed one's palette colour shown whole -- the layers'
// palette after the description, or the slot layer's extended palette (kd_ext_color) -- with KET_OPAQUE (0x100) and
// KET_EXTENDED (0x200) as gfx/elements.h has them. A transparent texel draws nothing.
// The alpha goes out whole (the Cover uniform's word, 1.0 in both draws): the colour's draw blends it over K;
// the cover's makes the split form's alpha byte, 1 + F x 254 with the element covering s of the dot, by the
// source factor a constant 1/255 and the destination's 1 - s (compose2d_deko3d.c's submit says how, and why
// its fix-up ran first: byte 0 is a mark, not a number).
#version 460

layout(binding = 0, std430) readonly buffer desc
{
    uint _m0[];
} desc_1;

layout(binding = 1, std430) readonly buffer hd
{
    uint _m0[];
} hd_1;

/* hd_rgb16 (hd_deko3d.c's packing): an opaque picture's texels are two RGB565 halfwords per
 * word, its entry's first texel's slot carrying the format in bits 28-29 (0: the word itself).
 * The texel read becomes nx_texel(slot), which returns the decoded RGBA8 word -- or the word
 * itself for a plain slot (gl2d_kd.glsl's own). All shifts, no division. */
uint nx_texel(uint slot)
{
    uint fmt = slot >> 28;
    if (fmt == 0u) {
        return hd_1._m0[slot];
    }
    uint h = (hd_1._m0[(slot & 268435455u) >> 1] >> ((slot & 1u) << 4)) & 65535u;
    uint r = (h >> 11u) & 31u;
    uint g = (h >> 5u) & 63u;
    uint b = h & 31u;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 4278190080u;
}

layout(binding = 2, std430) readonly buffer bgext
{
    uint _m0[];
} bgext_1;

layout(binding = 0, std140) uniform Cover
{
    float value;
} cover;

layout(location = 0) flat in uint quad;
layout(location = 1) in vec2 ds; /* the pixel's place, DS pixels (interpolated from the quad's corners):
                                     the band draws (compose2d_deko3d.c, B2) render into images of their
                                     own N, so the place cannot come of the output pixel and a list head */

layout(location = 0) out vec4 out_color;

#define QUAD_AT 63488u
#define QUAD_HEAD 2u
#define QUAD_WORDS 9u
#define PAL_AT 899u /* KHDAYS_DESC_WORDS: the layers' palette follows the description, 256 colours of 16 bits */

float five(uint c) /* a BGR555 channel as 8 bits, kd_fine */
{
    return float((c << 3) | (c >> 2)) / 255.0;
}

void main()
{
    const uint b = QUAD_AT + QUAD_HEAD + quad * QUAD_WORDS;
    const float fx = ds.x;
    const float fy = ds.y;
    const uint iw = desc_1._m0[b + 6u] & 0xffffu;
    const uint ih = desc_1._m0[b + 6u] >> 16;
    int u = int((fx - uintBitsToFloat(desc_1._m0[b])) * uintBitsToFloat(desc_1._m0[b + 4u]));
    int v = int((fy - uintBitsToFloat(desc_1._m0[b + 1u])) * uintBitsToFloat(desc_1._m0[b + 5u]));
    u = u < int(iw) ? max(u, 0) : int(iw) - 1;
    v = v < int(ih) ? max(v, 0) : int(ih) - 1;
    const uint kind = desc_1._m0[b + 8u];
    const uint t = nx_texel(desc_1._m0[b + 7u] + uint(v) * iw + uint(u));
    if ((kind & 0x80u) != 0u) {
        /* B2's stage bisector (compose2d_deko3d.c marks the band records with the bit only when
           hd_2d_dump is on; the bit is free because the kind's own bits are the low four):
           a fragment of one of the band draws reached a marked record -- the vertex stage's
           Base load (base._rec, uam's suspected codegen bug) worked, the record's kind word
           came back right, and the draw rasterized here. The green half dark when the hd texel
           the record names came back with a low byte: the texel fetch read too. No canary
           anywhere the banded content should be: the fault is before the fragment stage -- the
           draw never ran, or the Base load never handed it this record. */
        out_color = vec4(1.0, (t & 0xffu) != 0u ? 0.25 : 0.0, 1.0, 1.0);
        return;
    }
    vec3 rgb;
    float a;
    if ((kind & 1u) != 0u) {
        if ((t >> 24) == 0u) {
            discard;
        }
        a = float(t >> 24) / 255.0;
        rgb = vec3(float(t & 255u), float((t >> 8) & 255u), float((t >> 16) & 255u)) / 255.0;
    } else {
        if ((t & 0x100u) == 0u) {
            discard;
        }
        uint c;
        const uint slot = (kind >> 1) & 7u;
        if (slot != 0u && (t & 0x200u) != 0u) {
            const uint at = ((slot - 1u) * 0x2000u + ((t >> 12) & 15u) * 512u + (t & 0xffu) * 2u) & 0x7ffeu;
            c = (bgext_1._m0[at >> 2] >> ((at & 2u) * 8u)) & 0xffffu;
        } else {
            c = (desc_1._m0[PAL_AT + (t & 0xffu) / 2u] >> ((t & 1u) * 16u)) & 0xffffu;
        }
        rgb = vec3(five(c & 31u), five((c >> 5) & 31u), five((c >> 10) & 31u));
        a = 1.0;
    }
    out_color = vec4(rgb, a * cover.value);
}
