/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* render2d — the native 2D backend's frame logic (docs/SWITCHGL_MIGRATION.md, Step 1).
 *
 * The DS's 2D as gl2d draws, built from the same inputs the per-pixel emulator composes
 * from (the frame description and the memory areas). Step 1 covers the BG TEXT layers: each
 * is ONE full-screen textured quad -- the tilemap, the tileset, the palette and the HD
 * replacement data bound as raw textures (GL2D_RAW8), the map-entry -> tile -> texel ->
 * palette lookup done in the fragment shader, the scroll registers as the quad's own
 * geometry (uv in DS pixels), everything else (flips, the extended palettes, the cells left
 * out, the mosaic) as the program's uniform page.
 *
 * The uniform page and the texture units below are the text program's CONTRACT -- the
 * fragment shader (on deko3d, a .dksh built from GLSL) and the offline model of it
 * (eval_text.c, what the offline gates replay) both read exactly this, so a gate diff
 * convicts the renderer's encoding as much as its algebra:
 *
 *   uniform page (u32 words, one 0x100 page, DK_UNIFORM_BUF_ALIGNMENT -- the 29 Nov lesson):
 *     [0] hofs           the scroll, over 512 dots (as the desc's KDL_HOFS)
 *     [1] vofs
 *     [2] width          the map's own size in DS pixels (256/512)
 *     [3] height
 *     [4] flags          bit 0: 256 colours; bits 8-10: the extended palette slot
 *                        (0 the standard one); bit 16-20: the mosaic's width;
 *                        bits 24-28: its height; bit 31: the mosaic on
 *     [5] bg_mask        the engine's memory mask (kd_bg_mask: A 0x7ffff, B 0x1ffff)
 *     [6] hd_map_off     the HD tiles' map words, u32 words into the bg texture
 *                        (engine A 0x20000, B 0x8000 -- past the area's own pages)
 *     [7] map            the tilemap's byte offset into the bg texture
 *     [8] chars          the tileset's
 *     [9] cells_base     this layer's first left-out cell (b * KE_CELLS)
 *     [10] scale         N, the output pixels a DS dot spans
 *
 *   texture units (all GL2D_RAW8 unless said):
 *     0: the engine's whole layers memory, pages first then its HD map words
 *     1: the engine's extended layer palettes
 *     2: the palette, 0x400 bytes (both engines' own halves, as the desc carries it)
 *     3: the HD tiles and the elements' images (the hd buffer); a 4-byte zero texture
 *        when there are none (never read: the map word is 0)
 *     4: the cells and sprites left out (the desc's left-out words, zero-filled when none)
 *
 * Build on the host with the other gl2d sources; no GPU, no game code. */

#ifndef KHDAYS_GL2D_RENDER2D_H
#define KHDAYS_GL2D_RENDER2D_H

#include "gl2d.h"

#include <stdint.h>

/* the text program's uniform page, by word (the contract above; the renderer writes it,
 * the fragment -- the .dksh on deko3d, eval_text.c offline -- reads it) */
enum {
    GL2D_TU_HOFS = 0,
    GL2D_TU_VOFS = 1,
    GL2D_TU_WIDTH = 2,
    GL2D_TU_HEIGHT = 3,
    GL2D_TU_FLAGS = 4,
    GL2D_TU_BG_MASK = 5,
    GL2D_TU_HD_MAP_OFF = 6,
    GL2D_TU_MAP = 7,
    GL2D_TU_CHARS = 8,
    GL2D_TU_CELLS_BASE = 9,
    GL2D_TU_SCALE = 10,
    GL2D_TU_WORDS = 11
};

/* the texture units (render2d.h's contract) */
enum { GL2D_TT_BG = 0, GL2D_TT_BGEXT = 1, GL2D_TT_PALETTE = 2, GL2D_TT_HD = 3, GL2D_TT_LEFT = 4 };

/* the affine program's uniform page, by word (program 2: the affine and bitmap layers,
 * kd_affine's own paths -- the transform's reference point and matrix, the map/tileset or
 * the bitmap's own offset; no left-out words: kd_affine never reads them) */
enum {
    GL2D_AU_PAPB = 0,   /* pa bits 0-15, pb bits 16-31, signed 8.8 as the desc carries them */
    GL2D_AU_PCPD = 1,
    GL2D_AU_REFX = 2,   /* the reference point for the row, 8 fractional bits */
    GL2D_AU_REFY = 3,
    GL2D_AU_WIDTH = 4,  /* the source's own size in DS pixels (w, h) */
    GL2D_AU_HEIGHT = 5,
    GL2D_AU_FLAGS = 6,  /* bits 0-7 the kind (2 affine, 3 affine-ext, 4 bitmap256, 5 bitmap
                         * direct, 6 large bitmap); bit 8 the wrap; bits 12-14 the ext slot;
                         * bits 16-20 and 24-28 the mosaic's width and height; bit 31 the
                         * mosaic on (kd_layer snaps every kind's dot) */
    GL2D_AU_BG_MASK = 7,
    GL2D_AU_HD_MAP_OFF = 8,
    GL2D_AU_MAP = 9,
    GL2D_AU_CHARS = 10,
    GL2D_AU_BITMAP = 11,
    GL2D_AU_SCALE = 12,
    GL2D_AU_WORDS = 13
};

/* the sprite program (name 3): the shown sprites as one draw of quads, a quad a sprite in
 * OAM order -- the DS's own selection (the lowest priority value on top, ties to the first
 * in OAM order, the mode-2 window sprites marking their pixels and nothing else) is the
 * COMPOSE's rule (kd_sprites); the quad stream only places each sprite's own picture, and
 * what a sprite's fragment reads is the record its vertices carry.
 *
 * Gate 4b's draw model (eval_sprite.c's own): TWO draws over the one stream. The colour draw
 * (uniform word [4] pass 0) binds a D24 depth target cleared to 1.0 with LESS and depth writes on,
 * each quad at depth gl2d_sprite_depth(prio, oam) -- the depth test IS the DS's own selection --
 * and the colour target (rgb + the HD word's seen in A) with the word's parts (prio, mode, hd in
 * R, G, B; A the window bit, which the window pass alone writes through its A-only write mask --
 * uam holds but 8 image units, so the window bit rides the meta target). The window draw (pass 1,
 * made only when the frame shows a mode-2 sprite) has no depth and writes that A alone. The
 * stack pass (gl2d_stack) reads the targets back and answers kd_sprites' own four words.
 *
 *   uniform page (u32 words, one 0x100 page):
 *     [0] obj         the desc's KD_OBJ word (the tile mapping: 1D steps, the bitmap
 *                     forms, the extended palette bit)
 *     [1] obj_mask    the engine's sprite-memory mask (A 0x3ffff, B 0x1ffff)
 *     [2] hd_map_off  the HD tiles' map words, u32 words into the obj texture
 *                     (engine A 0x10000, B 0x8000 -- past the area's own pages)
 *     [3] scale       N, the output pixels a DS dot spans
 *
 *   texture units (RAW8, as the layer programs bind them):
 *     0: the engine's sprites memory, pages first then its HD map words
 *     1: the engine's extended sprite palettes
 *     2: the palette, 0x400 bytes (the sprites' own at index 256 up)
 *     3: the HD tiles and the elements' images, or a 4-byte zero stand-in
 *
 *   the vertex stream (the sprite quad contract): 4 vertices a sprite, GL2D_TRIANGLES over
 *   the shared index pattern 0,1,2, 0,2,3, 15 words a vertex:
 *     [0],[1]  pos.x, pos.y (f32 bits): the corner in OUTPUT pixels, the box [x, x+bw) x
 *              [y, y+bh) scaled by N -- the raster's own place
 *     [2],[3]  uv.x, uv.y (f32 bits): the corner's place in the sprite's SOURCE, DS pixels,
 *              already flipped for the plain sprites (a flip mirrors around the dot grid,
 *              w - (dx + sub): the corner uvs are the flip, so the interpolated uv at a
 *              pixel's centre is the compose's own (tx + fu)); the AFFINE sprites' uvs are
 *              the BOX place unflipped (the fragment applies the rotation itself)
 *     [4] x    the sprite's own x, signed (KDS_X)
 *     [5] y    its y (KDS_BOX bits 0-7)
 *     [6] bw   its box width, [7] bh (KDS_BOX bits 8-15, 16-23 -- the box, which a
 *              double-size affine sprite is bigger than its picture)
 *     [8] w    the picture's own width, [9] h (KDS_SIZE bits 0-7, 8-15)
 *     [10] size_flags  KDS_SIZE whole (the flips, the 256-colour bit, the mode, the prio,
 *                      the affine bit)
 *     [11] tile_word   KDS_TILE (the tile, the palette bank)
 *     [12] papb, [13] pcpd  the affine matrix, for the affine sprites
 *     [14] oam_index    the sprite's OAM index (the tie order; the left-out test already
 *                      kept it out of the stream if an element stands for it) */

enum {
    GL2D_SU_OBJ = 0,
    GL2D_SU_OBJ_MASK = 1,
    GL2D_SU_HD_MAP_OFF = 2,
    GL2D_SU_SCALE = 3,
    GL2D_SU_PASS = 4, /* 0 the colour draw (D24 LESS at gl2d_sprite_depth, writes on: the DS's own
                         selection -- Gate 4b), 1 the window draw (no depth, the mode-2 sprites
                         alone into the window target) */
    GL2D_SU_WORDS = 5
};

enum { GL2D_SO_OBJ = 0, GL2D_SO_OBJEXT = 1, GL2D_SO_PALETTE = 2, GL2D_SO_HD = 3 };

enum {
    GL2D_SV_POS_X = 0,
    GL2D_SV_POS_Y = 1,
    GL2D_SV_U = 2,
    GL2D_SV_V = 3,
    GL2D_SV_X = 4,
    GL2D_SV_Y = 5,
    GL2D_SV_BW = 6,
    GL2D_SV_BH = 7,
    GL2D_SV_W = 8,
    GL2D_SV_H = 9,
    GL2D_SV_FLAGS = 10,
    GL2D_SV_TILE = 11,
    GL2D_SV_PAPB = 12,
    GL2D_SV_PCPD = 13,
    GL2D_SV_OAM = 14,
    GL2D_SV_WORDS = 15
};

/* the element program (name 4): the frame's elements as one draw of quads, a quad an element
 * in desc order -- the port's own UI, each in a slot of the DS's composition (a BG layer, or
 * the sprites at a priority), the topmost of a slot first. The fold that places them in the
 * stack (kd_element_layer / kd_element_sprites) is the COMPOSE's algebra; the quad stream
 * places each element's own picture, and the offline model (eval_element.c) replays the fold
 * over the records the stream carries -- the .dksh's fragment will be its port.
 *
 *   uniform page (u32 words, one 0x100 page):
 *     [0] scale     N, the output pixels a DS dot spans
 *     [1] flags     the desc's KD_FLAGS word (the KES_PICTURE + KDF_SPLIT early-out reads it)
 *     [2..5] the four layers' KDL_KIND words (the KET_EXTENDED indexed form reads the
 *            layer's own extended-palette slot out of its kind)
 *
 *   texture units (RAW8):
 *     0: the HD tiles and the elements' images (the hd buffer -- an element's texels are
 *        its image's, in the replacement table's hold: image word 0 the first texel)
 *     1: the palette, 0x400 bytes (the indexed form's bank)
 *     2: the engine's extended LAYER palettes (the KET_EXTENDED form's colour)
 *
 *   the vertex stream (the element quad contract): 4 vertices an element, GL2D_TRIANGLES
 *   over the shared index pattern, 12 words a vertex:
 *     [0],[1]  pos.x, pos.y (f32 bits): the corner in OUTPUT pixels -- the element's place,
 *              [ex, ex+ew) x [ey, ey+eh) DS pixels scaled by N
 *     [2],[3]  uv.x, uv.y (f32 bits): the corner in the image's texels, 0..iw / 0..ih (the
 *              interpolated uv at a pixel's centre is the compose's own
 *              (fx - ex) * iw / ew)
 *     [4] slot  the KE_SLOT word (the slot's number, the sprites bit, the direct bit, the
 *              picture bit, the semi bit)
 *     [5] x, [6] y, [7] w, [8] h  the element's place in DS pixels, float bits
 *     [9] image  its image, [10] iw, [11] ih  the image's texel size */

enum {
    GL2D_EU_SCALE = 0,
    GL2D_EU_FLAGS = 1,
    GL2D_EU_KIND = 2, /* four words: the layers' kinds at KIND + b */
    GL2D_EU_WORDS = 6
};

enum { GL2D_EO_HD = 0, GL2D_EO_PALETTE = 1, GL2D_EO_BGEXT = 2 };

enum {
    GL2D_EV_POS_X = 0,
    GL2D_EV_POS_Y = 1,
    GL2D_EV_U = 2,
    GL2D_EV_V = 3,
    GL2D_EV_SLOT = 4,
    GL2D_EV_X = 5,
    GL2D_EV_Y = 6,
    GL2D_EV_W = 7,
    GL2D_EV_H = 8,
    GL2D_EV_IMAGE = 9,
    GL2D_EV_IW = 10,
    GL2D_EV_IH = 11,
    GL2D_EV_WORDS = 12
};

/* the stack program (name 5): the frame's own effect words and the things the assembly
 * reads that no per-thing draw carries -- the whole desc (the windows' words, the blend
 * and brightness ones, the 3D's scroll), the 3D layer's own image, the VRAM bank a
 * display-2 screen shows. The assembly itself (kd_mask, kd_top, kd_compose, kd_split,
 * the brightness) is what the GL state -- scissor rects for the windows, blend factors
 * for BLDCNT, a final multiply for the master brightness, a two-target draw for the split
 * form -- must reproduce; the offline model (eval_stack.c) replays it over the per-thing
 * draws' own samples with these words, and the gate diffs the whole pixel against the
 * emulator's kd_pixel.
 *
 * The per-thing TARGETS the deko3d stack pass (gl2d_stack.hlsl) reads, the contract the
 * per-thing fragment stages must write (the sprite stage's own three, gl2d_sprites.frag):
 *   a layer's target (one a shown layer, RGBA8): R, G, B the kd colour word's own 8-bit RGB
 *     (an HD word's rgb888; a DS word's 15-bit colour expanded 5-bit-a-channel,
 *     (c << 3) | (c >> 2) -- byte >> 3 is the 5-bit channel back), A the word's seen (0-127)
 *     in bits 0-6 with bit 7 the PRESENT flag -- a colour drew here; an all-zero texel is the
 *     clear, and a black palette entry is neither (gl2d_text/affine.frag write it so).
 *   the sprites' two (gl2d_sprites.frag): the colour (rgb, its A the present bit | the seen),
 *     the word's parts (prio, mode, hd, the window bit in A).
 *   The elements' folds are NOT targets yet (gl2d_stack's KD_NO_ELEMENTS): a frame with
 *   elements keeps the compute path, the coverage check the hd_2d_gl lever's fallback.
 *
 *   uniform page (u32 words, one 0x100 page):
 *     [0] scale     N, the output pixels a DS dot spans
 *     [1] source3d  the params' word (1: engine A's layer3d image, 0: none)
 *
 *   texture units (RAW8):
 *     0: the desc's own words, whole (the windows, blend, brightness, the 3D's scroll)
 *     1: the 3D layer's image, 256 x 192 words (or a zero stand-in, never read when
 *        source3d is 0)
 *     2: the VRAM bank a display-2 screen shows, 96 KB from its bank's start */

enum {
    GL2D_XU_SCALE = 0,
    GL2D_XU_SOURCE3D = 1,
    GL2D_XU_WORDS = 2
};

enum { GL2D_XO_DESC = 0, GL2D_XO_LAYER3D = 1, GL2D_XO_VRAM = 2 };

typedef struct gl2d_render2d_inputs {
    const uint32_t *desc;  /* the engine's frame description (the desc dump's own words) */
    const uint8_t *bg;     /* the engine's layers memory, then its HD map words (the area) */
    const uint8_t *bgext; /* the engine's extended layer palettes */
    const uint8_t *obj;    /* the engine's sprites memory, then its HD map words (the area) */
    const uint8_t *objext; /* the engine's extended sprite palettes */
    const uint32_t *hd;   /* the HD tiles and the elements' images, or NULL: there are none */
    size_t hd_bytes;       /* the hd buffer's own bytes (the texture uploads this much) */
    const uint32_t *layer3d; /* the 3D layer's image, 256 x 192 words, or NULL: no 3D */
    const uint8_t *vram;   /* the bank a display-2 screen shows, or NULL: not that form */
    uint32_t scale;        /* N, the output pixels a DS dot spans */
    int engine_b;          /* engine B's own memory layout (the masks, the HD map's offset) */
} gl2d_render2d_inputs;

/* The frame's stack pass: binds the effect words and the assembly's own reads (the
 * contract above). Returns 1. */
int gl2d_render2d_stack(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, uint32_t source3d);

/* One frame: the text layers as draws (the whole gl2d frame, begin to end). The other
 * layer kinds are not emitted yet (Step 1's scope); the emulator keeps composing them. */
void gl2d_render2d_frame(gl2d_ctx *ctx, const gl2d_render2d_inputs *in);

/* One text layer's draw (what the frame calls per layer; the offline gates call it directly
 * so the sweep reads the bindings it just made). 0: the layer is not a shown text layer. */
int gl2d_render2d_text_layer(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, int b);

/* One affine/bitmap layer's draw (program 2: the affine, affine-ext, bitmap-256, bitmap-
 * direct and large-bitmap kinds, kd_affine's paths). 0: not a shown layer of those kinds. */
int gl2d_render2d_affine_layer(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, int b);

/* One frame's shown sprites as one quad-stream draw (program 3, the contract above).
 * Returns how many sprites it drew (0: nothing shown, no draw made). */
int gl2d_render2d_sprites(gl2d_ctx *ctx, const gl2d_render2d_inputs *in);

/* One frame's elements as one quad-stream draw (program 4, the contract above), in desc
 * order -- the topmost of a slot first, the fold's own order. Returns how many it drew. */
int gl2d_render2d_elements(gl2d_ctx *ctx, const gl2d_render2d_inputs *in);

#endif /* KHDAYS_GL2D_RENDER2D_H */
