/* The port's 3D geometry: it answers what NitroSystem and the game ask of the DS's geometry engine,
 * its state the DS's in the DS's fixed point, and builds a polygon list the GPU renderer
 * (host/render/gpu_raster3d.c) and the reference rasterizer (gpu/gpu3d.c) draw. Commands run at once:
 * no FIFO, never busy; SwapBuffers closes the list. Plain C (docs/RENDERING.md, "The 3D"). */
#ifndef KHDAYS_GFX_G3D_H
#define KHDAYS_GFX_G3D_H

#include <stddef.h>
#include <stdint.h>

/* The DS's polygon and vertex RAM: what the DS draws of a list, in the
 * order the polygons come (the rest it drops). The port's lists have no such
 * limit: the polygons beyond are kept and drawn, marked KHDAYS_G3D_BEYOND_DS,
 * which the reference (gpu/gpu3d.c) leaves out as the DS does. */
#define KHDAYS_G3D_DS_POLYS 2048
#define KHDAYS_G3D_DS_VERTS 6144

/* A vertex of a list: clipped, through the viewport. The layout is the
 * shaders' too (port/shaders/raster3d.hlsl). */
typedef struct KhdaysG3dVertex {
    float x, y;    /* screen, pixels (y down) */
    float z;       /* z / w, -1..1 */
    float w;       /* clip w, 12 fractional bits as a float */
    float r, g, b; /* 6 bits each */
    float s, t;    /* texels, 4 fractional bits as a float */
    float a;       /* a mod's vertex alpha, 0..1, times the polygon's (the game's: 1) */
} KhdaysG3dVertex;

typedef struct KhdaysG3dPolygon {
    uint32_t attr, tex, pltt; /* POLYGON_ATTR, TEXIMAGE_PARAM, PLTT_BASE */
    int32_t first, count;     /* in the vertex list */
    float ymin, ymax;
    int32_t translucent;
    int32_t flags;       /* KHDAYS_G3D_HUD, KHDAYS_G3D_BEYOND_DS, KHDAYS_G3D_MOD */
    int32_t replacement; /* the texture drawn instead (runtime/mods/textures.h), or -1 (or a bank's, below) */
    int32_t shadow;      /* a character shadow's caster or receiver: its mask (gfx/character_shadow.h) */
} KhdaysG3dPolygon;

/* A game polygon whose texture is in a texture bank past the DS's VRAM (runtime/display/texture_banks.h):
 * its `replacement` until the frame package's list is marked (textures.h), -2 less the bank. */
#define KHDAYS_G3D_BANK_REPLACEMENT(bank) (-2 - (int32_t)(bank))
#define KHDAYS_G3D_BANK_OF(replacement) (-2 - (int32_t)(replacement))

/* A polygon as the game sent it, before clipping, in a list's `pre` arrays: its vertices in clip space
 * (the game's in fixed point, a mod's in floats, ten words each), what it was drawn with, and the key
 * that finds the same polygon in the next list (its model draw and its place in it). */
typedef struct KhdaysG3dPreVertex {
    int32_t word[10];
} KhdaysG3dPreVertex;

typedef struct KhdaysG3dPreInfo {
    uint64_t draw;       /* the model draw's resource, 0 for none (8 bytes
                           * whatever the process's pointers: a frame package
                           * records it) */
    uint32_t occurrence; /* that resource's draws before this one in the list */
    uint32_t ordinal;    /* the polygon's place in the draw (or among those outside draws) */
    uint8_t viewport[4]; /* x1, y1, x2, y2 */
    int32_t widen;       /* the clip factor, in 1/4096 */
} KhdaysG3dPreInfo;

#define KHDAYS_G3D_HUD 0x1         /* sent by the HUD's own drawing (khdays_g3d_set_hud) */
#define KHDAYS_G3D_BEYOND_DS 0x2   /* the DS's polygon or vertex RAM would not have held it */
#define KHDAYS_G3D_MOD 0x4         /* a mod's model's, drawn instead of the game's (runtime/mods/models.h): no DS's */
#define KHDAYS_G3D_SKY 0x10        /* a mod's sky: behind everything else, its layer in bits 8-15 */
#define KHDAYS_G3D_CAPTURE_ONLY 0x8000 /* dual_ds_models: a game polygon of a model a mod replaces, sent while the 3D
                                        * is on both screens: drawn only by the software 3D's display capture (the
                                        * other screen's picture, which cannot draw the mod's), taken out of the
                                        * frame package's lists (display.c). Never with KHDAYS_G3D_SKY (bits 8-15 are
                                        * a sky's layer only then) */
