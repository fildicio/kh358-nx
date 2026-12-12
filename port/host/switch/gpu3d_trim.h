/* gpu3d_trim (CUT3D): the exact-equality guard behind the gpu3d_trim lever. A frame whose 3D
 * inputs (or picture inputs) are byte for byte the kept frame's would draw (or make) the same
 * pixels again, so its pass is skipped and the last pixels kept. Every byte the passes read is in
 * the compared sets below; anything that cannot be proven equal says "different" and the pass runs
 * as before. Pure C (no deko3d): tools/tests/gpu3d_trim_test.c drives it on the host against a
 * synthetic package, a vanishing and a moving box, and a mutation of every compared item.
 *
 * The kept snapshot's invariant (the early-3D lesson): khdays_gpu3d_trim_3d_keep / _pic_keep
 * record exactly the inputs the pass that ran was given, so "same" always means "the pixels a
 * draw with these inputs would make are the kept ones". The picture additionally needs the 3D's
 * images unchanged since its kept picture (`three_d_kept`), because it samples them.
 */
#ifndef KHDAYS_GPU3D_TRIM_H
#define KHDAYS_GPU3D_TRIM_H

#include <stddef.h>
#include <stdint.h>

typedef struct KhdaysFramePackage KhdaysFramePackage;
typedef struct KhdaysG3dList KhdaysG3dList;
typedef struct KhdaysOneScreenDraw KhdaysOneScreenDraw;

/* The 3D's inputs as raster3d_deko3d.c's submit takes them: the package and list it uploads, the
 * placement it draws at, the skin batch whose rows the draws read, the window it runs in (any
 * ab-lever flip moves it, and says "different") */
typedef struct KhdaysTrim3dInputs {
    const KhdaysFramePackage *p;
    const KhdaysG3dList *list;
    int columns, origin, scale;
    int window;          /* khdays_switch_gpu3d_trim_on(): a flip invalidates the kept snapshot */
    const void *settings; /* khdays_switch_settings()'s bytes: any change (a reload) invalidates */
    uint32_t settings_len;
    const float *skin_place; /* skin_deko3d.c's placement (3 floats), NULL: none */
    const void *skin;    /* the skin batch's content, NULL with len 0: no batch */
    uint32_t skin_len;
} KhdaysTrim3dInputs;

/* The picture pass's inputs as onescreen_switch.c takes them: the package sections the 2D
 * composes read (their images the picture samples -- proven equal here, so the composes make
 * equal images), the params and draw lists it was built with, and the 3D's images state */
typedef struct KhdaysTrimPicInputs {
    const KhdaysFramePackage *p;
    const KhdaysOneScreenDraw *one;
    const void *params; /* KhdaysOneScreenNxParams as built this frame */
    uint32_t params_len;
    int window;
    int three_d_kept; /* 1: no 3D drawn since the kept picture (its images unchanged) */
    const void *settings;
    uint32_t settings_len;
} KhdaysTrimPicInputs;

/* 1: the 3D would draw the same pixels as the kept ones (every input exact-equal to the accepted
 * snapshot). 0: draw. First frame or a failed proof: 0. */
int khdays_gpu3d_trim_3d_same(const KhdaysTrim3dInputs *in);

/* 1: the picture pass would make the same picture as the kept one. 0: make it. */
int khdays_gpu3d_trim_pic_same(const KhdaysTrimPicInputs *in);

/* The pass that ran: its inputs become the kept snapshot */
void khdays_gpu3d_trim_3d_keep(const KhdaysTrim3dInputs *in);
void khdays_gpu3d_trim_pic_keep(const KhdaysTrimPicInputs *in);

/* A 3D drew after the picture was kept: its images may differ from the kept picture's */
void khdays_gpu3d_trim_3d_drew(void);

/* The window's counters and its gpu3d_trim line (printed with the label of the window that just
 * ran, the ab-lever lesson): how many frames kept each pass, and the ms the passes that ran cost */
void khdays_gpu3d_trim_note(int kept3d, int keeppic);
void khdays_gpu3d_trim_3d_ms(double ms);
void khdays_gpu3d_trim_pic_ms(double ms);
void khdays_gpu3d_trim_stats_log(const char *label);

/* tools/tests/gpu3d_trim_test.c only: route every byte compare through this (NULL: memcmp) */
void khdays_gpu3d_trim_host_hook(int (*bytes)(const void *a, const void *b, size_t n));

#endif
