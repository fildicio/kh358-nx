// gl2d_layer.vert — the gl2d layer programs' vertex stage (the SwitchGL migration's Step 5):
// the whole screen as two triangles, six vertices, no buffers -- the corners from gl_VertexID
// (quads2d.vert's own pattern). The fragment finds its own place in DS pixels from
// gl_FragCoord and the uniform page's N, so the vertex carries nothing.
// A DS column x and row y are x / 128 - 1 and 1 - y / 96 in clip space (row 0 at the top,
// as native3d_deko3d.c's to_clip and quads2d.vert's own words have it).
#version 460

void main()
{
    const uint v = uint(gl_VertexID);
    const float xs[6] = float[6](0.0, 0.0, 256.0, 256.0, 0.0, 256.0);
    const float ys[6] = float[6](0.0, 192.0, 0.0, 192.0, 192.0, 0.0);
    const float x = xs[v];
    const float y = ys[v];
    gl_Position = vec4(x / 128.0 - 1.0, 1.0 - y / 96.0, 0.0, 1.0);
}