#define KHDAYS_G3D_SEQUENCE 0x20   /* ordered native sequence commands; pltt identifies the retained program */
#define KHDAYS_G3D_MARKER 0x40     /* screen-projected selection art: after world geometry, inside the 3D layer */
#define KHDAYS_G3D_CLIP 0x20000000 /* a mod model's clip volume: not drawn; the world inside it left out */
#define KHDAYS_G3D_SKINNED 0x10000000 /* a mod model's triangle skinned by the GPU (skin.comp,             \
                                      * skin_deko3d.c): its three rows are not in `verts` but in the skin   \
                                      * output's arena, `first` their row there (khdays_skin_nx_request's   \
                                      * row base + 3 a triangle before it) and `count` 3. The rows are      \
                                      * finished (the viewport placed, the backface rule applied) by the    \
                                      * kernel itself, so the native 3D draws them as ordinary rows. One    \
                                      * record a drawn triangle, as khdays_g3d_mod_polygon would make.     \
                                      * Shadows and clip volumes and the sky keep the CPU's records (their  \
                                      * positions need them); a translucent mesh's triangles take this      \
                                      * path too while [graphics] gpu_skin_translucent is on, their Y sort  \
                                      * keys the slim CPU pass computes (khdays_g3d_mod_skinned_keys). Only \
                                      * ever set while [graphics] gpu_skinning is on. */
/* A KINGDOM HEARTS II effect's triangle (assets/kh2_effect.h, runtime/mods/kh2_corridors.h): after the translucent
 * polygons, before the markers, in the order sent, depth-tested; blended as the GS's ALPHA byte in its `pltt` says,
 * (A - B) * C / 128 + D, with A, B, D the source colour, the colour there or 0 and C the source alpha. Its own
 * depth rules below. (Bits 0x80, 0x100 and 0x10000-0x40000 are the shadows', and a sprite shadow's receiver ID is in
 * bits 18-23: character_shadow.h.) */
#define KHDAYS_G3D_LAYER 0x800000 /* room_layers: a mod room's solid mesh lying on another's floor (Mesh::lies_on): \
                                    * drawn with hd_layer_bias's nudge, after the floor */
#define KHDAYS_G3D_EFFECT 0x1000000
#define KHDAYS_G3D_EFFECT_DEPTH_WRITE 0x2000000   /* writes its depth (the GS's ZBUF without ZMSK) */
#define KHDAYS_G3D_EFFECT_DEPTH_ONLY 0x4000000    /* its depth alone, no colour (the GS's TEST 0x72001) */
#define KHDAYS_G3D_EFFECT_NO_DEPTH_TEST 0x8000000 /* drawn whatever lies nearer (TEST 0x3000d) */
#define KHDAYS_G3D_CLIP_OWNER 0x40000000 /* a polygon of a model with a clip volume: drawn inside one */
#define KHDAYS_G3D_SKY_LAYER(flags) (((flags) & KHDAYS_G3D_SKY) ? ((flags) >> 8) & 0xff : 0)
#define KHDAYS_G3D_OVER_2D                                                                                             \
    0x8 /* a HUD polygon the DS shows over all its 2D (its BG0 the top layer): the one
                                  * picture puts it in front of its shapes, widescreen leaves it in place (the
                                  * game over's floating orb, by the menu's line) */

/* A GPU-skinned translucent triangle's `translucent` (any but 0: translucent, sorted as such) also says which of its
 * two draws can show a pixel, by its corners' colour alpha (0..255), which a pixel only lies between:
 * FAINT, every corner under whole: no pixel's alpha reaches 31, the opaque draw draws nothing; WHOLE, every corner
 * whole: the corners alone leave none in between, the picture's texels decide. 250 of 255 leaves room under the
 * shader's step to 31 (30.5 / 31, 250.9 of 255). */
#define KHDAYS_G3D_TRANSLUCENT_MIXED 1
#define KHDAYS_G3D_TRANSLUCENT_FAINT 2
#define KHDAYS_G3D_TRANSLUCENT_WHOLE 3
static inline int khdays_g3d_translucent_kind(unsigned a, unsigned b, unsigned c)
{
    return a <= 250u && b <= 250u && c <= 250u      ? KHDAYS_G3D_TRANSLUCENT_FAINT
           : a == 255u && b == 255u && c == 255u ? KHDAYS_G3D_TRANSLUCENT_WHOLE
                                                 : KHDAYS_G3D_TRANSLUCENT_MIXED;
}

/* A pointer member in 8 bytes whatever the process's pointers are: a frame
 * package (runtime/display/frame_package.h) records the list as it is in memory,
 * and is read the same by any build that writes one. */
