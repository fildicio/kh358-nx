// gl2d_clear — the raster backend's targets' clear (gl2d_switch.c's replay): ONE full-screen quad
// instead of deko3d's clear commands. The port never ran dkCmdBufClearColor on the compose's queue
// before this backend, and its shadow-ram and MME-macro machinery desynced the pusher there (the
// field's [b197:984] = 0x21, a constbuf-bind method shifted, and the startup hang) -- a plain quad
// with blend (One, Zero) and a depth pass of Always writes the same emptiness with none of it.
// The vertex stage (gl2d_clear.vert) puts the quad at z = 1.0, so the same draw also writes the
// depth clear.
#version 460

layout(location = 0) out vec4 out_color;

void main()
{
    out_color = vec4(0.0, 0.0, 0.0, 0.0); /* all-zero: an all-zero texel is "nothing drew here" */
}
