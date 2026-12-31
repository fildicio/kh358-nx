/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D (settings.ini raster2d = off|on|ab, docs/STUDY-2D-RASTER.md): the single-target 2D raster.
 *
 * A qualifying engine frame is DRAWN into the picture's image (nx.out[e], the image the compute compose writes)
 * instead of composed: every text BG layer tile and every sprite tile becomes one 8x8 record, in the DS's
 * back-to-front priority order; a compute pass (raster2d.comp.glsl) runs a thread a DS dot, which walks the records that
 * touch its 8x8 cell (khdays_r2d_bin's lists) from the front-most, fetches an indexed texel and its palette colour,
 * skips transparent texels, and applies WIN0/WIN1 per dot. "The front-most record with a texel" IS kd_compose's "topmost
 * shown thing" when nothing blends, so the picture is bit-identical to the compose's.
 *
 * What it takes (khdays_r2d_build's gate, every refusal counted under one reason, never a guess):
 *  - the one-screen split form (KDF_SPLIT), the layers shown, not forced blank, no widescreen; a 3D engine (BG0 = the 3D): when
 *    NOTHING of the 2D is behind the 3D and the backdrop is not a second target the picture leaves the 3D out (step 5: a dot
 *    with nothing in front is 0 whatever the 3D's alpha); with the 3D layer's words (khdays_r2d_build3d, step 6) layers, sprites and
 *    elements BEHIND the 3D and the backdrop as BLDCNT's second target are drawn too: the 3D's place in the order is a marker the
 *    dot's walk meets, and there the pixel is kd_split's K + F x X from the 3D's alpha and the thing behind it (KDF_FINE only);
 *  - elements (gfx/elements.h) are drawn in their slot, after the layer's tiles / the sprites of their priority, the
 *    topmost record last; the left-out map cells and sprites are not drawn. Only the ones that are the compose's own
 *    byte for byte: indexed images (any slot) or direct ones in a sprites' slot (opaque from half alpha), placed on
 *    whole DS pixels; an image of whole texels a DS pixel (or a BLOCKY image of whole blocks) is read a texel a pixel, any other (finer,
 *    magnified, odd ratio) by the nearest texel at each OUTPUT place as kd_element_texel does (the quad's k is 0; the shader walks
 *    such a dot once a place). A direct image in a LAYER's slot is drawn when
 *    KDF_FINE is on (8-bit colours), on a plain 2D engine, and only one layer's slot has them: its alpha is folded per dot as
 *    kd_element_layer_walk does (the elements over what is under them, the layer's own colour last), and a layer that lets
 *    what is under it show is mixed with the pixel without it as kd_pixel does (kd_through / kd_mix_split: the alpha byte then
 *    says how much of the 3D shows). A fractional place, a semi-transparent one, direct images in two layers' slots,
 *    over the 3D, or without KDF_FINE refuse the frame (khdays_r2d_element_causes counts which);
 *  - brighter / darker (BLDCNT's effect 2 / 3, EVY up to 16) are drawn: a pixel of a first-target layer, where the
 *    window lets the effects show (the mask's bit 5), is lifted by the shader itself (kd_brighten / kd_darken: on 5 bits,
 *    then kd_fine, or on 8 bits with KDF_FINE). The backdrop is never in this picture (kd_split gives 0 there), and the
 *    MASTER brightness is not either: the one-screen pass applies it (kd_split: "no master brightness"). A BLEND (effect 1) and a semi-transparent sprites' element need
 *    the thing under them, which the walk has: blend_tail takes the next record of another layer that shows (else the backdrop) and
 *    mixes as kd_compose does (kd_blend's 5-bit saturating arithmetic, kd_blend8 with KDF_FINE; EVA / EVB as the compose has them),
 *    without direct images in a layer's slot (else refused, "effect"). On a 3D engine (STEP 8, KHR2D_3D_BLEND) the thing under it can be
 *    the 3D: the 3D's marker is in the walk and the word is kd_split's K + F x X (else refused, "effect"). An EVY past 16 is drawn too (the compose's
 *    carry between channels, lift_acc). A mode-1 sprite (the OAM's own) still refuses (reason "sprite");
 *  - only KDK_TEXT layers of a power-of-two size, no mosaic;
 *  - only mode-0 (normal) sprites, not rotated/scaled, whose box is their size, in 8..64 multiples of 8;
 *  - no replaced (HD) tile under anything drawn (the HD map word of every drawn tile is read: a non-zero one refuses,
 *    the area-filtered HD texel is the compose's alone);
 *  - windows WIN0/WIN1 ARE taken (kd_mask's rule per dot); the sprite window (a mode-2 sprite) is not.
 * Everything else falls back to the compose for that frame; reuse2d's skip of unchanged frames is untouched (the raster
 * only replaces a compose that was going to run).
 *
 * Design for later (NOT built): the 2D target's own resolution -- the pass is at the picture's current size
 * (W*scale x H*scale); a separate size would need only the scale word (the shader works in DS dots).
 *
 * Plain C: shared by the Switch code and tools/tests/raster2d_test.c, which proves it against compose_host.c. */
#ifndef KHDAYS_RASTER2D_DRAW_H
#define KHDAYS_RASTER2D_DRAW_H

#include <stddef.h>
#include <stdint.h>

/* One quad: an 8x8 tile of a layer or a sprite, 16 bytes (one uvec4 in the shader's buffer).
 *  sx, sy  the tile's top-left in DS dots, plus KHR2D_BIAS (so it is unsigned): the quad is culled before it is made
 *          unless it touches the 256x192 screen, so both fit 0..263 + 8;
 *  at      the tile's character byte address, already masked to its memory;
 *  flags   bit 0 256 colours, 1 h-flip, 2 v-flip, 3 sprite memory, bits 4-5 palette mode (0 direct, 1 BG extended,
 *          2 sprite extended), bits 6-8 the layer bit the windows test (0-3 the BG, 4 the sprites), bits 9-31 the
 *          palette parameter (direct: the first 16-bit palette entry; extended: the byte offset of the bank). */
#define KHR2D_BIAS 8u
#define KHR2D_F_256 0x1u
#define KHR2D_F_HFLIP 0x2u
#define KHR2D_F_VFLIP 0x4u
#define KHR2D_F_OBJ 0x8u
#define KHR2D_PM_SHIFT 4
#define KHR2D_PM_DIRECT 0u
#define KHR2D_PM_BGEXT 1u
#define KHR2D_PM_OBJEXT 2u
#define KHR2D_PM_ELEMENT 3u
#define KHR2D_LAYER_SHIFT 6
#define KHR2D_PARAM_SHIFT 9
/* An ELEMENT quad (palette mode 3) is an 8x8 piece of an element's box instead: bit 3 says its slot is the sprites',
 *  bits 6-8 are the layer bit as above, bits 9-20 the record's index, bits 21-23 the layer's extended palette slot,
 *  bits 24-31 the texels a DS pixel (1 = one, more = a BLOCKY image's blocks); `at' is the piece's place inside the box in
 *  DS pixels, x | y << 16. The record itself (box, image, texel size) is read from the description at KHR2D_EL_AT. */
#define KHR2D_EL_INDEX_SHIFT 9
#define KHR2D_EL_EXT_SHIFT 21
#define KHR2D_EL_K_SHIFT 24
#define KHR2D_EL_MARKER 0xfffu /* the element index of the 3D layer's MARKER quads (see khdays_r2d_build3d) */
#define KHR2D_EL_AT 256u /* the records' first word after the description's palette (compose.h KD_ELEMENT) */
#define KHR2D_MAX_ELEMENTS 1024u /* the port's own table (compose2d_deko3d.c write_desc) */
typedef struct KhR2dInstance {
    uint32_t sx, sy, at, flags;
} KhR2dInstance;

/* The most quads one engine frame can need: four layers of 33 x 25 tiles, and 128 sprites of up to 8 x 8 tiles twice
 * (the vertical wrap's second copy). khdays_r2d_build checks every write against `cap` anyway. */
#define KHR2D_MAX_INSTANCES (4u * 33u * 25u + 128u * 64u * 2u)
_Static_assert(KHR2D_MAX_INSTANCES == 19684u, "the instance room the Switch's block is sized for");

/* The compute pass's cell lists (raster2d.comp.glsl): the screen is 32 x 24 cells of 8 x 8 DS dots; each cell lists, in draw
 * order, the instances whose 8 x 8 box touches it. `bins' is KHR2D_BIN_WORDS words: cell c = y * 32 + x has its first list
 * word's index at bins[2c] (counted from the block's start) and its length at bins[2c + 1]; the lists follow the 768
 * headers. The worst case is 4 cells an instance (an instance straddles at most four). */
#define KHR2D_CELLS_X 32u
#define KHR2D_CELLS_Y 24u
#define KHR2D_CELLS (KHR2D_CELLS_X * KHR2D_CELLS_Y)
#define KHR2D_BIN_HEAD (2u * KHR2D_CELLS)
#define KHR2D_BIN_WORDS (KHR2D_BIN_HEAD + 4u * KHR2D_MAX_INSTANCES)
_Static_assert(KHR2D_CELLS == 768u, "768 cell headers");

/* Bins `n' instances (draw order) into `bins'; returns the words used (the headers and the lists: bins[0 .. return)),
 * never more than KHR2D_BIN_WORDS. Cells outside the screen get nothing. */
uint32_t khdays_r2d_bin(const KhR2dInstance *inst, int n, uint32_t *bins);
/* The byte sizes the emitter hands deko3d for a frame of n records whose lists took bin_words words: *records_bytes the
 * records' room (never 0: an empty frame still binds a valid buffer), *bind_bytes the storage buffer's size (the room up to
 * bin_at_bytes, then the lists), *copy_bytes the lists' copy. Returns 0 when any is 0 or out of range (the emitter then
 * refuses the frame: the compose draws it). An empty frame (n == 0) is valid: the cell headers are KHR2D_BIN_HEAD words. */
int khdays_r2d_extents(int n, uint32_t bin_words, uint32_t bin_at_bytes, uint32_t *records_bytes, uint32_t *bind_bytes,
                       uint32_t *copy_bytes);

/* The shader's uniform page (std140), words: [0] bg mask, [1] sprite memory mask, [2] the palette's first
 * word in the description, [3] the windows' enable bits (KDF_WIN_ON), [4] WININ, [5] WINOUT, [6] WIN0X, [7] WIN1X,
 * [8..19] the windows' line bits (KD_WINY: window 0's six words, window 1's six), [20] the brightness effect (0 for none:
 * bits 0-5 the first targets, 8-9 the effect 2 brighter / 3 darker, 16-20 EVY, bit 24 the 8-bit arithmetic of KDF_FINE; bit 25: a blend frame, blend_tail runs for the first thing that shows),
 * [21] the description's and [22] the HD buffer's words the reads stay under, [23] the BLEND word (KD_BLEND, for the 3D's marker). The Switch's emitter adds one more
 * uvec4 (raster2d_deko3d.c): [24] the picture's scale, [25] the word where the cell lists start in the records' buffer. */
#define KHR2D_PARAM_WORDS 24u

/* The five areas the shader reads out of the compose's `fixed' block, which it binds ONCE as a single storage buffer (one base
 * address; 14 / 20 Dec: reads through five separate bindings of the same block faulted with the address's high half lost).
 * `at' is each area's byte offset in the block, `bytes' its size; both multiples of 4. Order: description, layers' memory,
 * sprites' memory, layers' extended palettes, sprites' extended palettes. */
enum { KHR2D_AREA_DESC = 0, KHR2D_AREA_BG, KHR2D_AREA_OBJ, KHR2D_AREA_BGEXT, KHR2D_AREA_OBJEXT, KHR2D_AREA_L3D, KHR2D_AREAS };
/* The sixth area is the 3D layer's 256 x 192 words (KHR2D_L3D_WORDS: alpha in bits 24-28, the moved bit 29: the compose's own
 * layer3d, source3d 1), which only engine A has; a size of 0 says "no 3D words": a 3D engine with 2D behind its 3D falls back. */
#define KHR2D_L3D_WORDS (256u * 192u)
typedef struct KhR2dAreas {
    uint32_t at[KHR2D_AREAS];
    uint32_t bytes[KHR2D_AREAS];
} KhR2dAreas;
/* The page's words 28..: [28 + k] the area k's word offset in the block, [33 + k] its size in words (the shader reads
 * fixed[off + min(i, size - 1)], 0 when the size is 0). The page is KHR2D_PAGE_WORDS long (words 24, 25: scale and the lists' start). */
#define KHR2D_AREA_AT 28u
#define KHR2D_PAGE_WORDS 40u
/* Writes the page's area words; returns 0 (nothing written) when an area is not 4-aligned or lies past `block_bytes'. */
/* v / 255 for v < 65535 without a division (uam's integer division is an estimate): the shader's div255, the same words */
static inline uint32_t khdays_r2d_div255(uint32_t v)
{
    return (v + 1u + (v >> 8)) >> 8;
}
int khdays_r2d_areas(const KhR2dAreas *areas, uint32_t block_bytes, uint32_t page[KHR2D_PAGE_WORDS]);

/* Why a frame falls back (the log's reasons, in this order). */
enum KhR2dReason {
    KHR2D_FB_ENGINE = 0, /* not the split form / not layers shown / a 3D engine / widescreen */
    KHR2D_FB_ELEMENTS,
    KHR2D_FB_EFFECT,   /* a blend or a semi-transparent element with a direct image in a layer's slot, or (without KHR2D_3D_BLEND) on a 3D engine */
    KHR2D_FB_LAYER,    /* a layer that is not a plain text layer (affine, bitmap, 3D), a mosaic, an odd size */
    KHR2D_FB_SPRITE,   /* a sprite that is not mode 0 / rotated / odd box / the sprite window */
    KHR2D_FB_HD,       /* a replaced tile under something drawn; an element's image BC-packed or past the HD buffer */
    KHR2D_FB_BOUNDS,   /* the memory, the records or the instance room is too small for what the frame names */
    KHR2D_FB_SCREEN,   /* a screen the compose keeps (raster2d_skip_screens): the Moogle shop, Mission Mode's camp */
    KHR2D_FB_KINDS
};
_Static_assert(KHR2D_FB_KINDS == 8u, "the 300-frame log line prints eight reasons");

/* Screens the old compose draws (hardware: the raster faults the GPU in the Moogle shop and leaves text fragments in the
 * mission lists). ov026 the Moogle shop; ov025 the story's camp menu with its Holo-Missions list (RUNTIME_MAP.md:2740);
 * ov008 Mission Mode's camp, whose screen 1 is the mission list (RUNTIME_MAP.md:4195). */
#define KHR2D_SKIP_OVERLAYS {26, 25, 8}
#define KHR2D_CAMP_OVERLAY 25
/* Whether the raster refuses every engine now: `on` (the setting) and one of the overlays loaded (loaded(id) != 0). `camp`
 * (raster2d_camp): the story's camp menu is the raster's. It was refused on 21 Dec for text left behind, hours before the
 * wrong-place pixels were found (check-dksh-imad.py); on 24 Dec it drew the camp and its lists right on the Switch (1186
 * engine frames, none refused, 1.3-1.9 ms against the compose's 26). The shop's overlay beside it still refuses. */
static inline int khdays_r2d_screen_refused(int on, int camp, int (*loaded)(int))
{
    static const int ids[] = KHR2D_SKIP_OVERLAYS;
#ifdef KH_R2S_SABOTAGE
    on = 0;
#endif
    if (!on) {
        return 0;
    }
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
        if (loaded(ids[i]) && !(camp && ids[i] == KHR2D_CAMP_OVERLAY)) {
            return 1;
        }
    }
    return 0;
}
/* raster2d_lists (off): whether the raster may draw the castle's scene (19: the world and mission selection), refused
 * with the lists above since 21 Dec for text left behind there. Never with the Moogle shop's overlay loaded: the raster
 * faulted the GPU there. */
static inline int khdays_r2d_lists(int on, uint32_t scene, int (*loaded)(int))
{
    return on && scene == 19u && !loaded(26);
}
extern const char *const khdays_r2d_reason_name[KHR2D_FB_KINDS];

/* The "engine" reason's causes, one bit each (step 5's census: which of them the real frames hit). */
enum KhR2dEngineCause {
    KHR2D_EC_3D = 0, /* BG0 is the 3D (3D and 2D on one screen) */
    KHR2D_EC_NOSPLIT,
    KHR2D_EC_DISPLAY, /* not the layers' display mode */
    KHR2D_EC_BLANK,   /* forced blank */
    KHR2D_EC_WIDE,
    KHR2D_EC_KINDS
};
extern const char *const khdays_r2d_engine_cause_name[KHR2D_EC_KINDS];
/* The causes `desc' has (bit KHR2D_EC_*); 0 when the engine itself is drawable. The gate's own test. `l3d_ok' (khdays_r2d_engine_causes3d):
 * the 3D layer's words are given (KHR2D_AREA_L3D, khdays_r2d_dot's `l3d'), so 2D BEHIND the 3D, and the backdrop as BLDCNT's second
 * target, are taken (STEP 6: the picture is then K + F x X per dot as kd_split makes it, from the 3D's alpha); without them
 * (khdays_r2d_engine_causes) any 3D engine with something behind its 3D, or with the backdrop a second target, is a cause. A frame
 * with 2D behind the 3D needs KDF_FINE (the 8-bit arithmetic). */
uint32_t khdays_r2d_engine_causes(const uint32_t *desc);
uint32_t khdays_r2d_engine_causes3d(const uint32_t *desc, int l3d_ok);

/* The "elements" census (a frame's elements, counted by what is wrong with each, one bit each; the Switch prints them with the
 * 300-frame line): FRACTION a place or size that is not whole DS pixels, FINER (no longer a cause: such an image is read by its output place), NOFINE a direct image without KDF_FINE (its colours are cut to 5 bits), SEMI a semi-transparent sprites'
 * element, ORDER sprites' elements out of priority order, BC an image the HD buffer's view cannot give (BC blocks, past the end),
 * DIRECT3D a direct image in a layer's slot on a 3D engine, DIRECT2 direct images in the slots of two layers. */
enum KhR2dElementCause {
    KHR2D_XC_FRACTION = 0,
    KHR2D_XC_FINER,
    KHR2D_XC_NOFINE,
    KHR2D_XC_SEMI,
    KHR2D_XC_ORDER,
    KHR2D_XC_BC,
    KHR2D_XC_DIRECT3D,
    KHR2D_XC_DIRECT2,
    KHR2D_XC_KINDS
};
extern const char *const khdays_r2d_element_cause_name[KHR2D_XC_KINDS];
/* The causes (bit KHR2D_XC_*) of `desc's elements; 0 when every element the frame shows is one the raster makes. `hd' / `hd_words'
 * as for khdays_r2d_build. */
uint32_t khdays_r2d_element_causes(const uint32_t *desc, const uint32_t *hd, size_t hd_words);

/* Builds the engine's quads into `out' (room for `cap'), and the shader's `params' (KHR2D_PARAM_WORDS words).
 * `desc' is the engine's description words as the compose reads them; `bg' / `obj' the engine's layer and sprite
 * memories WITH their HD maps past the pages (bg_bytes / obj_bytes long); `hd' the HD buffer's CPU view (hd_words
 * words, NULL when there is none: then any element with texels falls back). Returns the quad count (> 0 or 0 for a
 * frame that draws nothing but the backdrop), or -(reason + 1) when the frame falls back; nothing past `cap'
 * instances is ever written and nothing past bg_bytes / obj_bytes is ever read. */
int khdays_r2d_build(const uint32_t *desc, const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                     const uint32_t *hd, size_t hd_words, KhR2dInstance *out, uint32_t cap, uint32_t params[KHR2D_PARAM_WORDS]);
/* The same with the 3D layer's words available (`l3d_ok'): a 3D engine whose 3D has 2D behind it or the backdrop as a second target
 * is drawn too -- the 3D's place in the draw order is a MARKER (768 quads, one a cell, element index KHR2D_EL_MARKER, layer 0) the
 * dot's walk meets where the 3D layer would be: there the picture is what kd_split makes of the 3D's alpha and the next thing
 * behind (khdays_r2d_dot's `l3d'). `l3d_ok' is KHR2D_3D_* bits: BLEND (with WORDS) also takes a BLEND or a semi-transparent sprites'
 * element on a 3D engine (STEP 8), where the marker is always drawn: the 3D can be the second thing of any blend. */
#define KHR2D_3D_WORDS 1
#define KHR2D_3D_BLEND 2
/* STEP 9 (raster2d_gather): the frames the front-to-back walk cannot make are taken too -- a replaced (HD) tile of a layer or a sprite,
 * direct images in a layer's slot over the 3D, in two layers' slots, or with a blend. params[20] then has KHR2D_PARAM_GATHER: the dot is
 * made by gathering each layer's colour in one walk and running kd_pixel's own arithmetic on them (khdays_r2d_gather, its shader
 * raster2d_gather.comp.glsl). On a 3D engine it needs WORDS. The other frames keep the first walk and its shader. */
#define KHR2D_GATHER 4
#define KHR2D_PARAM_GATHER (1u << 26)
/* In a gather's frame only the cells that need it take its (slower) shader: the ones with a replaced tile or a direct image in a layer's
 * slot, marked in their list's count word (khdays_r2d_mark_cells); raster2d.comp draws the others. A work group is one cell: each shader
 * leaves the other's at once. KHR2D_PARAM_ALL: every cell (a blend on a 3D engine without KHR2D_3D_BLEND). */
#define KHR2D_PARAM_ALL (1u << 27)
#define KHR2D_CELL_GATHER 0x80000000u
#define KHR2D_CELL_COUNT 0x7fffffffu
/* a tile quad's `at' above the memories' addresses (both walks mask them off): a sprite's priority, and "a replaced tile" */
#define KHR2D_AT_PRIO_SHIFT 28
#define KHR2D_AT_HD 0x80000000u
#define KHR2D_HD_MAX_SCALE 16u /* a sheet's texels a DS pixel the sampler takes (its loops stay short) */
/* Every reason `desc' would be refused for, not only the first (bit KHR2D_FB_*: ENGINE, ELEMENTS, LAYER, SPRITE, HD for an element's
 * image; not BOUNDS, nor the map's tiles). */
uint32_t khdays_r2d_blockers(const uint32_t *desc, int l3d_ok, const uint32_t *hd, size_t hd_words);
int khdays_r2d_build3d(const uint32_t *desc, const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                       const uint32_t *hd, size_t hd_words, int l3d_ok, KhR2dInstance *out, uint32_t cap,
                       uint32_t params[KHR2D_PARAM_WORDS]);

/* The compute pass's thread in C (raster2d.comp.glsl's main, line for line): the DS dot (dot_x, dot_y)'s word out of the cell's
 * list `list' (`count' indexes into `inst', draw order, as khdays_r2d_bin makes it), walked from the last: the first record that
 * shows a texel wins -- and a direct image in a LAYER's slot (its alpha: a texel under it, or the layers and sprites under the layer)
 * is folded as kd_element_layer_walk and kd_pixel's kd_through / kd_mix_split do. Else the word khdays_r2d_shade gives. */
uint32_t khdays_r2d_dot(const KhR2dInstance *inst, const uint32_t *list, uint32_t count, int dot_x, int dot_y,
                        const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, const uint8_t *bg, const uint8_t *obj,
                        const uint8_t *bgext, const uint8_t *objext, const uint32_t *hd, const uint32_t *l3d);

/* The output place the next dot walks are for (the shader's place_x / place_y inside the dot, `scale' the picture's): the compose
 * composes each output pixel at its place, and an element whose image is not a whole number of texels a DS pixel (its quad's k is 0:
 * a finer image, a non-integer ratio, a magnified one) reads the texel nearest that place (kd_element_texel). khdays_r2d_place_dep
 * is 1 when a walk since the place was set reached such an element inside its box: only then can the dot's other places differ, and
 * the caller (the shader's main) walks the dot once a place. khdays_r2d_dot is the place (0, 0) of scale 1 until this is called. */
void khdays_r2d_set_place(uint32_t scale, uint32_t place_x, uint32_t place_y);
int khdays_r2d_place_dep(void);

/* The per-dot stage's twin in C (raster2d.comp.glsl's shade_record, line for line): the instance's texel at its in-tile texel
 * (tx, ty), at the DS dot (dot_x, dot_y), or 0 where the dot shows nothing of this record. Else the byte-colour word the
 * shader writes: R | G << 8 | B << 16 | 1 << 24 (the split form's alpha byte of a shown pixel). `pal' the
 * description's palette words (KHDAYS_DESC_WORDS in), `bgext' / `objext' the extended palettes, `hd' the HD buffer the
 * elements' images sit in (gpu_hd.c's layout: the first texel's slot at image * 4, hd_rgb16's format 1 decoded). */
uint32_t khdays_r2d_shade(const KhR2dInstance *in, int tx, int ty, int dot_x, int dot_y, const uint32_t params[KHR2D_PARAM_WORDS],
                          const uint32_t *desc, const uint8_t *bg, const uint8_t *obj, const uint8_t *bgext,
                          const uint8_t *objext, const uint32_t *hd);

/* After khdays_r2d_bin, a gather's frame (params[20] KHR2D_PARAM_GATHER): marks the cells its shader draws; how many */
uint32_t khdays_r2d_mark_cells(const KhR2dInstance *inst, int n, const uint32_t *desc, const uint32_t params[KHR2D_PARAM_WORDS], uint32_t *bins);

/* gpu2d_empty's summaries (hd_empty.h): the word of the HD buffer where the table of them starts, a word a picture (0: none, the
 * default): an element's piece whose texels are all clear makes no quad then. */
void khdays_r2d_set_empty(uint32_t sums_at);

/* PICDIRTY: what each 8x8 cell of an engine's picture is made from, as one 64-bit signature a cell: two frames drawn by the raster whose
 * cell has the same signature have the same pixels there. So the one-screen picture (pic_overlay.h's ring) is told which cells a frame
 * changed instead of "the whole screen". Every input the two shaders read is in it; what is not placed is in every cell's (too much
 * drawn again, never too little). The memories may be the package's own copies (cached), not the GPU's block. */
typedef struct KhR2dCellInput {
    const KhR2dInstance *inst;
    int n;
    const uint32_t *bins; /* khdays_r2d_bin's, after khdays_r2d_mark_cells */
    const uint32_t *desc, *params;
    uint32_t scale;
    const uint8_t *bg, *obj;           /* the pages: the masks' + 1 bytes */
    const uint32_t *bg_map, *obj_map;  /* the HD tiles' maps, a word per 32 bytes of the pages */
    const uint8_t *bgext, *objext;     /* 32 KB, 8 KB */
    const uint32_t *hd;                /* the HD buffer, hd_words long (NULL: none) */
    size_t hd_words;
    const uint32_t *l3d;               /* the 3D layer's 256 x 192 words (NULL: none) */
    uint32_t (*fills)(uint32_t id);    /* a picture's fills: moves whenever its texels do */
} KhR2dCellInput;
void khdays_r2d_cell_sigs(const KhR2dCellInput *in, uint64_t sig[KHR2D_CELLS]);
/* raster2d_keep: the cells whose signature is the one the engine's image was last drawn from (`was') keep their pixels: their list word
 * becomes KHR2D_CELL_KEPT, which both shaders leave alone. The cells of row `refresh' (0-23) are drawn all the same, a row a frame, so
 * nothing wrong can stay. After khdays_r2d_cell_sigs, which reads the words. left[0] / left[1]: the cells raster2d.comp / the gather still
 * draws. Returns the kept. */
#define KHR2D_CELL_KEPT 0xffffffffu
uint32_t khdays_r2d_keep_cells(uint32_t *bins, const uint64_t *was, const uint64_t *now, uint32_t refresh, uint32_t left[2]);
/* The quads drawn over the picture afterwards (records of `words' words, the first four their box as floats): each goes into the cells it
 * can touch, with keys[k] (its picture's identity and fills) and `common' (the palettes). A box that is not finite: every cell. */
void khdays_r2d_quad_sigs(const uint32_t *quads, uint32_t n, uint32_t words, const uint64_t *keys, uint64_t common, uint64_t sig[KHR2D_CELLS]);

#endif /* KHDAYS_RASTER2D_DRAW_H */