#define KHDAYS_G3D_POINTER(type, name)                                                                                 \
    union {                                                                                                            \
        type *name;                                                                                                    \
        uint64_t name##_slot;                                                                                          \
    }

/* A list in drawing order: opaque, projected shadows, translucent (Y-sorted unless manual), then selection
 * markers in submission order. It holds its polygons and vertices in memory of its own. */
typedef struct KhdaysG3dList {
    int32_t npolys, nverts;
    uint32_t swap_params; /* the SwapBuffers bits it is drawn with */
    float widen;          /* its horizontal clip factor (1 at 4:3) */
    int32_t beyond_ds;    /* how many of its polygons the DS would have dropped */
    KHDAYS_G3D_POINTER(KhdaysG3dPolygon, polys);
    KHDAYS_G3D_POINTER(KhdaysG3dVertex, verts);
    int32_t poly_capacity, vert_capacity; /* what `polys` and `verts` have room for */
    /* The same polygons before clipping, in the order sent, the culled ones
     * too: `pre` holds what each was drawn with (first and
     * count into `pre_verts`), `pre_info` its key. */
    /* The camera NitroSystem sent for it (NNS_G3dGlbFlushP: its projection
     * and camera matrices, the DS's fixed point, as the first flush of the
     * list gave them) and how many flushes it had. */
    int32_t flushes;
    int32_t camera[12], projection[16];
    int32_t npre, npre_verts;
    KHDAYS_G3D_POINTER(KhdaysG3dPolygon, pre);
    KHDAYS_G3D_POINTER(KhdaysG3dPreInfo, pre_info);
    KHDAYS_G3D_POINTER(KhdaysG3dPreVertex, pre_verts);
    int32_t pre_capacity, pre_vert_capacity;
} KhdaysG3dList;

/* `to` becomes a copy of `from`, its memory grown as needed; 0 when there is
 * no memory for it (`to` is then left empty). */
int khdays_g3d_list_copy(KhdaysG3dList *to, const KhdaysG3dList *from);

/* Room in `list` for `polys` polygons and `verts` vertices; 0 if there is
 * no memory. */
int khdays_g3d_list_reserve(KhdaysG3dList *list, int32_t polys, int32_t verts);

void khdays_g3d_list_free(KhdaysG3dList *list);

/* `out` becomes the list built from `from`'s polygons before clipping -- culled, clipped and put
 * through the viewport as the game's lists are -- with `vertices` in place of `from`'s pre_verts when
 * not NULL (gfx/g3d_interp.h). Touches nothing shared: safe on any thread. 0 when out of memory. */
int khdays_g3d_finish(const KhdaysG3dList *from, const KhdaysG3dPreVertex *vertices, KhdaysG3dList *out);

/* The model draws (runtime/mods/models.cpp): the polygons sent from now on come
 * from a draw of `resource`, until khdays_g3d_draw_end -- their key (above). */
void khdays_g3d_draw_begin(const void *resource);

/* KHDAYS_MODEL_ALIKE (runtime/mods/models.cpp): the polygons one model draw sent, kept
 * to be sent again as they are while the draw's inputs hold. Between khdays_g3d_replay_mark
 * and khdays_g3d_replay_take they are recorded off the list being built; khdays_g3d_replay_put
 * sends them again, their places in the list rebased, the draw's ordinal restored, the
 * character-shadow captures retaken for them. */
typedef struct KhdaysG3dReplay {
    int valid;
    int32_t poly_base, vert_base, pre_base, pre_vert_base; /* where the draw's range began */
    int32_t npolys, nverts, npre, npre_verts;
    uint32_t ordinal; /* g.draw_ordinal where the draw's range ended */
    KhdaysG3dPolygon *polys, *pre;
    KhdaysG3dVertex *verts;
    KhdaysG3dPreInfo *pre_info;
    KhdaysG3dPreVertex *pre_verts;
} KhdaysG3dReplay;

void khdays_g3d_replay_init(KhdaysG3dReplay *replay);
void khdays_g3d_replay_free(KhdaysG3dReplay *replay);
void khdays_g3d_replay_mark(KhdaysG3dReplay *replay);
int khdays_g3d_replay_take(KhdaysG3dReplay *replay);
int khdays_g3d_replay_put(const KhdaysG3dReplay *replay);
/* The 3D state a model draw's vertex colours and screen places depend on, beside its own
 * matrices and material: the lights, the tint, the viewport, the widen, the shininess. */
uint64_t khdays_g3d_draw_fingerprint(void);

/* The texture bank the textures sent from now on are in (runtime/display/texture_banks.h): 0 the DS's
 * VRAM. */
void khdays_g3d_texture_bank(int32_t bank);

