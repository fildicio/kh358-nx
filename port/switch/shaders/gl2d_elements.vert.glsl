// gl2d_elements.vert — the gl2d element program's vertex stage (the SwitchGL migration's Step 5):
// the frame's elements as a quad stream, a quad an element -- the records in the emitter's VAO
// (render2d.h's GL2D_EV_* contract: the place in OUTPUT pixels and the image's texel place as
// floats, then the slot word, the place in DS pixels as float bits, the image, its texel size),
// indexed over the shared corner pattern. The emitter draws each record into the fold atlas's own
// block (the viewport's y offset its slot's or priority's), the layers' slots in the stream's own
// order with the premultiplied over-fold's blend and the sprites' priorities in reverse with the
// replace-fold's -- the two realize kd_element_layer's and kd_element_sprites' own algebra.
#version 460

layout(location = 0) in vec4 corner;   /* pos.x, pos.y in output pixels, uv.x, uv.y in the image */
layout(location = 1) in uvec4 rec_place; /* the slot word, x, y, w (DS pixels, float bits) */
layout(location = 2) in uvec4 rec_image; /* h (float bits), the image, iw, ih */

layout(binding = 0, std140) uniform Elements
{
    uint _scale;
    uint _flags;
    uint _kind0;
    uint _kind1;
    uint _kind2;
    uint _kind3;
} el_;

layout(location = 0) flat out uvec4 v_place;
layout(location = 1) flat out uvec4 v_image;
layout(location = 2) out vec2 ds; /* the pixel's place, DS pixels (interpolated) */

void main()
{
    gl_Position = vec4(corner.x / (128.0 * float(el_._scale)) - 1.0,
                       1.0 - corner.y / (96.0 * float(el_._scale)), 0.0, 1.0);
    v_place = rec_place;
    v_image = rec_image;
    ds = corner.xy / float(el_._scale);
}
