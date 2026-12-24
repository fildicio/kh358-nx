/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_hw_tex: whether a changing picture is worth its own GPU image, by how often it changes NOW. Copying it again costs
 * once a change; the software shader costs every pixel of every frame. It used to be judged by the changes of the whole
 * session (three, then never again), which left Roxas's body on the slow shader for good after a few blinks.
 * Plain C: tools/tests/hd_image_heat_test.c compiles this file. */
#ifndef KHDAYS_HD_IMAGE_HEAT_H
#define KHDAYS_HD_IMAGE_HEAT_H

#include <stdint.h>

#define HD_HEAT_CHANGE 6u /* a change adds this, a frame takes 1: more than a change in 6 frames keeps heating */
#define HD_HEAT_SOFT 48u  /* this hot: the software shader (eight changes in a row, a blink has fewer) */
#define HD_HEAT_IMAGE 6u  /* cooled to this: an image again */

typedef struct HdImageHeat {
    uint16_t heat;
    uint8_t soft; /* 1 left to the software shader */
} HdImageHeat;

/* The picture asked for `frames` after the last time, changed since then or not: 1 draw it by its image, 0 in software. */
static inline int hd_image_heat(HdImageHeat *h, uint32_t frames, int changed)
{
    uint32_t heat = frames >= h->heat ? 0u : h->heat - frames;
    if (changed) {
        heat += HD_HEAT_CHANGE;
    }
    h->heat = (uint16_t)(heat > HD_HEAT_SOFT ? HD_HEAT_SOFT : heat);
    if (h->heat >= HD_HEAT_SOFT) {
        h->soft = 1u;
    } else if (h->heat <= HD_HEAT_IMAGE && !changed) {
        h->soft = 0u;
    }
    return !h->soft;
}

#endif