/* A PLTT_BASE carrying a bank (texture_banks.h khdays_texture_banks_tag_pltt): the DS reads only its 13 low
 * bits, so the port puts the bank above them for the textures the game sets apart from a model's draw (the
 * field's prize pictures): the bit, and the bank in bits 16-30. The texture set before it is the bank's. */
#define KHDAYS_G3D_PLTT_BANK_TAG 0x80000000u
#define KHDAYS_G3D_PLTT_BANK(word) ((int32_t)(((word) >> 16) & 0x7fffu))

/* NNS_G3dGlbFlushP (prepare.py HOOKS): the camera of the list being built. */
void khdays_g3d_frame_camera(const int32_t projection[16], const int32_t camera[12]);
void khdays_g3d_draw_end(void);

/* The camera (world to view) of the latest flush, the draws' after it, as a
 * float matrix like khdays_g3d_matrices'; 0 before the first flush. */
int khdays_g3d_camera(float camera[16]);

/* The camera of the list being built's first flush (the frame's field camera: the enemies' own flushes after it fold
 * it into the projection and leave the identity there), as khdays_g3d_camera's; 0 before it. */
int khdays_g3d_list_camera(float camera[16]);

/* NNS_G3dGlbFlush and NNS_G3dGlbFlushP (prepare.py HOOKS): the base transform
 * the flush sends (NNSG3dGlb +0x94: rotation 3x3, translation, scale, fx32).
 * Flush multiplies it onto the camera in the position matrix; FlushP folds
 * camera and base into the projection and leaves the position at identity
 * (`in_projection`). */
void khdays_g3d_flush_base(const int32_t base[15], int in_projection);
/* The latest flush's base transform (a model's place in the world, without the
 * camera) as a float matrix like khdays_g3d_matrices': translation x rotation x
 * scale. 1: Flush's (the position matrix starts at camera x base), 2: FlushP's
 * (it starts at identity), 0: none yet. */
int khdays_g3d_base(float base[16]);
/* A base transform's words (NNSG3dGlb +0x94: rotation rows, translation,
 * scale, fx32) as such a matrix: the GE's MTX_MULT_4x3 of the rotation and
 * translation, then MTX_SCALE (a vertex scaled, turned, moved). */
static inline void khdays_g3d_base_matrix(const int32_t words[15], float base[16])
{
    for (int i = 0; i < 16; ++i)
        base[i] = 0.0f;
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r)
            base[c * 4 + r] = (float)words[c * 3 + r] / 4096.0f * ((float)words[12 + c] / 4096.0f);
    for (int r = 0; r < 3; ++r)
        base[12 + r] = (float)words[9 + r] / 4096.0f;
    base[15] = 1.0f;
}

void khdays_g3d_reset(void);

/* --- What the game sends ---------------------------------------------------------- */

/* How many parameter words `command` takes; -1 for a number that is no
 * command (it takes none, and does nothing). */
int khdays_g3d_param_count(unsigned command);

/* One command with its parameters, run at once. */
void khdays_g3d_command(unsigned command, const uint32_t *params);

/* Words as GXFIFO takes them: a word of up to four packed command numbers,
 * then their parameters in order. A packed command's parameters may come in
 * later calls (the decoding carries over). */
void khdays_g3d_words(const uint32_t *words, uint32_t count);

/* One store to a command port, 0x04000440-0x040005ff (`offset` from
 * 0x04000000): one parameter of its command, or the command itself for one
 * that takes none. */
void khdays_g3d_port(uint32_t offset, uint32_t value);

/* --- What the game reads back ----------------------------------------------------- */

/* A status or result register, 0x04000600-0x040006a3 (`offset` from
 * 0x04000000): GXSTAT (never busy, the FIFO always empty, the matrix stack
 * levels and error, the box test), RAM_COUNT (what the DS's RAM would hold),
 * the position and vector test results, the clip and vector matrices. */
uint32_t khdays_g3d_read(uint32_t offset);

/* GXSTAT written: bit 15 acknowledges a matrix stack error (and resets the
 * projection and texture stacks' levels), bits 30-31 the FIFO's IRQ mode. */
void khdays_g3d_status_written(uint32_t value);

/* Whether the geometry FIFO's interrupt condition holds (GXSTAT bits 30-31:
 * less than half full, or empty -- with no FIFO, both always). */
int khdays_g3d_fifo_irq(void);

/* --- The lists ---------------------------------------------------------------------- */

/* Whether a SwapBuffers has closed a list the next VBlank shows. */
int khdays_g3d_swap_pending(void);

/* How many times a third SwapBuffers before a VBlank dropped the oldest closed list (blackdiag's line). */
uint32_t khdays_g3d_third_drops(void);

