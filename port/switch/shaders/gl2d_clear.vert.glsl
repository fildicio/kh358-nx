// gl2d_clear.vert — the clear quad's vertex stage (see gl2d_clear.frag): six vertices, no buffers,
// the corners from gl_VertexID (gl2d_layer.vert's own pattern), the clip z at 1.0 so the same draw
// that clears the colour targets (blend One, Zero) also writes the depth clear (Always, writes on).
#version 460

void main()
{
    const uint v = uint(gl_VertexID);
    const float xs[6] = float[6](0.0, 0.0, 256.0, 256.0, 0.0, 256.0);
    const float ys[6] = float[6](0.0, 192.0, 0.0, 192.0, 192.0, 0.0);
    const float x = xs[v];
    const float y = ys[v];
    gl_Position = vec4(x / 128.0 - 1.0, 1.0 - y / 96.0, 1.0, 1.0);
}
