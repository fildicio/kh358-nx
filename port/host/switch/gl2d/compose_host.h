/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* compose_host — the current emulator on the host (docs/SWITCHGL_MIGRATION.md, Step 0).
 *
 * compose.h is shared C/HLSL; this instantiates it exactly as the Switch's compose2d.hlsl
 * runs its PASS_EACH (hd_2d_once off: every output pixel composed fresh, no dots pass): the
 * per-engine memory bindings compose2d_deko3d.c binds (the nine areas at their own offsets,
 * the VRAM area at the shown bank's +0x8000 step, the HD tiles' maps past each area's pages,
 * the palette inside the description, the HD texels' own buffer), the 3D read once per dot
 * (source3d 1: engine A's 256-wide layer3d), the rows bits, the echo corner and the three
 * output forms. The offline gates diff THIS against a captured out.bmp (Gate 0 proves the
 * pair), and the new GL path against this (gates 1-4): the emulator is the reference.
 *
 * Build on the host (no game code, no GPU):
 *   cc -std=c11 -O2 -ffp-contract=off -I port -c port/host/switch/gl2d/compose_host.c
 */

#ifndef KHDAYS_COMPOSE_HOST_H
#define KHDAYS_COMPOSE_HOST_H

#include <stdint.h>

/* The 2D memory exactly as the GPU read it (the dump files' own bytes; each area at the
 * offset compose2d_deko3d.c's area table gives it inside mem.bin). */
typedef struct khdays_compose_host_memory {
    const uint8_t *bg;      /* the engine's layers: its pages, then its HD tiles' map */
    const uint8_t *obj;     /* the engine's sprites, then theirs */
    const uint8_t *bgext;   /* the engine's extended layer palettes */
    const uint8_t *objext;  /* the engine's extended sprite palettes */
    const uint8_t *vram;    /* the bank a VRAM display shows, already at its bank offset */
    const uint32_t *hd;     /* the HD tiles and the elements' images (hd.bin), or NULL */
    const uint32_t *layer3d; /* 256 x 192 (source3d 1), or NULL: the compose sees no 3D */
} khdays_compose_host_memory;

/* The params page the compose read (the first 32 words of dumpNNN-params.bin's engine page;
 * the `part' word is the last). scale is params[0], source3d params[3]. */

/* Compose engine `desc' into `out' (256*scale x 192*scale RGBA8 bytes, rows top-down) as the
 * GPU's PASS_EACH does. params: the engine's 32-word page. Returns 0 on success, or names
 * the protocol violation the frame was captured under (the harness refuses what it cannot
 * model):
 *  1 the dots passes (hd_2d_once was on -- its output depends on the frame history)
 *  2 the band form (hd_2d_bands was on)
 * -1 the params page is not the compose's own (or a wide target: Step 4's problem)
 */
int khdays_gfx_compose_host(const uint32_t *desc, const khdays_compose_host_memory *memory,
                            uint8_t *out, const uint32_t *params);

/* The emulator's own layer b at the DS dot (x, row), the output pixel's place inside it
 * (fx, fy of the N x N) -- the Step 1+ offline gates' reference side: the GL path is diffed
 * against this. Negative: the params page is not the compose's own; 1: a capture the
 * compose itself would refuse. Otherwise the layer's colour as kd_layer gives it. */
int khdays_gfx_compose_host_layer(const uint32_t *desc, const khdays_compose_host_memory *memory,
                                 const uint32_t *params, int b, int x, int row, uint32_t fx,
                                 uint32_t fy);

/* A debug mirror of kd_text's own first steps, for the gates' LAYER_DIFF_TRACE: prints the
 * emulator's own reads (the map entry, the tile, the chars offset, the HD word, the left-out
 * bit) beside the evaluator's. Not part of the compose. */
void khdays_gfx_compose_host_text_trace(const uint32_t *desc,
                                        const khdays_compose_host_memory *memory,
                                        const uint32_t *params, int b, int x, int row, uint32_t fx,
                                        uint32_t fy);

/* The emulator's own sprites at the DS dot (x, row) with the output pixel's place inside it
 * (fx, fy of the N x N) -- the Step 2 gate's reference side: the GL sprite path is diffed
 * against this, kd_sprites' own answer. out[0] the colour (KD_OPAQUE | BGR555, or KD_HD |
 * RGB888), out[1] the priority, out[2] the mode, out[3] the window bit. Returns as
 * khdays_gfx_compose_host_layer does. */
int khdays_gfx_compose_host_sprites(const uint32_t *desc, const khdays_compose_host_memory *memory,
                                    const uint32_t *params, int x, int row, uint32_t fx,
                                    uint32_t fy, uint32_t out[4]);

/* The emulator's own whole pixel (the Step 4 gate's reference side): kd_pixel's own answer
 * at the dot (x, row) with the output pixel's place inside it -- everything the stack
 * assembly makes of the layers, sprites, elements, windows, blend, brightness, the split
 * form and the 3D. *out the raw kd_pixel value (the store forms are the frame gate's own
 * business); returns 0 judged, -1 the params page is not the compose's own, 1 a capture the
 * compose would refuse. */
int khdays_gfx_compose_host_pixel(const uint32_t *desc, const khdays_compose_host_memory *memory,
                                  const uint32_t *params, int x, int row, uint32_t fx, uint32_t fy,
                                  uint32_t *out);

/* The emulator's own element fold (the Step 3 gate's reference side): layer b's colour with
 * the elements that take its slot, kd_element_layer's own answer over the base the caller
 * feeds (the same base the GL fold gets, so the diff isolates the fold alone, whatever the
 * layer kind -- the 3D's included). *out the folded colour; returns 0 judged, -1 the params
 * page is not the compose's own, 1 a capture the compose would refuse (the answer's KD_HD
 * bit makes a bare int return ambiguous). */
int khdays_gfx_compose_host_element_fold(const uint32_t *desc, const khdays_compose_host_memory *memory,
                                         const uint32_t *params, int b, int x, int row,
                                         uint32_t fx, uint32_t fy, uint32_t base, uint32_t *out);

/* The emulator's own sprites-slot fold: kd_element_sprites' answer over the sprite base the
 * caller feeds. out[0..3] the colour/prio/mode/window. Returns as the layer fold does. */
int khdays_gfx_compose_host_element_sprites_fold(const uint32_t *desc,
                                                 const khdays_compose_host_memory *memory,
                                                 const uint32_t *params, int x, int row,
                                                 uint32_t fx, uint32_t fy,
                                                 const uint32_t base[4], uint32_t out[4]);

#endif /* KHDAYS_COMPOSE_HOST_H */
