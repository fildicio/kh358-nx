/* quads2d_plan — gpu2d_quads' pure decisions (settings.ini `gpu2d_quads = off|on|ab`), plain C so
 * tools/tests/quads2d_test.c checks them on the host (pic_fast.h's pattern).
 *
 * gpu2d_quads: a frame's 2D composed as TEXTURED QUADS through the GPU rasterizer (the gl2d
 * raster backend, docs/SWITCHGL_MIGRATION.md: one quad a BG layer, one a sprite, one an element;
 * the DS tiles, palettes and HD replacement images read by the fragment stages) instead of the
 * per-pixel compute walk of the DS 2D engine (port/gfx/compose.h's kd_pixel).
 *   off: the per-pixel compose (the fallback; must give the same picture),
 *   on:  the quads path every frame its coverage allows (khdays_quads2d_can),
 *   ab:  the two in turn every KHDAYS_QUADS_TURN frames, each timed in the gpu2d: log line.
 *
 * Build on the host with the test; no GPU, no game code. The sabotage build (-DQUADS2D_SABOTAGE)
 * corrupts each decision below in a way the test must catch -- see its header comment. */
#ifndef KHDAYS_QUADS2D_PLAN_H
#define KHDAYS_QUADS2D_PLAN_H

#include <stdint.h>

#include "../../gfx/frame.h" /* the desc's own words: the coverage rule's layer kinds */
#include "lever.h"           /* the ab levers' one turn helper: the off|on|ab truth table and turns */

#define KHDAYS_QUADS_TURN 300 /* ab: composes (frames) a turn */

/* gpu2d_quads' way for this frame: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). `ready`: the
 * backend opened (khdays_gl2d_compose's own open failure falls back per frame regardless). */
static inline int khdays_quads2d_active(int setting, int turn, int ready)
{
#ifdef QUADS2D_SABOTAGE
    /* sabotage 1: ab never leaves the quads path (the turn tests must catch it) */
    (void)turn;
    return ready && setting != 0;
#else
    return ready && khdays_lever_active(setting, turn);
#endif
}

/* The turn after `composes` composes of this one: it flips every KHDAYS_QUADS_TURN (compose2d_
 * deko3d.c's lever_turn flips on the same boundary, every 300 composes). */
static inline int khdays_quads2d_next_turn(int turn, uint32_t composes)
{
    return khdays_lever_next_turn(turn, composes, KHDAYS_QUADS_TURN);
}

/* gpu2d_pics (settings.ini `gpu2d_pics = off|on|ab`, default off): whether a one-screen KES_PICTURE
 * HUD picture's frame may enter the raster path at all. The quarantine (off) keeps those frames on
 * the per-pixel compose; `on` lifts it entirely; `ab` lifts it in the quads path's own turn only
 * (khdays_quads2d_active's turn bit), so a field run can A/B the same scenes with and without the
 * pictures on the raster path. The flag exists so the acceptance is one lever away once the
 * raster path's hardware proof (PICS_REPORT.md, Gate 5) is in -- until then the default stands. */
static inline int khdays_quads2d_pics(int setting, int turn)
{
#ifdef QUADS2D_SABOTAGE
    /* sabotage 5: ab never keeps the pictures out (the gate's turn tests must catch it: a
     * quarantined frame would reach the raster path on the off turn) */
    (void)turn;
    return setting != 0;
#else
    return khdays_lever_active(setting, turn);
#endif
}

/* Whether the quads path (khdays_gl2d_compose) can take this engine's frame: every layer's kind
 * one the programs draw (NONE, TEXT, the affine and bitmap ones, the 3D -- the stack reads the
 * 3D's own image), at most 128 elements (render2d.c's stream room), 2D at 4x or less (the
 * targets' memory), and no one-screen KES_PICTURE HUD picture (unless gpu2d_pics lets it in).
 * 0: the frame stays on the per-pixel compose -- the same picture, more work.
 *
 * `picture`: some element carries KES_PICTURE (gfx/elements.h) -- the one-screen HUD pictures
 * (minimap, mission panel, portraits, labels: ui/minimap.cpp, kh2_mission_panel.cpp, kh2_*_hud.cpp),
 * which the per-pixel compose routes to the picture pass (compose.h's kd_element_texel returns 0
 * for them under KDF_SPLIT). On the raster path these frames turn out wrong on hardware (the 9 Dec
 * corruption: white/striped panels, a wrong-scale map sprite, labels at the wrong place) -- the
 * raster path is the project's unproven one (QUADS2D_REPORT.md Risk 1 owes its hardware proof) and
 * this was its first field run. `pics_ok`: khdays_quads2d_pics' verdict (gpu2d_pics's gate). With
 * it 0 the frame stays on the per-pixel compose until the defect is fixed and proven -- the
 * fallback is complete, the same picture (the compute path renders them correctly). */
static inline int khdays_quads2d_can(const uint32_t *desc, uint32_t elements, uint32_t scale,
                                     int picture, int pics_ok)
{
#ifdef QUADS2D_SABOTAGE
    /* sabotage 2: a layer kind the programs do not draw is let through, and the one-screen
     * picture's frame is let through too (the coverage fuzz + the picture cases must catch both:
     * compose2d would hand the raster path a frame it cannot compose) */
    if (elements > 128u || scale > 4u) {
        return 0;
    }
    (void)desc;
    (void)picture;
    (void)pics_ok;
    return 1;
#else
    if (picture && !pics_ok) {
        return 0; /* a one-screen HUD picture mis-renders on the raster path: per-pixel instead */
    }
    if (elements > 128u) {
        return 0;
    }
    if (scale > 4u) {
        return 0;
    }
    for (int b = 0; b < 4; ++b) {
        const uint32_t kind = desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND] & 0xffu;
        if (kind > KDK_3D) {
            return 0;
        }
    }
    return 1;
#endif
}

/* Whether an element is drawn at all: a place with no size never shows (and its corner uv would
 * divide by zero in the stream), and an element whose image is NOT in the HD buffer -- write_desc
 * zeroes its iw/ih when khdays_hd_nx_holds refuses it -- draws transparent, never another image's
 * texels: the per-pixel walk's own fallback (compose.h's kd_element_texel: "drawn transparent,
 * not another's"). render2d.c keeps such elements out of the quad stream; the .dksh's fragment
 * guards the same rule itself (gl2d_elements.frag's iw == 0 discard). */
static inline int khdays_quads2d_element_shown(uint32_t iw, uint32_t ih, float ew, float eh)
{
#ifdef QUADS2D_SABOTAGE
    /* sabotage 3: the fallback rule inverted -- keeps exactly the elements that must draw
     * transparent (unheld images) and drops the shown ones (part 3's fuzz must catch it; part
     * 4's quads count too) */
    return iw == 0u && ih == 0u && ew > 0.0f && eh > 0.0f;
#else
    return iw != 0u && ih != 0u && ew > 0.0f && eh > 0.0f;
#endif
}

#endif /* KHDAYS_QUADS2D_PLAN_H */
