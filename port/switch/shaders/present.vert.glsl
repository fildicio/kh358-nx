// The present's vertex stage: a quad in clip space, its place in the screen's texture carried
// to the fragment stage. Both DS screens and the black backdrop use it.
#version 310 es

precision highp float;

layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_uv;

layout(location = 0) out vec2 out_uv;

void main()
{
    gl_Position = vec4(in_position, 0.0, 1.0);
    out_uv = in_uv;
}
