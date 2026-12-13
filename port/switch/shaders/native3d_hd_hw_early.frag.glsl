// hd_hw_tex: native3d_hd_early.frag.glsl (generated from port/shaders/native3d_hd_early.hlsl) with its texel read by the
// texture unit from the HD picture's own image (bindless handle in TEXCOORD2.x) instead of the walk through the
// replacements' buffer and the software RGBA8/BC1/BC3 decode. Everything else is the same code. Hand-written:
// keep it in step with native3d_hd.frag.glsl by hand (gen-switch-compute.py does not make it).
#version 460
#extension GL_ARB_bindless_texture : require
layout(early_fragment_tests) in;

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

layout(location = 0) in vec4 in_var_COLOR0;
layout(location = 1) in vec2 in_var_TEXCOORD0;
layout(location = 2) noperspective in float in_var_TEXCOORD1;
layout(location = 3) flat in uvec3 in_var_TEXCOORD2;
layout(location = 4) flat in vec4 in_var_TEXCOORD3;
layout(location = 5) flat in uint in_var_TEXCOORD4;
layout(location = 0) out vec4 out_var_SV_Target0;
layout(location = 1) out vec4 out_var_SV_Target1;
layout(location = 2) out vec4 out_var_SV_Target2;
layout(location = 3) out vec4 out_var_SV_Target3;
layout(location = 4) out vec4 out_var_SV_Target4;
layout(location = 5) out float out_var_SV_Target5;

