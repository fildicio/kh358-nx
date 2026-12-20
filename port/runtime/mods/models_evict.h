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
