// gl2d_sprites.vert — the gl2d sprite program's vertex stage, in Gate 4b's model (the SwitchGL
// migration's sprite draw): the frame's shown sprites as one indexed quad stream, a quad a sprite
// in OAM order, the records the emitter's VAO carries (render2d.h's GL2D_SV_* contract) -- the
// depth a sprite's quad is drawn at is gl2d_sprite_depth (eval_sprite.h's own):
// (prio x 128 + OAM place) / 512, the lowest first, so the D24 LESS test IS the DS's selection
// (the lowest priority value on top, ties to the first in OAM order). The clear texels and the
// mode-2 window sprites are discarded by the fragment; the window sprites are drawn again by the
// window pass (uniform word GL2D_SU_PASS 1) into their own target, no depth.
//
// A DS column x and row y are x / 128 - 1 and 1 - y / 96 in clip space (row 0 at the top), the
// corner's own place in OUTPUT pixels (the record's GL2D_SV_POS, already scaled by N).
#version 460

layout(location = 0) in vec4 corner;   /* pos.x, pos.y in output pixels, uv.x, uv.y in the source */
layout(location = 1) in uvec4 rec_box;  /* the record: x (signed), y, bw, bh */
layout(location = 2) in uvec4 rec_wh;  /* w, h, the size flags, the tile word */
layout(location = 3) in uvec3 rec_m;   /* papb, pcpd, the OAM index */

layout(binding = 0, std140) uniform Sprites
{
    uint _obj;   /* the desc's KD_OBJ word */
    uint _mask;  /* the engine's sprite-memory mask */
    uint _hdoff; /* the HD map words' offset into the obj buffer, in words */
    uint _scale; /* N */
    uint _pass;  /* 0 the colour draw (D24 LESS, writes on), 1 the window draw (no depth) */
} spr_;

layout(location = 0) flat out uvec4 v_box; /* x, y, bw, bh */
layout(location = 1) flat out uvec4 v_wh;  /* w, h, the size flags, the tile word */
layout(location = 2) flat out uvec3 v_m;   /* papb, pcpd, the OAM index */
layout(location = 3) out vec2 v_pos;       /* the fragment's own place, output pixels (interpolated) */

void main()
{
    const uint prio = (rec_wh.z >> 23u) & 3u; /* KDS_PRIO_SHIFT */
    const float depth = float(prio * 128u + rec_m.z) / 512.0;
    gl_Position = vec4(corner.x / (128.0 * float(spr_._scale)) - 1.0,
                       1.0 - corner.y / (96.0 * float(spr_._scale)), depth, 1.0);
    v_box = rec_box;
    v_wh = rec_wh;
    v_m = rec_m;
    v_pos = corner.xy;
}
