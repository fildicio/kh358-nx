// hd_hw_tex: native3d_hd.vert.glsl (generated from port/shaders/native3d_hd.hlsl) with TEXCOORD2.x a polygon's
// replacement image handle (binding 5, hd_deko3d.c's khdays_hd_nx_image_handles: 0 the WHITE texel) instead of
// its first texel's word, for native3d_hd_hw(_early).frag. Hand-written: keep it in step with native3d_hd.vert.glsl.
#version 460

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} polys;

layout(binding = 1, std430) readonly buffer verts
{
    uint _m0[];
} verts_1;

layout(binding = 3, std430) readonly buffer hd
{
    uint _m0[];
} hd_1;

layout(binding = 4, std430) readonly buffer ds_slots
{
    uint _m0[];
} ds_slots_1;

layout(binding = 5, std430) readonly buffer handles
{
    uint _m0[];
} handles_1;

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

layout(location = 0) in uvec2 in_var_TEXCOORD0;
layout(location = 0) out vec4 out_var_COLOR0;
layout(location = 1) out vec2 out_var_TEXCOORD0;
layout(location = 2) noperspective out float out_var_TEXCOORD1;
layout(location = 3) flat out uvec3 out_var_TEXCOORD2;
layout(location = 4) flat out vec4 out_var_TEXCOORD3;
layout(location = 5) flat out uint out_var_TEXCOORD4;

void main()
{
    uint _77 = in_var_TEXCOORD0.x * 40u;
    uint _78 = _77 >> 2u;
    vec4 _91 = uintBitsToFloat(uvec4(verts_1._m0[_78], verts_1._m0[_78 + 1u], verts_1._m0[_78 + 2u], verts_1._m0[_78 + 3u]));
    uint _93 = (_77 + 16u) >> 2u;
    vec4 _106 = uintBitsToFloat(uvec4(verts_1._m0[_93], verts_1._m0[_93 + 1u], verts_1._m0[_93 + 2u], verts_1._m0[_93 + 3u]));
    float _109 = _91.z;
    float _110 = _91.w;
    uint _116 = (_77 + 32u) >> 2u;
    uint _125 = in_var_TEXCOORD0.y & 1073741823u;
    uint _126 = _125 * 44u;
    uint _127 = _126 >> 2u;
    uint _130 = _127 + 1u;
    uint _137 = (_126 + 32u) >> 2u;
    uint _140 = _137 + 1u;
    int _143 = int(polys._m0[_140]);
    bool _153;
    if (((polys._m0[_130] >> 26u) & 7u) != 0u)
    {
        _153 = (Params.disp3dcnt & 1u) != 0u;
    }
    else
    {
        _153 = false;
    }
    uint _163;
    if ((_143 < 0) ? _153 : false)
    {
        _163 = ds_slots_1._m0[(_125 * 4u) >> 2u];
    }
    else
    {
        _163 = 4294967295u;
    }
    bool _164 = _143 >= 0;
    uvec4 _190;
    if (_164)
    {
        uint _169 = (polys._m0[_140] * 16u) >> 2u;
        _190 = uvec4(handles_1._m0[polys._m0[_140]], hd_1._m0[_169 + 1u], hd_1._m0[_169 + 2u], hd_1._m0[_169 + 3u]);
    }
    else
    {
        uvec4 _189;
        if (_163 != 4294967295u)
        {
            _189 = uvec4(_163, polys._m0[_130], 2u, 0u);
        }
        else
        {
            _189 = uvec4(polys._m0[_130], polys._m0[_127 + 2u], uint(_153), 0u);
        }
        _190 = _189;
    }
    float _194 = float(8u << ((polys._m0[_130] >> 20u) & 7u));
    float _198 = float(8u << ((polys._m0[_130] >> 23u) & 7u));
    vec4 _245;
    if (_164)
    {
        float _226 = float(_190.y) / _194;
        float _229 = float(_190.z) / _198;
        int _241;
        do
        {
            if ((_190.w & 8u) == 0u)
            {
                _241 = 0;
                break;
            }
            _241 = int(uint(findMSB(max(_190.y, _190.z))));
            break;
        } while(false);
        _245 = vec4(_194, _198, isnan(_229) ? _226 : (isnan(_226) ? _229 : max(_226, _229)), float(_241));
    }
    else
    {
        _245 = vec4(_194, _198, 1.0, 0.0);
    }
    gl_Position = vec4(((_91.x * Params.to_clip.x) + Params.to_clip.y) * _110, ((_91.y * Params.to_clip.z) + Params.to_clip.w) * _110, ((_110 > 0.0 && _109 >= -1.0001) ? clamp((_109 * 0.5) + 0.499969482421875, 0.0, 1.0) : (_110 > 0.0 ? min((_109 * 0.5) + 0.499969482421875, 1.0) : ((_109 * 0.5) + 0.499969482421875))) * _110, _110);
    out_var_COLOR0 = vec4(_106.xyz, uintBitsToFloat(verts_1._m0[_116 + 1u]));
    out_var_TEXCOORD0 = vec2(_106.w, uintBitsToFloat(verts_1._m0[_116]));
    out_var_TEXCOORD1 = _110 > 0.0 ? _109 : -1.0;
    out_var_TEXCOORD2 = _190.xyz;
    out_var_TEXCOORD3 = _245;
    out_var_TEXCOORD4 = ((((((in_var_TEXCOORD0.y >> 30u) | (((polys._m0[_130] >> 16u) & 15u) << 2u)) | (((polys._m0[_127] >> 15u) & 1u) << 6u)) | (((polys._m0[_137] >> 3u) & 1u) << 7u)) | (((polys._m0[_127] >> 24u) & 63u) << 8u)) | ((polys._m0[_137] & 4u) << 12u)) | (((polys._m0[_127] >> 16u) & 31u) << 16u);
}

