// The present's fragment stage for the HD video in a movie's place (movie_hd_switch.c): NV12's
// luma and chroma planes, BT.709 limited range (the videos' own) to full-range RGB, and the
// video's fade (its level, 1 full to 0 black) -- the PC's SDL_COLORSPACE_BT709_LIMITED texture
// and darken() do the same on the window (gpu_present.c's draw_hd_movie).
#version 310 es

precision highp float;
precision highp int;

layout(binding = 0) uniform mediump sampler2D u_luma;
layout(binding = 1) uniform mediump sampler2D u_chroma;
layout(std140, binding = 0) uniform Movie {
    vec4 u_level; // x: the picture's level, 1 to 0
};

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main()
{
    float y = texture(u_luma, in_uv).r * 255.0;
    vec2 c = texture(u_chroma, in_uv).rg * 255.0;
    y = (y - 16.0) * (255.0 / 219.0);           // limited range to full
    float cb = (c.x - 128.0) * (255.0 / 224.0);
    float cr = (c.y - 128.0) * (255.0 / 224.0);
    vec3 rgb = vec3(y + 1.5748 * cr,
                    y - 0.1873 * cb - 0.4681 * cr,
                    y + 1.8556 * cb);
    out_color = vec4(clamp(rgb, 0.0, 255.0) * (u_level.x / 255.0), 1.0);
}
