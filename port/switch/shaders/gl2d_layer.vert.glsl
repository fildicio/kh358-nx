// gl2d_layer.vert — the gl2d layer programs' vertex stage (the SwitchGL migration's Step 5).
// THE CB1 FIX (2 Dec, the fault hunt's end): taking the corners from gl_VertexID compiled to
// the DRIVER's constbuf-1 system-values table (the .dksh carries cb1 off=512 sz=192), a path
// no shader ever successfully ran on the compose's queue -- every gl2d draw produced no
// fragments, faultlessly. The corners now come from a vertex buffer as an attribute, the
// pattern of every proven stage (present.vert, native3d.vert, quads2d.frag: all cb1 0,0).
// A DS column x and row y are x / 128 - 1 and 1 - y / 96 in clip space (row 0 at the top,
// as native3d_deko3d.c's to_clip and quads2d.vert's own words have it).
#version 460

layout(location = 0) in vec2 ds_pos; /* this vertex's DS pixel place, x right and y down */

void main()
{
    gl_Position = vec4(ds_pos.x / 128.0 - 1.0, 1.0 - ds_pos.y / 96.0, 0.0, 1.0);
}
