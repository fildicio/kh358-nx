// gl2d_clear — the raster backend's targets' clear (gl2d_switch.c's replay): ONE full-screen quad
// instead of deko3d's clear commands. The port never ran dkCmdBufClearColor on the compose's queue
// before this backend, and its shadow-ram and MME-macro machinery desynced the pusher there (the
// field's [b197:984] = 0x21, a constbuf-bind method shifted, and the startup hang) -- a plain quad
// with blend (One, Zero) and a depth pass of Always writes the same emptiness with none of it.
// The vertex stage puts the quad at z = 1.0, so the same draw also writes the depth clear.
// THE CB1 FIX (2 Dec): the corners come from a vertex buffer as an attribute (gl2d_layer.vert's
// own words -- gl_VertexID compiled to the driver's constbuf-1, a path dead on this queue).
// THE CANARY RETIRED (3 Dec): the magenta did its work -- it proved the CB1 fix (the targets
// went magenta: the pipeline lives) and carried the codegen hunt. Back to the true clear: all
// seven targets to zero -- an all-zero texel is "nothing drew here", which the stack composes
// as no content (the magenta showed anywhere a layer did not draw: an OFF layer's target kept
// the canary and the stack composed it as content -- the magenta box around the dialogue).
#version 460

layout(location = 0) out vec4 out0;
layout(location = 1) out vec4 out1;
layout(location = 2) out vec4 out2;
layout(location = 3) out vec4 out3;
layout(location = 4) out vec4 out4;
layout(location = 5) out vec4 out5;
layout(location = 6) out vec4 out6;

void main()
{
    const vec4 zero = vec4(0.0, 0.0, 0.0, 0.0);
    out0 = zero;
    out1 = zero;
    out2 = zero;
    out3 = zero;
    out4 = zero;
    out5 = zero;
    out6 = zero;
}