void main()
{
    vec2 _108 = in_var_TEXCOORD0 * vec2(0.0625);
    vec2 _109 = dFdx(_108);
    float _110 = length(_109);
    vec2 _111 = dFdy(_108);
    float _112 = length(_111);
    uint _114 = in_var_TEXCOORD4 & 3u;
    uint _118 = (in_var_TEXCOORD4 >> 6u) & 1u;
    int _136;
    if ((in_var_TEXCOORD4 & 16384u) != 0u)
    {
        _136 = int((float((in_var_TEXCOORD4 >> 16u) & 31u) * clamp(in_var_COLOR0.w, 0.0, 1.0)) + 0.5);
    }
    else
    {
        _136 = int((in_var_TEXCOORD4 >> 16u) & 31u);
    }
    int _143;
    if (_136 != 0)
    {
        _143 = (_136 * 2) + 1;
    }
    else
    {
        _143 = 0;
    }
    if (_136 == 0)
    {
        discard;
    }
    uint _160;
    do
    {
        float _150 = floor(in_var_TEXCOORD1 * 8388608.0);
        if (_150 < (-8388096.0))
        {
            _160 = 0u;
            break;
        }
        if (_150 > 8389119.0)
        {
            _160 = 16777215u;
            break;
        }
        _160 = uint(int(_150) + 8388096);
        break;
    } while(false);
    float _166 = _108.x;
    float _199;
    do
    {
        if (((in_var_TEXCOORD4 >> 2u) & 1u) == 0u)
        {
            _199 = clamp(_166, 0.0, in_var_TEXCOORD3.x - 0.001000000047497451305389404296875);
            break;
        }
        if (((in_var_TEXCOORD4 >> 4u) & 1u) != 0u)
        {
            float _181 = 2.0 * in_var_TEXCOORD3.x;
            float _186 = _166 - ((floor(_166 / _181) * 2.0) * in_var_TEXCOORD3.x);
            float _192;
            if (_186 >= in_var_TEXCOORD3.x)
            {
                _192 = _181 - _186;
            }
            else
            {
                _192 = _186;
            }
            float _193 = in_var_TEXCOORD3.x - 0.001000000047497451305389404296875;
            _199 = isnan(_193) ? _192 : (isnan(_192) ? _193 : min(_192, _193));
            break;
        }
        _199 = _166 - (floor(_166 / in_var_TEXCOORD3.x) * in_var_TEXCOORD3.x);
        break;
    } while(false);
    float _200 = _108.y;
    float _233;
    do
    {
        if (((in_var_TEXCOORD4 >> 3u) & 1u) == 0u)
        {
            _233 = clamp(_200, 0.0, in_var_TEXCOORD3.y - 0.001000000047497451305389404296875);
            break;
        }
        if (((in_var_TEXCOORD4 >> 5u) & 1u) != 0u)
        {
            float _215 = 2.0 * in_var_TEXCOORD3.y;
            float _220 = _200 - ((floor(_200 / _215) * 2.0) * in_var_TEXCOORD3.y);
            float _226;
            if (_220 >= in_var_TEXCOORD3.y)
            {
                _226 = _215 - _220;
            }
            else
            {
                _226 = _220;
            }
            float _227 = in_var_TEXCOORD3.y - 0.001000000047497451305389404296875;
            _233 = isnan(_227) ? _226 : (isnan(_226) ? _227 : min(_226, _227));
            break;
        }
        _233 = _200 - (floor(_200 / in_var_TEXCOORD3.y) * in_var_TEXCOORD3.y);
        break;
    } while(false);
    float _238 = (isnan(_112) ? _110 : (isnan(_110) ? _112 : max(_110, _112))) * in_var_TEXCOORD3.z;
    bool _243;
    if (in_var_TEXCOORD3.w > 0.0)
    {
        _243 = _238 > 1.0;
    }
    else
    {
        _243 = false;
    }
    float _249;
    if (_243)
    {
        float _247 = log2(_238);
        _249 = isnan(in_var_TEXCOORD3.w) ? _247 : (isnan(_247) ? in_var_TEXCOORD3.w : min(_247, in_var_TEXCOORD3.w));
    }
    else
    {
        _249 = 0.0;
    }
    int _254 = int(roundEven(_249));
    // hd_hw_tex: the level the software walk stops at (each halving at least 1, never past 1x1: the image
    // has every level down to 1x1 when the entry has SMALLER, else one)
    uint _261 = max(in_var_TEXCOORD2.y >> uint(_254), 1u);
    uint _259 = max(in_var_TEXCOORD2.z >> uint(_254), 1u);
    int _306 = clamp(int(floor((_199 * float(_261)) / in_var_TEXCOORD3.x)), 0, int(_261) - 1);
    int _311 = clamp(int(floor((_233 * float(_259)) / in_var_TEXCOORD3.y)), 0, int(_259) - 1);
    // the texel by the texture unit (hardware BC decode, the GPU's tiled image): TEXCOORD2.x is the
    // image's handle (hd_deko3d.c's khdays_hd_nx_image), 0 the WHITE texel of a picture not on the GPU
    uint _707;
    if (in_var_TEXCOORD2.x == 0u)
    {
        _707 = 4294967295u;
    }
    else
    {
        vec4 _hw = texelFetch(sampler2D(uvec2(in_var_TEXCOORD2.x, 0u)), ivec2(_306, _311), _254);
        uvec4 _hb = uvec4(clamp(_hw, vec4(0.0), vec4(1.0)) * 255.0 + 0.5);
        _707 = _hb.x | (_hb.y << 8u) | (_hb.z << 16u) | (_hb.w << 24u);
    }
    bool _710 = Params.fine != 0u;
    uint _713 = 0u;
    uint _714 = 2u;
    uint _715 = _710 ? 0u : 2u;
    int _728 = int((_707 >> 24u) >> 3u);
    int _730 = _710 ? 255 : 63;
    float _735;
    if (_710)
    {
        precise float _20 = 255.0 / 63.0;
        _735 = _20;
    }
    else
    {
        _735 = 1.0;
    }
    precise float _21 = in_var_COLOR0.x * _735;
    precise float _22 = _21 + 0.5;
    precise float _23 = in_var_COLOR0.y * _735;
    precise float _24 = _23 + 0.5;
    precise float _25 = in_var_COLOR0.z * _735;
    precise float _26 = _25 + 0.5;
    ivec3 _748 = ivec4(int((_707 & 255u) >> _715), int(((_707 >> 8u) & 255u) >> _715), int(((_707 >> 16u) & 255u) >> _715), _728).xyz;
    ivec3 _749 = ivec3(clamp(int(_22), 0, _730), clamp(int(_24), 0, _730), clamp(int(_26), 0, _730));
    int _762;
    if (_728 != 0)
    {
        _762 = (_728 * 2) + 1;
    }
    else
    {
        _762 = 0;
    }
    int _767 = ((((_762 * _143) + _762) + _143) >> 6) >> 1;
    bool _768 = _767 == 31;
    vec3 _772 = vec3((((_748 * _749) + _748) + _749) >> (ivec3(_710 ? 8 : 6) & ivec3(31))) / vec3(float(_730));
    bool _773 = !_768;
    bool _780;
    if (_773)
    {
        _780 = (Params.disp3dcnt & 8u) == 0u;
    }
    else
    {
        _780 = true;
    }
    float _787;
    if (_780)
    {
        _787 = 1.0;
    }
    else
    {
        _787 = float(_767 + 1) * 0.03125;
    }
    bool _801;
    if ((Params.disp3dcnt & 4u) != 0u)
    {
        _801 = _767 <= int(Params.alpha_ref & 31u);
    }
    else
    {
        _801 = _767 == 0;
    }
    if (_801)
    {
        discard;
    }
    bool _811;
    if (!((_114 == 1u) ? _773 : false))
    {
        _811 = (_114 == 2u) ? _768 : false;
    }
    else
    {
        _811 = true;
    }
    if (_811)
    {
        discard;
    }
    bool _827;
    if (_773)
    {
        _827 = _118 == 0u;
    }
    else
    {
        _827 = true;
    }
    out_var_SV_Target0 = vec4(_772 * _787, _787);
    out_var_SV_Target1 = vec4(_772, 1.0);
    out_var_SV_Target2 = vec4(float(_118), 0.0, 0.0, float(_827));
    out_var_SV_Target3 = vec4(float((in_var_TEXCOORD4 >> 8u) & 63u) * 0.0039215688593685626983642578125, 0.0, 0.0, float(_768));
    out_var_SV_Target4 = vec4(_768 ? 0.0 : 1.0, float((in_var_TEXCOORD4 >> 7u) & 1u), 0.0, float(_767) * 0.0322580635547637939453125);
    out_var_SV_Target5 = float(_160);
}