/* g3d_ledger.h: the model path's counters for the list being built (a model draw begun and whether a mod claimed it;
 * a shape list the mod path ate or left to the game, with the draw nesting), and the last `count` swaps as one line
 * (polygons of the game and of the mods, flushes, eaten/passed shape lists, whether dropped or shown); the notes
 * written, and the VBlanks that found no list waiting. */
void khdays_g3d_ledger_draw(int claimed);
void khdays_g3d_ledger_shape(int eaten, int depth);
int khdays_g3d_ledger_text(char *out, size_t room, unsigned count, uint32_t *vblanks_empty);

/* blackdiag's: the polygons recorded so far in the list being built; a mod model's draw (name, meshes, meshes left
 * out past the view, polygons it recorded); the latest draws' notes as text (the count). */
int khdays_g3d_pre_count(void);
void khdays_g3d_model_note(const char *name, int meshes, int left_out, int polys);
int khdays_g3d_model_notes(char *out, size_t room);

/* SwapBuffers so far: one per logic frame the game draws (KHDAYS_TRACE_TIMING). */
uint32_t khdays_g3d_swap_count(void);

/* VBlank: the oldest closed list becomes the one shown; returns whether
 * one did. */
int khdays_g3d_vblank(void);

/* The list shown, in drawing order (valid until the next VBlank). */
const KhdaysG3dList *khdays_g3d_shown(void);

/* --- The port's own marks (nothing the game reads or the DS draws changes) ------- */

/* A wider picture (widescreen): from the next list on, polygons are clipped
 * at x = +-k*w instead of +-w, keeping what lies beside the DS's view (the
 * vertices beyond its 256 columns get x < 0 or >= 256). 1 is the DS's. The
 * matrices and the tests stay the DS's. */
void khdays_g3d_set_widen(float k);

/* The polygons sent from now on are the HUD's (1), the HUD's shown over the
 * 2D (2: KHDAYS_G3D_OVER_2D), or not (0), so that widescreen can keep the HUD
 * to the sides and the one picture's 3D shapes place it (host/render/gpu_raster3d.c). */
void khdays_g3d_set_hud(int on);
/* dual_ds_models: the game's polygons sent from now on are the display capture's alone (KHDAYS_G3D_CAPTURE_ONLY) */
void khdays_g3d_set_capture_only(int on);

/* What the polygons drawn from now on are faded by, 0..1 (1: as they are; a polygon faded out is not drawn). */
void khdays_g3d_set_fade(float fade);

/* What the colours of the game's and the mods' polygons drawn from now on are multiplied by, a channel each (1 as they
 * are; held to the brightest): KH2's lights a boss's script has on (runtime/kh2_enemies/shell.h). Never the HUD's
 * polygons nor KH2's effects' (their colours their own). Back to 1 with khdays_g3d_reset. */
void khdays_g3d_set_tint(float r, float g, float b);

/* Selection-marker draws only. Does not change HUD placement or the ordering of the 2D layers. */
void khdays_g3d_set_marker(int on);
void khdays_g3d_set_layer(int on); /* room_layers: the mod polygons recorded next are KHDAYS_G3D_LAYER */

/* The building list's stable slot (0..3), for transient images retained with that list. */
int khdays_g3d_build_slot(void);

/* --- A mod's model, drawn instead of the game's (runtime/mods/models.h) ---------------- */

/* The matrices now as floats (1.0 the DS's 0x1000): position, vector and
 * projection. The DS's row-major arrays for row vectors are, read as they
 * lie, column-major matrices for column vectors: the same transform. */
void khdays_g3d_matrices(float position[16], float vector[16], float projection[16]);

/* What the next polygons would be drawn with: the material and the colour
 * as the game set them. */
typedef struct KhdaysG3dMaterial {
    uint32_t attr;                                        /* POLYGON_ATTR as set (latched at the next BEGIN_VTXS) */
    uint32_t tex, pltt;                                   /* TEXIMAGE_PARAM, PLTT_BASE */
    int color[3];                                         /* the vertex colour, 5 bits each */
    int diffuse[3], ambient[3], specular[3], emission[3]; /* 5 bits each */
} KhdaysG3dMaterial;
void khdays_g3d_material(KhdaysG3dMaterial *out);

/* The colour a vertex of unit normal `n` (in the vector matrix's space) gets
 * from `m` and the lights now -- the DS's lighting (GBATEK's "Internal
 * Operation on Normal Command") with the lights `m->attr` turns on, in
 * floats and not rounded; `m->color` when it turns none on. 6 bits a
 * channel. */
void khdays_g3d_light(const KhdaysG3dMaterial *m, const float n[3], float rgb[3]);

