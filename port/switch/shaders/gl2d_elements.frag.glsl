// gl2d_elements.frag — the gl2d element program's fragment stage (the SwitchGL migration's
// Step 5): ONE element's own picture under the pixel, kd_element_texel's algebra (the
// Step 3 gate-verified model): the float box test (the whole DS pixel outside first, then
// the place inside it), the u/v mapping into the image's texels, the KES_PICTURE early-out,
// the direct form's RGBA, the indexed form's palette (KET_OPAQUE, KET_EXTENDED through the
// slot layer's extended palette). The fold that places the elements in the stack is the
// EMITTER's business (the draw order + the UNDER fold -- each record blends under the one above,
// as kd_element_layer's accumulation composes), the fragment only makes the element's own picture.
//
// The output is the stages' own contract: (C.rgb * a, a) premultiplied -- the direct form
// its own alpha as the coverage, the indexed form whole.
#version 460

layout(binding = 1, std430) readonly buffer desc_buf
{
    uint _m0[];
} desc_1; /* the description: the palette at word 899, the layers' kinds for the ext slot */

layout(binding = 2, std430) readonly buffer bgext_buf
{
    uint _m0[];
} bgext_1; /* the engine's extended layer palettes (the KET_EXTENDED form's colour) */

layout(binding = 3, std430) readonly buffer hd_buf
{
    uint _m0[];
} hd_1; /* the HD tiles and the elements' images */

layout(binding = 0, std140) uniform Elements
{
    uint _scale; /* N (the KES_FINE flag could carry a finer sampling; the first cut reads
                    the place in DS pixels as the emulator does) */
    uint _flags; /* the desc's KD_FLAGS word (the KES_PICTURE + KDF_SPLIT early-out) */
    uint _kind0; /* the four layers' KDL_KIND words, for the KET_EXTENDED form's own slot */
    uint _kind1;
    uint _kind2;
    uint _kind3;
} el_;

layout(location = 0) flat in uvec4 v_place; /* the slot word, x, y, w (DS pixels, float bits) */
layout(location = 1) flat in uvec4 v_image;  /* h (float bits), the image, iw, ih */
layout(location = 2) in vec2 ds;            /* the pixel's place, DS pixels (interpolated) */

layout(location = 0) out vec4 out_color;

#define KD_HD 0x80000000u
#define KD_HD_INDEX 0x40000000u

#define KD_HD_FIRST(id) (hd_1._m0[(id) * 4u])
#define KD_HD_WIDTH(id) (hd_1._m0[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (hd_1._m0[(id) * 4u + 2u])
#define KD_HD_INFO(id) (hd_1._m0[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (hd_1._m0[(i)])
#define KD_BGEXT16(a) ((bgext_1._m0[(a) >> 2] >> (((a) & 2u) * 8u)) & 0xffffu)
/* gl2d_kd's kd_hd asks for these (the shared kernel's own sub-pixel place): the element's uv is
   its own (the quad's), so they are never read -- the defines only let the include compile */
#define KD_SUB_X 0.5
#define KD_SUB_Y 0.5
#define KD_PIXEL (1.0 / 255.0)

#include "gl2d_kd.glsl"

/* A 16-bit word of the description's palette (the layers' half). */
uint pal16(uint index)
{
    return (desc_1._m0[(899u + (index >> 1))] >> ((index & 1u) * 16u)) & 0xffffu;
}

