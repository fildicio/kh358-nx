// The overlay screens' vertex stage (screens_deko3d.cpp's SDL facade): a quad in clip space -- the
// facade computes it on the CPU, letterboxed into whatever target is bound -- with its place in the
// texture and its modulated colour (the texture's and alpha mods baked in, or the draw colour for
// the untextured fills, or the geometry's own vertex colours) carried to the fragment stage.
#version 310 es

precision highp float;

layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;

layout(location = 0) out vec2 out_uv;
layout(location = 1) out vec4 out_color;

void main()
{
    gl_Position = vec4(in_position, 0.0, 1.0);
    out_uv = in_uv;
    out_color = in_color;
}
