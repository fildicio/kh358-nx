// pic_quads' brightness rule (onescreen_deko3d.c, settings.ini pic_quads): one cheap full-screen pass over
// the picture the quads just wrote, only when the frame has image shapes (DESIGN.md 4): the walk rules the
// composite AFTER the image stack mixes over it, so frames whose quads fold the rule per fragment
// (picquads.frag.glsl's config bit) skip this and a frame with images rules the composite here. The master
// is ko_rule's own choice per pixel (port/gfx/onescreen.h: KOB_UPPER/LOWER/HALVES/DEFAULT; KOB_OWN frames
// never quads -- the pass cannot know `from`), and when every master that can apply is the identity
// (mode 0) the host skips this dispatch too. uam divides integers inexactly: the /16u is a >> 4u, the same
// value on unsigned.
#version 460

layout(local_size_x = 8, local_size_y = 8) in;

layout(binding = 0, std140) uniform type_Params
{
    uint scale;
    uint width;
    uint height;
    uint has3d;
    uint disp3dcnt;
    uint swap_params;
    uint clear_color;
    uint clear_depth;
    uint fog_color;
    uint fog_offset;
    uint fine;
    uint shape_count;
    uvec4 edge_colors;
    uvec4 fog_table[2];
    uint frame;
    uint rule;
    uint masters;
    uint backdrop;
    uint a_upper;
    uint backdrop_w;
    uint backdrop_h;
    uint hide3d;
    float backdrop_scale;
    float backdrop_x;
    float backdrop_y;
    uint piece_count;
    uint is_animated;
    uint unused2; // the 2D's N (0: the picture's)
    uint cull;
    uint lists;
    uint scale3d;
    uint width3d;
    uint height3d;
    uint smooth3d;
    uint hud3d;
    uint list_tiles_x;
    uint over2d;
    uint shape_cache;
    uint piece_cache;
    uint key_cache;
    uint fast;
    uint unused7; // hd_2d_text: bit 1 the upper's text, bit 2 the lower's
    uint split_lean;
    uint split_full;
} Params;

layout(binding = 4, rgba8) uniform image2D out_picture;

// --- onescreen.h (port/gfx/onescreen.h's ko_bright, picquad.frag.glsl's copy) -----------------------------
uint ko_bright(uint c, uint master)
{
    uint mode = (master >> 14u) & 3u;
    uint factor = (master & 31u) > 16u ? 16u : (master & 31u);
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        uint v = (c >> (8u * n)) & 255u;
        if (mode == 1u)
        {
            v += ((255u - v) * factor) >> 4u;
        }
        else if (mode == 2u)
        {
            v -= (v * factor) >> 4u;
        }
        acc |= v << (8u * n);
    }
    return acc;
}

void main()
{
    ivec2 id = ivec2(gl_GlobalInvocationID.xy);
    if (id.x >= int(Params.width) || id.y >= int(Params.height))
    {
        return;
    }
    // ko_rule's master at the pixel (port/gfx/onescreen.h): KOB_UPPER 1, KOB_LOWER 2, KOB_HALVES 3 by the
    // pixel's half (px < half_x is at.x + 0.5 < width / 2), KOB_DEFAULT 0 the lower's while it fades to
    // black, else the upper's
    uint upper_master = Params.masters & 0xffffu, lower_master = Params.masters >> 16u;
    uint master = upper_master;
    if (Params.rule == 2u)
    {
        master = lower_master;
    }
    else if (Params.rule == 3u)
    {
        master = (float(id.x) + 0.5) * 2.0 < float(Params.width) ? upper_master : lower_master;
    }
    else if (Params.rule == 0u)
    {
        master = ((lower_master >> 14u) & 3u) == 2u ? lower_master : upper_master;
    }
    vec4 v = imageLoad(out_picture, id);
    uint c = uint(v.x * 255.0 + 0.5) | (uint(v.y * 255.0 + 0.5) << 8u) | (uint(v.z * 255.0 + 0.5) << 16u);
    c = ko_bright(c, master);
    // the alpha byte is fsr_mask's mark (REPORT-quadsfsr.md): the rule is colour-only, so the byte
    // passes through untouched -- the present's masked grow still reads the picture pass's marks
    imageStore(out_picture, id,
               vec4(float(c & 255u) / 255.0, float((c >> 8u) & 255u) / 255.0, float((c >> 16u) & 255u) / 255.0, v.a));
}
