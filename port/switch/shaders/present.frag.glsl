// The present's fragment stage: the screen's pixel, opaque. The screens come as BGRA8 with the
// alpha byte zero (the port's 0x00RRGGBB), so the alpha is made one here.
#version 310 es

precision highp float;
precision highp int;

layout(binding = 0) uniform mediump sampler2D u_screen;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main()
{
    vec4 pixel = texture(u_screen, in_uv);
    out_color = vec4(pixel.rgb, 1.0);
}
