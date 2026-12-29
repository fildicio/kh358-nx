/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* models_evict (settings.ini): which HD models to free (models.cpp, pure C, tools/tests/models_evict_test.sh).
 * 20 Dec hardware: the `models` map was never erased, so every HD model ever loaded stayed (1 -> 178 models,
 * 1287 -> 2371 MB in 22 minutes). The rule: only above FLOOR loaded models; a model goes when it has not been
 * drawn for GAP vblanks (a room, which costs seconds to rebuild, for ROOM_GAP); oldest first; never more than
 * the map is above the floor, and at most `max_out` a pass. `drawn` is the vblank of the model's last draw
 * (0: never drawn since it was loaded -- never taken: a room preloaded ahead is kept by room_preload.cpp). */
#ifndef KHDAYS_MODELS_EVICT_H
#define KHDAYS_MODELS_EVICT_H

#ifdef __cplusplus
extern "C" {
#endif

#define KHDAYS_MODELS_EVICT_GAP 1800u /* vblanks (30 s) */
#define KHDAYS_MODELS_EVICT_ROOM_GAP 7200u
#define KHDAYS_MODELS_EVICT_FLOOR 32u
#define KHDAYS_MODELS_EVICT_BATCH 4u
#define KHDAYS_MODELS_EVICT_FLOOR_LOW 4u                         /* with less than LOW_BYTES free */
#define KHDAYS_MODELS_EVICT_LOW_BYTES (768ull * 1024ull * 1024ull)

/* How many models stay whatever their age, by the memory free. */
static inline unsigned khdays_models_evict_floor(unsigned long long free_bytes)
{
#ifdef MODELS_EVICT_SABOTAGE_SAMEFLOOR
    (void)free_bytes;
    return KHDAYS_MODELS_EVICT_FLOOR;
#else
    return free_bytes < KHDAYS_MODELS_EVICT_LOW_BYTES ? KHDAYS_MODELS_EVICT_FLOOR_LOW : KHDAYS_MODELS_EVICT_FLOOR;
#endif
}

/* models_keep: whether the small models (all but rooms) stay whatever their age. 29 Dec hardware: 74 models with the
 * rooms were 67 MB of meshes, yet each body unseen for 30 s was freed and read again with the game held: every visit to
 * the castle's hub 0.5-2 s, every Heartless's return 24-193 ms -- and each reading took new room in the GPU's mesh
 * buffer, whose old place is never given again. Under a limit of meshes, and not with the console nearly full. */
#define KHDAYS_MODELS_KEEP_BYTES (48ull * 1024ull * 1024ull)
#define KHDAYS_MODELS_KEEP_FREE (256ull * 1024ull * 1024ull)
static inline int khdays_models_keep_small(unsigned long long small_bytes, unsigned long long free_bytes)
{
#ifdef MODELS_EVICT_SABOTAGE_KEEP
    (void)small_bytes;
    (void)free_bytes;
    return 1; /* kept with the console full */
#else
    return small_bytes < KHDAYS_MODELS_KEEP_BYTES && free_bytes >= KHDAYS_MODELS_KEEP_FREE;
#endif
}

/* Writes the victims' indices (into the arrays) to `out`, oldest first; returns how many. */
static inline unsigned khdays_models_evict_pick(const unsigned *drawn, const unsigned char *is_room, unsigned n,
                                                unsigned now, unsigned floor_n, unsigned *out, unsigned max_out)
{
    unsigned count = 0, i, j;
#ifdef MODELS_EVICT_SABOTAGE_NOFLOOR
    floor_n = 0u; /* the floor ignored: a small map is emptied */
#endif
    if (n <= floor_n) {
        return 0;
    }
    while (count < max_out && n - count > floor_n) {
        int best = -1;
        unsigned best_age = 0;
        for (i = 0; i < n; ++i) {
            unsigned age, gap, taken = 0;
            if (drawn[i] == 0u) {
                continue;
            }
            for (j = 0; j < count; ++j) {
                taken |= (out[j] == i);
            }
            if (taken) {
                continue;
            }
            age = now - drawn[i];
            gap = is_room[i] ? KHDAYS_MODELS_EVICT_ROOM_GAP : KHDAYS_MODELS_EVICT_GAP;
#ifdef MODELS_EVICT_SABOTAGE_EARLY
            gap = 0u; /* a model just drawn goes too */
#endif
            if (age > gap && (best < 0 || age > best_age)) {
                best = (int)i;
                best_age = age;
            }
        }
        if (best < 0) {
            break;
        }
        out[count++] = (unsigned)best;
    }
    return count;
}

#ifdef __cplusplus
}
#endif
#endif
