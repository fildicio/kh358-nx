// Fix 4, the elements as the GPU's quads (compose2d_deko3d.c, settings.ini hd_2d_quads): what runs before the quads.
// Where a quad's texel shows over a pixel the 2D shows nothing over (the split form's whole word 0: only the 3D there,
// PRE_NOTHING), the pixel is written as shown with the 3D whole: colour 0, alpha 255. The quads' blending then makes
// the pixel the composition itself makes (compose.h kd_split, kd_mix_split: the element over K + F x 3D), where 0
// cannot be blended: it is a mark, not a number. Pixels no quad's texel shows over are left as they are.
// A thread an 8 x 8 block of the output. The quads' list is the one quads2d.vert.glsl reads (QUAD_AT).
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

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

layout(binding = 2, rgba8) uniform image2D out_screen;

#define QUAD_AT 63488u
#define QUAD_HEAD 2u
#define QUAD_WORDS 9u

float at(uint i)
{
    return uintBitsToFloat(desc_1._m0[i]);
}

/* The quad's texel at the pixel whose centre is (fx, fy), DS pixels: compose.h's kd_element_texel's nearest texel */
uint texel_of(uint b, float fx, float fy)
{
    const uint iw = desc_1._m0[b + 6u] & 0xffffu;
    const uint ih = desc_1._m0[b + 6u] >> 16;
    int u = int((fx - at(b)) * at(b + 4u));
    int v = int((fy - at(b + 1u)) * at(b + 5u));
    u = u < int(iw) ? max(u, 0) : int(iw) - 1;
    v = v < int(ih) ? max(v, 0) : int(ih) - 1;
    return nx_texel(desc_1._m0[b + 7u] + uint(v) * iw + uint(u));
}

/* whether the texel shows at all (a direct one by its alpha, an indexed one by KET_OPAQUE) */
bool shows(uint b, uint t)
{
    return ((desc_1._m0[b + 8u] & 1u) != 0u) ? ((t >> 24) != 0u) : ((t & 0x100u) != 0u);
}

void main()
{
    const ivec2 first = ivec2(gl_GlobalInvocationID.xy) * 8;
    const float n = at(QUAD_AT + 1u);
    const uint count = desc_1._m0[QUAD_AT];
    bool reached = false;
    /* the block's room in output pixels against each quad's (the same products the quads' vertices give the rasteriser) */
    for (uint k = 0u; k < count && !reached; ++k) {
        const uint b = QUAD_AT + QUAD_HEAD + k * QUAD_WORDS;
        reached = float(first.x + 8) > at(b) * n && float(first.x) < at(b + 2u) * n &&
                  float(first.y + 8) > at(b + 1u) * n && float(first.y) < at(b + 3u) * n;
    }
    if (!reached) {
        return;
    }
    for (int dy = 0; dy < 8; ++dy) {
        for (int dx = 0; dx < 8; ++dx) {
            const ivec2 p = first + ivec2(dx, dy);
            const float px = float(p.x) + 0.5;
            const float py = float(p.y) + 0.5;
            const float fx = px / n;
            const float fy = py / n;
            for (uint k = 0u; k < count; ++k) {
                const uint b = QUAD_AT + QUAD_HEAD + k * QUAD_WORDS;
                /* the pixel's centre in the quad (the rasteriser's rule: in from the left and top edges, out at the
                 * right and bottom ones), and its texel showing: as the quads' own draws cover it */
                if (px < at(b) * n || py < at(b + 1u) * n || px >= at(b + 2u) * n || py >= at(b + 3u) * n ||
                    !shows(b, texel_of(b, fx, fy))) {
                    continue;
                }
                if (imageLoad(out_screen, p) == vec4(0.0)) {
                    imageStore(out_screen, p, vec4(0.0, 0.0, 0.0, 1.0));
                }
                break;
            }
        }
    }
}