/* The lights now (khdays_g3d_light's own state), read whole: the GPU skinning kernel takes them
 * (port/shaders/skin.comp.hlsl). Flattened [4][3] arrays as the DS sends them. */
typedef struct KhdaysG3dLights {
    int32_t light_vec[4][3], half_vec[4][3];
    int32_t light_color[4][3];
    int32_t shininess_on;
    uint8_t shininess[128];
} KhdaysG3dLights;
void khdays_g3d_lights(KhdaysG3dLights *out);

/* A vertex of a mod's polygon in clip space, in floats (1.0 the DS's
 * 0x1000). */
typedef struct KhdaysG3dClipVertex {
    float x, y, z, w;
    float r, g, b; /* 6 bits */
    float s, t;    /* texels, 4 fractional bits */
    float a;       /* alpha, 0..1, blended across the polygon */
} KhdaysG3dClipVertex;

/* A polygon of a mod's model into the list being built, culled and clipped as the DS's are except at
 * the far plane: what lies past it is drawn at its depth. `sky` > 0 makes it a sky layer, behind
 * everything and in front of the layers before it. `replacement` is its texture
 * (runtime/mods/textures.h), -1 for none. */
void khdays_g3d_mod_polygon(const KhdaysG3dClipVertex *v, int n, uint32_t attr, uint32_t tex, int32_t replacement,
                            int translucent, int sky);

/* How far past the view's sides a piece or a polygon of a mod's model must lie, wholly, to be left
 * out (khdays_g3d_mod_cull_sides): this many times the view's half-width and half-height, so that a
 * picture between two of the game's steps (g3d_interp.h), the camera turning, finds everything it
 * shows. */
#define KHDAYS_G3D_CULL_MARGIN 2.0f

/* Whether a mod's polygons can be left out of what is being drawn (in a model draw: not otherwise,
 * where a polygon's place is its material's count) and, if so, the view's sides they must lie wholly
 * past, in clip space: x > *kx * w or x < -*kx * w, y > *ky * w or y < -*ky * w
 * (KHDAYS_G3D_CULL_MARGIN times the sides finish_mod_polygon clips at). */
int khdays_g3d_mod_cull_sides(float *kx, float *ky);

/* `polygons` polygons of a mod's, of attributes `attr`, left out of the model draw: counted as made
 * without making them, so that each later polygon of the draw keeps its place (the pictures between
 * steps pair polygons by it). */
void khdays_g3d_mod_skip(uint32_t attr, uint32_t polygons);

/* One triangle of a mod's model skinned by the GPU (KHDAYS_G3D_SKINNED; skin.comp, host/switch/skin_deko3d.c)
 * instead of the CPU's skin_vertices. khdays_g3d_mod_skinned_ok asks whether the state being drawn with
 * allows it (nothing tinted, marked, clipped, skyward or translucent -- those need the CPU's rows or their
 * order -- unless `translucent_ok`, [graphics] gpu_skin_translucent with no shadow that would miss the
 * triangle's polygon, says a translucent mesh's keys may come from the slim pass instead), and
 * khdays_g3d_mod_skinned records one triangle: `row` the triangle's three rows' first in the skin output
 * (khdays_skin_nx_request's row base + 3 a triangle before it), `attr` its polygon attributes
 * (triangle_attr's), `tex` and `replacement` as khdays_g3d_mod_polygon takes them, `translucent_` as that
 * one's translucent argument (the record's translucent flag is its own OR of the attributes' alpha), and
 * `ymin`/`ymax` the triangle's Y sort keys (khdays_g3d_mod_skinned_keys'; 0 and 192 for an opaque mesh,
 * whose triangles are never sorted). Each record takes the triangle's place in the draw's ordinal stream
 * exactly as khdays_g3d_mod_polygon would (a triangle triangle_attr leaves out takes none: the caller does
 * not call this for it). Returns 1 recorded, 0 nothing recorded and no ordinal taken (a fade left nothing
 * of the triangle, as khdays_g3d_mod_polygon would leave it out) and -1 no room for a record (the caller
 * leaves the mesh's rest out, the CPU's own degradation -- but only while no record of the mesh was made
 * yet: once one is, the rest must follow). */
int khdays_g3d_mod_skinned_ok(uint32_t attr, int translucent, int sky, int translucent_ok);
int khdays_g3d_mod_skinned(int32_t row, uint32_t attr, uint32_t tex, int32_t replacement, int translucent_,
                           float ymin, float ymax);
/* gpu_skin_runs: `triangles` opaque triangles of one attr whose rows lie one after another from `row` (3 a
 * triangle), one record (count 3 x triangles) taking all their ordinal places; 1 made, 0 none (a fade left
 * nothing, or the attr is translucent), -1 no room */
