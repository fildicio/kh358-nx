/* The DS's 3D rendering engine in software (GBATEK, "DS 3D Video"): it draws a polygon list of the
 * port's geometry (gfx/g3d.h) into engine A's BG0 as the DS does, the reference the GPU renderer is
 * checked against; nothing of the game runs through it. Where GBATEK leaves the arithmetic open the
 * choice is marked: close to the hardware, not bit-exact. */
#ifndef KHDAYS_GPU3D_H
#define KHDAYS_GPU3D_H

#include "vram_map.h"
#include "../gfx/g3d.h"

#include <stdint.h>

/* A drawing's own target and state, so one can run on each thread (the game's
 * and the window's in the one-screen picture). `width` is the target's width in
 * pixels: 256 the DS's, wider in widescreen -- even, at most 768 as the 2D
 * engine's widescreen (gpu2d.h KHDAYS_GPU2D_MAX_COLUMNS) -- the geometry's
 * widened clip (gfx/g3d.h khdays_g3d_set_widen) covering it; its height the
 * DS's 192. NULL when the memory cannot be had. */
typedef struct KhdaysGpu3d KhdaysGpu3d;
KhdaysGpu3d *khdays_gpu3d_open(int width);
void khdays_gpu3d_close(KhdaysGpu3d *gpu);

/* `breathe` called every few polygons of `gpu`'s drawings (NULL, as opened: never): a background thread's turn to
 * let its equals run. */
void khdays_gpu3d_breathe(KhdaysGpu3d *gpu, void (*breathe)(void));

/* `list` (in drawing order) into `out` (`gpu`'s width x 192: RGB 6 bits each in
 * bits 0-5/8-13/16-21, alpha 0-31 in 24-28) -- what the DS draws of it, without
 * the polygons its RAM would not have held -- with the rendering registers from
 * `io` (0x04000000: DISP3DCNT, the clear colour and depth, the edge colours,
 * the fog, the toon table, the alpha test) and textures from `vram`. One
 * `gpu` at a time. */
void khdays_gpu3d_draw(KhdaysGpu3d *gpu, const KhdaysG3dList *list, const uint8_t *io, const KhdaysVramPages *vram,
                       uint32_t *out);

#endif