void main()
{
    const uint slot = v_place.x;                                /* GL2D_EV_SLOT */
    const uint image = v_image.y;                               /* GL2D_EV_IMAGE */
    const uint iw = v_image.z, ih = v_image.w;
    const float ex = uintBitsToFloat(v_place.y);
    const float ey = uintBitsToFloat(v_place.z);
    const float ew = uintBitsToFloat(v_place.w);
    const float eh = uintBitsToFloat(v_image.x);
    const int x = int(ds.x);
    const int row = int(ds.y);
    uint u, v, texel;

    if ((el_._flags & 0x40000u) != 0u && (slot & 0x40u) != 0u) {
        /* KDF_SPLIT + KES_PICTURE: a one-screen picture, placed by the picture pass --
            the emitter keeps these out of the stream; the guard stays as kd_element_texel's */
        discard;
    }
    if (float(x) + 1.0 <= ex || float(row) + 1.0 <= ey || float(x) >= ex + ew ||
        float(row) >= ey + eh || iw == 0u || ih == 0u) {
        discard; /* the whole DS pixel outside: the fold's target keeps what it held */
    }
    {
        const float fx = ds.x, fy = ds.y; /* the pixel's centre place, DS pixels */
        if (fx < ex || fy < ey || fx >= ex + ew || fy >= ey + eh) {
            discard;
        }
        u = uint((fx - ex) * float(iw) / ew);
        v = uint((fy - ey) * float(ih) / eh);
        u = u < iw ? u : iw - 1u;
        v = v < ih ? v : ih - 1u;
    }
    texel = nx_texel(hd_1._m0[image * 4u] + v * iw + u); /* KD_EL_TEXEL: the image's hold */
    if ((slot & 0x8u) != 0u) { /* KES_DIRECT: its own colour and alpha */
        if ((texel >> 24) < ((slot & 0x4u) != 0u ? 128u : 1u)) {
            discard; /* a sprite's slot takes no part of what is under it: shown from half its alpha */
        }
        if ((slot & 0x4u) != 0u) {
            /* the sprites' fold is all-or-nothing (kd_element_sprites: the topmost wins whole): the
               block's draw REPLACES, so the colour stays un-premultiplied; the record's own semi bit
               (KES_SEMI) rides A as 254, the one thing the colour cannot carry */
            out_color = vec4(vec3(float(texel & 255u), float((texel >> 8) & 255u),
                                  float((texel >> 16) & 255u)) / 255.0,
                             ((slot >> 4) & 1u) != 0u ? 254.0 / 255.0 : 1.0);
            return;
        }
        const float a = float(texel >> 24) / 255.0;
        out_color = vec4(vec3(float(texel & 255u), float((texel >> 8) & 255u),
                              float((texel >> 16) & 255u)) / 255.0 * a, a); /* the layer fold: premult over */
        return;
    }
    if ((texel & 0x100u) == 0u) { /* KET_OPAQUE: an indexed texel shows whole */
        discard;
    }
    if ((slot & 0x4u) != 0u) {
        /* the sprites' slot: kd_element_sprites' own answer -- the sprite palette at 256 + the index
           (the OBJ half of the palette RAM), never the extended palette (kd_element_sprites does not
           walk it). The old code read the BG palette (pal16(index)) and routed sprite-slot texels
           through kd_ext_color with a LAYER's kind, so a sprite-slot element (the portrait frame, the
           map panel) took a wrong -- often solid white -- colour. */
        const uint c = pal16(256u + (texel & 0xffu)) & 0x7fffu;
        out_color = vec4(vec3(float(c & 31u), float((c >> 5) & 31u),
                              float((c >> 10) & 31u)) / 31.0, 1.0);
        return;
    }
    if ((texel & 0x200u) != 0u) { /* KET_EXTENDED: the slot layer's extended palette */
        const uint layer = slot & 0x3u;
        const uint kind = layer == 0u ? el_._kind0 : (layer == 1u ? el_._kind1
                                     : (layer == 2u ? el_._kind2 : el_._kind3));
        const uint ext = (kind >> 13) & 7u;
        if (ext != 0u) {
            const uint c = kd_ext_color(ext - 1u, (texel >> 12) & 15u, texel & 0xffu);
            out_color = vec4(vec3(float(c & 31u), float((c >> 5) & 31u),
                                  float((c >> 10) & 31u)) / 31.0, 1.0);
            return;
        }
    }
    const uint c = pal16(texel & 0xffu) & 0x7fffu;
    out_color = vec4(vec3(float(c & 31u), float((c >> 5) & 31u),
                          float((c >> 10) & 31u)) / 31.0, 1.0);
}