int khdays_g3d_mod_skinned_run(int32_t row, int32_t triangles, uint32_t attr, uint32_t tex, int32_t replacement);

/* Whether a polygon of attributes `attr` drawn with the caller's `translucent` flag is translucent
 * (what khdays_g3d_mod_polygon sets for its record): Y-sorted, so a GPU-skinned one's keys are needed.
 * The one place the rule lives (models.cpp's key pass asks before it computes them). */
int khdays_g3d_mod_translucent(uint32_t attr, int translucent_);

/* The Y sort keys of one triangle a GPU-skinned mesh would record (khdays_g3d_mod_skinned): the backface
 * rule and the keys of finish_mod_polygon (g3d_geometry.c), run at record time on the three clip rows the
 * draw's slim pass computes (models.cpp), because the sort at SwapBuffers needs a translucent polygon's
 * keys before the kernel has run. Returns 1 when the CPU's own path would draw the triangle (its keys in
 * *ymin and *ymax), 0 when finish_mod_polygon would leave it out (the backface rule): the triangle then
 * keeps its place in the draw's ordinal stream with khdays_g3d_mod_skip(attr, 1) and no record. Its
 * arithmetic is finish_mod_polygon's own, so a triangle's keys here are exactly the ones its CPU polygon
 * would carry. Only rows within the safe box (khdays_g3d_mod_skinned_inside) belong here: the clip
 * passes are identity for those, so the three rows' keys are the polygon's. */
int khdays_g3d_mod_skinned_keys(const KhdaysG3dClipVertex corner[3], uint32_t attr, float *ymin, float *ymax);

/* The view's sides a clip row lies past, a bit each: x past kx * w or -kx * w, y past ky * w or -ky * w
 * (khdays_g3d_mod_cull_sides' margins). A piece or triangle whose corners all lie past one side is not
 * seen and is left out (khdays_g3d_mod_skip), its place in the draw's ordinal stream kept. */
uint32_t khdays_g3d_mod_past_sides(float x, float y, float w, float kx, float ky);

/* Whether one skinned vertex's clip row lands inside the box finish_mod_polygon would leave untouched:
 * |x| and |y| by half the cull sides' margin of w, z between -w and MOD_FAR * w. The kernel's finished
 * rows are then exactly the CPU's (no clip pass runs and the depth clamp leaves the row alone), so the
 * vertex may take the GPU's rows. This is the one predicate models.cpp's gpu_safe_box proves a whole
 * mesh's box with and khdays_g3d_mod_skinned_partial classifies each triangle with. */
int khdays_g3d_mod_skinned_inside(float x, float y, float z, float w, float side_x, float side_y);

/* [graphics] gpu_skin_guard: the guard band an opaque skinned triangle may reach past the view's sides
 * and still take the kernel's rows -- in front of the camera (w > 0, z from -w to MOD_FAR * w), |x| and
 * |y| within KHDAYS_G3D_SKIN_GUARD times the safe box's. The native 3D's hardware clips its pixels at the
 * frame (a true clip-space position, the frame's scissor), so what is seen is the clipped polygon's; the
 * record takes one place in the ordinal stream as the CPU's clipped polygon does. Translucent ones never:
 * their sort keys are the clipped polygon's. */
#define KHDAYS_G3D_SKIN_GUARD 8.0f
int khdays_g3d_mod_skinned_guarded(float x, float y, float z, float w, float side_x, float side_y);

/* One mesh of a GPU-skinned draw that fails only the safe box (models.cpp's [graphics] gpu_skin_partial):
 * its triangles classified one by one on the slim rows the draw's key pass computes (skin_blend +
 * skin_clip, models.cpp), and taken by whichever path each belongs to. A triangle whose three corners
 * lie inside the safe box records the kernel's rows (khdays_g3d_mod_skinned, row_base + 3 its triangle),
 * one crossing a side, the near plane or MOD_FAR goes down the CPU's own path alone -- full_row is asked
 * for each of its corners' full rows (the caller's lazy skin_vertices, its rows bit for bit what that
 * writes), then khdays_g3d_mod_polygon clips and records it exactly as before -- and one whose corners
 * all lie past one side of the view is left out (khdays_g3d_mod_skip), as before. `past` is each
 * vertex's khdays_g3d_mod_past_sides' bits (all 0 when culling is off: then nothing is wholly past),
 * `tri_attrs` each triangle's attributes, 0 for one triangle_attr (models.cpp) left out (no record and
 * no ordinal, as the CPU path's loop). The CPU's backface rule decides for every triangle here (the
 * request's trust bit says the kernel never degenerates rows), so the polygons, their order, their keys
 * and their places in the draw's ordinal stream are exactly the CPU path's. Returns 1 done, 0 when a
 * record would not fit and the mesh's rest was left out (the CPU's own degradation). `guard` (gpu_skin_guard):
 * an opaque triangle crossing a side within the guard band (khdays_g3d_mod_skinned_guarded) takes the
 * kernel's rows too. */
