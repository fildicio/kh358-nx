// gl2d_clear.vert — the clear quad's vertex stage (see gl2d_clear.frag): the clip z at 1.0 so the
// same draw that clears the colour targets (blend One, Zero) also writes the depth clear (Always,
// writes on). THE CB1 FIX (2 Dec): the corners from a vertex buffer as an attribute, not
// gl_VertexID (which compiled to the driver's constbuf-1 system-values table -- dead on the
// compose's queue; gl2d_layer.vert's header has the whole story).
#version 460

layout(location = 0) in vec2 ds_pos; /* this vertex's DS pixel place, x right and y down */

void main()
{
    gl_Position = vec4(ds_pos.x / 128.0 - 1.0, 1.0 - ds_pos.y / 96.0, 1.0, 1.0);
}
