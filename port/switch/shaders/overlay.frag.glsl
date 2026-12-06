// The overlay screens' fragment stage: the texture's pixel, or white for the untextured draws
// (the facade binds a 1x1 white image for those), times the modulated colour. The blend state
// (SDL's blend modes and composed customs) is bound per draw by the facade's dk::BlendState.
#version 310 es

precision highp float;
precision mediump int;

layout(binding = 0) uniform mediump sampler2D u_texture;

layout(location = 0) in vec2 in_uv;
layout(location = 1) in vec4 in_color;

layout(location = 0) out vec4 out_color;

void main()
{
    out_color = texture(u_texture, in_uv) * in_color;
}
