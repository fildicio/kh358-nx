// native3d_lean: native3d_pack.comp.glsl (port/shaders/native3d_pack.hlsl) for a picture that writes no fog, ID or depth
// target and whose rear plane is the clear colour: the same two images from two or three targets, not six. With outputs bit 4
// the depth raster3d.comp's HUD marks are tested against is read from the GPU's own depth buffer (at most one step of 2^24 off
// the depth target's), so the draws need not write it a second time as a colour. Hand-written: keep its arithmetic native3d_pack.hlsl's.
// No integer division by a variable here (uam gives it no dependency barrier).
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0, std140) uniform type_Params
{
    uint scale;
    uint width;
    uint height;
    uint disp3dcnt;
    uint swap_params;
    uint alpha_ref;
    uint clear_color;
    uint clear_depth;
    uint _smooth;
    int origin_x;
    uint fine;
    uint outputs;
    vec4 to_clip;
    uvec4 toon[4];
} Params;

layout(binding = 0, rgba8) uniform readonly image2D colour;
layout(binding = 1, rgba8) uniform readonly image2D first;
layout(binding = 4, rgba8) uniform readonly image2D flags;
layout(binding = 6, r32ui) uniform writeonly uimage2D out_color;
layout(binding = 7, r32ui) uniform writeonly uimage2D out_attr;
layout(binding = 0) uniform sampler2D depth_stencil;

int channel5(uint v)
{
    return int(Params.fine != 0u ? (v << 3u) | (v >> 2u) : (v != 0u ? v * 2u + 1u : 0u));
}

void main()
{
    if (gl_GlobalInvocationID.x >= Params.width || gl_GlobalInvocationID.y >= Params.height)
    {
        return;
    }
    ivec2 at = ivec2(gl_GlobalInvocationID.xy);
    vec4 fl = imageLoad(flags, at);
    int a = int(roundEven(fl.w * 31.0));
    ivec3 rgb;
    if (a == 0)
    {
        uint c = Params.clear_color;
        rgb = ivec3(channel5(c & 31u), channel5((c >> 5u) & 31u), channel5((c >> 10u) & 31u));
    }
    else
    {
        vec4 c = imageLoad(colour, at);
        vec3 f = (Params.outputs & 1u) != 0u ? imageLoad(first, at).xyz : vec3(0.0);
        float cmax = Params.fine != 0u ? 255.0 : 63.0;
        rgb = ivec3(clamp(floor((c.xyz + f * c.w) * cmax + vec3(0.13)), vec3(0.0), vec3(cmax)));
    }
    uint depth = 16777215u;
    if ((Params.outputs & 16u) != 0u)
    {
        depth = min(uint(texelFetch(depth_stencil, at, 0).x * 16777215.0 + 0.5), 16777215u);
    }
    imageStore(out_color, at,
               uvec4(uint(rgb.x) | (uint(rgb.y) << 8u) | (uint(rgb.z) << 16u) | (uint(a) << 24u) |
                     (uint(roundEven(fl.y)) << 29u) | (uint(roundEven(fl.x)) << 31u)));
    imageStore(out_attr, at, uvec4(depth | (((Params.clear_color >> 24u) & 63u) << 24u)));
}