typedef void (*KhdaysG3dModFullRow)(void *ctx, int32_t vertex);
typedef struct KhdaysG3dModPartial {
    int32_t rows;     /* triangles recorded as the kernel's rows */
    int32_t polygons; /* triangles the CPU's own polygon path took */
    int32_t left;     /* triangles wholly past a side of the view, left out */
} KhdaysG3dModPartial;
int khdays_g3d_mod_skinned_partial(KhdaysG3dClipVertex *rows, const unsigned char *past, const uint32_t *indices,
                                   const uint32_t *tri_attrs, int32_t triangles, int32_t row_base, float side_x,
                                   float side_y, uint32_t attr, uint32_t tex, int32_t replacement, int translucent_,
                                   int sky, int guard, KhdaysG3dModFullRow full_row, void *full_ctx, KhdaysG3dModPartial *made);

/* The viewport the finish places a mod's polygons with, as finish_mod_polygon reads it (g3d_geometry.c):
 * x1, y1, then the width and height (viewport[2] - [0] + 1, [3] - [1] + 1). The GPU skinning's kernel
 * places its rows with the same four numbers (skin_deko3d.c's request packs them). */
void khdays_g3d_mod_viewport(float viewport[4]);

/* A KH2 effect's triangle or quad (KHDAYS_G3D_EFFECT): `gs_alpha` the GS ALPHA byte it blends with, `effect_flags`
 * its KHDAYS_G3D_EFFECT_* depth rules, `replacement` its picture (runtime/mods/textures.h, -1 for none: its vertex
 * colours alone). Its vertices' colours are factors x 63 (the GS's 0x80, 1, is 63; up to twice that), their
 * alpha 0..1, s and t as a mod model's (a 1024 x 1024 texture repeated). */
void khdays_g3d_effect_polygon(const KhdaysG3dClipVertex *v, int n, int32_t replacement, uint32_t gs_alpha,
                               uint32_t effect_flags);
/* The identity of the next KH2 effect triangle sent (its draw's key, kh2::EffectDraw::key, and its place in it), kept
 * for that one triangle: the pictures between two game frames find it in the older list (g3d_interp.h) and place it
 * between, as a model's polygons; a triangle with none (key 0) is drawn where the newer list has it. */
void khdays_g3d_set_effect_key(uint64_t key, uint32_t index);
#define KHDAYS_G3D_KEYED_EFFECT 0x80000000u /* a KhdaysG3dPreInfo's ordinal: an effect triangle's with its identity */

/* A triangle of a mod model's closed clip volume (runtime/mods/secondary model_link.h clip_volumes), both sides,
 * first in the drawing order: not drawn; a polygon not of such a model (not KHDAYS_G3D_CLIP_OWNER) is left out
 * where it lies between the nearest and the farthest of the volumes a pixel shows (docs/RENDERING.md). */
void khdays_g3d_clip_polygon(const KhdaysG3dClipVertex *v);
/* While on, the mod polygons sent are a clip volume's owner's (KHDAYS_G3D_CLIP_OWNER). */
void khdays_g3d_set_clip_owner(int on);

/* A screen-projected sequence in the 3D layer; its program is retained in the frame package.
 * The shader samples the atlas and blends each element against the scene at full alpha precision. */
void khdays_g3d_sequence_polygon(const KhdaysG3dClipVertex *v, int n, uint32_t attr, int32_t atlas, uint32_t program);

/* What runs as the game closes each 3D list (its SwapBuffers), before the list is put in its drawing order: the
 * port's polygons that belong to no model's draw of that list (runtime/mods/kh2_corridors.h's corridors closing
 * where their oval was, runtime/kh2_enemies/shell.h's enemies ending after their Days enemy is gone). Each hook
 * added once, run in the order added. */
typedef void (*KhdaysG3dSwapHook)(void);
void khdays_g3d_add_swap_hook(KhdaysG3dSwapHook hook);

/* For traces: `hook` hears of each polygon added to the list being built,
 * as it is added (NULL: none). */
typedef void (*KhdaysG3dPolygonHook)(const KhdaysG3dPolygon *polygon, const KhdaysG3dVertex *vertices);
void khdays_g3d_set_polygon_hook(KhdaysG3dPolygonHook hook);

#endif
