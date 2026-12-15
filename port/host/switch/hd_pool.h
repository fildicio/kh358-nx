/* hd_pool_smart (settings.ini, HDPOOLSMART): when to empty the HD block that is full (hd_deko3d.c, pure C,
 * tools/tests/hd_pool_test.sh). 15 Dec hardware (run82/run83): the pictures the game keeps (537 "changing"
 * ones, 171 MB, growing with every room) filled the 256 MB block, so a picture nothing drew was missing at
 * every sync, and every sync emptied the block and copied ~250 MB again: 200 ms of "HD pictures upload", the
 * window thread's 450 ms frames, the images' recopy counts reaching the software-shader latch, and pictures
 * with no room drawn untextured (the HUD's white banner, the missing character).
 * The rule: empty only when a picture THIS frame draws has no room (`left_drawn`), and not again for
 * QUIET_SYNCS syncs after an emptying that still left a drawn picture without room (the block is too small
 * for what is drawn: a refill every sync would not help). The caller places the drawn pictures first. */
#ifndef KHDAYS_HD_POOL_H
#define KHDAYS_HD_POOL_H

#ifdef __cplusplus
extern "C" {
#endif

#define KHDAYS_HD_POOL_QUIET_SYNCS 30u

typedef struct KhdaysHdPool {
    unsigned quiet_until; /* no emptying before this sync (0: none) */
} KhdaysHdPool;

/* 1: empty the block now. `left_all`: pictures wanted with no room, `left_drawn`: of them the ones this frame draws. */
static inline int khdays_hd_pool_empty_now(const KhdaysHdPool *s, unsigned sync, unsigned left_all, unsigned left_drawn)
{
    if (left_all == 0u) {
        return 0;
    }
#ifdef HD_POOL_SABOTAGE_EVERY
    (void)s;
    (void)sync;
    (void)left_drawn;
    return 1; /* the old rule: any picture without room empties the block, every sync */
#else
    if (left_drawn == 0u) {
        return 0;
    }
#ifndef HD_POOL_SABOTAGE_NOQUIET
    if (sync < s->quiet_until) {
        return 0;
    }
#else
    (void)s;
    (void)sync;
#endif
    return 1;
#endif
}

/* After an emptying: `still_drawn` drawn pictures still have no room. */
static inline void khdays_hd_pool_emptied(KhdaysHdPool *s, unsigned sync, unsigned still_drawn)
{
    s->quiet_until = still_drawn != 0u ? sync + KHDAYS_HD_POOL_QUIET_SYNCS : 0u;
}

#ifdef __cplusplus
}
#endif

#endif
