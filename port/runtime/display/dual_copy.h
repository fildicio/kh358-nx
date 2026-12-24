/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The display captures of the 3D on both screens (the story's memories: Roxas's fight above, Sora's below, a
 * VBlank each). Engine A draws one screen live and captures it into a bank; at the next VBlank it draws the other
 * and engine B shows that bank. The Switch's window draws the 3D itself, so each capture costs the game's thread
 * the software 3D: 50 ms, up to 92 (21 Dec).
 *
 *   The upper screen's copy (dual_upper_skip): the one-screen picture of this situation is only made at the VBlanks
 *   engine A is on the upper screen, its 3D live (khdays_onescreen_makes_picture); the copy is what engine B shows at
 *   the others. Never seen, so not drawn. What it would be drawn from is kept, and it is drawn (settled) before
 *   anything can read it: the situation left (a pause, the camp, the field, the swaps over), engine A showing the
 *   bank, or a capture blending it in.
 *   The lower screen's (dual_copy_thread): shown beside the live one, so drawn, but on a spare core from a snapshot
 *   (capture_copy.h) and written into the bank by the game's thread at a later capture of the same kind.
 *
 * Pure C, no state of its own: tools/tests/dual_copy_test.c. */
#ifndef KHDAYS_DUAL_COPY_H
#define KHDAYS_DUAL_COPY_H

#include <stdint.h>

#define KHDAYS_DUAL_SWAPS 2u /* of the last 8 VBlanks: situation_decide.c's own rule for the 3D on both screens */
#define KHDAYS_DUAL_GAP 8u   /* VBlanks without a lower capture: the sequence was another one */

typedef struct KhdaysDualCopy {
    int skip_on, thread_on; /* the settings */
    int one_screen;         /* the window shows one picture (settings.ini screens = one) */
    int told_both;          /* the window's own situation is the 3D on both screens */
    int still_both;         /* this VBlank's inputs give it too */
    int soft;               /* the capture would draw the software 3D (it is not at hand) */
    int upper;              /* engine A is on the upper screen */
    uint32_t swaps;         /* how many of the last 8 VBlanks engine A swapped screens in */
    uint32_t dispcnt, cnt;  /* engine A's DISPCNT, DISPCAPCNT */
} KhdaysDualCopy;

enum { KHDAYS_DUAL_DIRECT, KHDAYS_DUAL_SKIP, KHDAYS_DUAL_THREAD };

/* `cnt` captures engine A's whole picture alone (no bank blended into it) */
static inline int khdays_dual_plain(uint32_t cnt)
{
    const uint32_t mode = (cnt >> 29) & 3u;
    return ((cnt >> 20) & 3u) == 3u && (mode == 0u || (mode >= 2u && (cnt & 31u) >= 16u && ((cnt >> 8) & 31u) == 0u));
}

/* The picture made now shows none of the upper screen's copy, and will not until told_both or still_both ends. */
static inline int khdays_dual_unseen(const KhdaysDualCopy *d)
{
#ifdef DUAL_SABOTAGE_TWO_SCREENS
    return d->told_both && d->still_both && d->swaps >= KHDAYS_DUAL_SWAPS;
#else
    return d->one_screen && d->told_both && d->still_both && d->swaps >= KHDAYS_DUAL_SWAPS;
#endif
}

/* What is done with the capture armed now. */
static inline int khdays_dual_decide(const KhdaysDualCopy *d)
{
#ifndef DUAL_SABOTAGE_BLEND
    if (!khdays_dual_plain(d->cnt)) {
        return KHDAYS_DUAL_DIRECT;
    }
#endif
    if (!d->soft || d->swaps < KHDAYS_DUAL_SWAPS || ((d->dispcnt >> 16) & 3u) != 1u) {
        return KHDAYS_DUAL_DIRECT;
    }
    if (d->upper) {
        return d->skip_on && khdays_dual_unseen(d) ? KHDAYS_DUAL_SKIP : KHDAYS_DUAL_DIRECT;
    }
    return d->thread_on ? KHDAYS_DUAL_THREAD : KHDAYS_DUAL_DIRECT;
}

/* Whether the upper screen's copy left out by capture `left` (its DISPCAPCNT) must be drawn now, before this VBlank's
 * picture is made and its capture taken. */
static inline int khdays_dual_settle(const KhdaysDualCopy *d, uint32_t left)
{
    const uint32_t mode = (d->cnt >> 29) & 3u;
    const int bank = (int)((left >> 16) & 3u);
    const int block = (int)((d->dispcnt >> 18) & 3u); /* engine A's VRAM block: what it shows, and source B */
#ifndef DUAL_SABOTAGE_NO_SETTLE
    if (!khdays_dual_unseen(d)) {
        return 1;
    }
#endif
    if ((d->cnt & 0x80000000u) != 0u && ((d->cnt >> 16) & 3u) == (uint32_t)bank &&
        (!khdays_dual_plain(d->cnt) || ((d->cnt ^ left) & 0xc0000u) != 0u)) {
        return 1; /* a capture over a part of it, or one that blends */
    }
    if (block != bank) {
        return 0;
    }
    return ((d->dispcnt >> 16) & 3u) == 2u ||
           ((d->cnt & 0x80000000u) != 0u && (mode == 1u || (mode >= 2u && ((d->cnt >> 8) & 31u) != 0u)) &&
            (d->cnt & (1u << 25)) == 0u);
}

/* The lower screen's copies on their thread: what this capture does. */
enum { KHDAYS_COPY_IDLE, KHDAYS_COPY_BUSY, KHDAYS_COPY_DONE };
enum { KHDAYS_LOWER_DIRECT = 1, KHDAYS_LOWER_DELIVER = 2, KHDAYS_LOWER_DROP = 4, KHDAYS_LOWER_START = 8 };

typedef struct KhdaysDualLower {
    int seen;
    uint32_t seen_at, started_at; /* the last lower capture; the last copy begun or drawn */
    uint32_t sequence;            /* counts the sequences: a copy begun in another is never written */
} KhdaysDualLower;

/* `now`: the VBlank; `every`: dual_capture_every; `job`: the thread's state; `job_cnt`, `job_sequence`: what its copy
 * was begun for. The first capture of a sequence is drawn at once (the bank holds something else). DROP: the finished
 * copy is let go. A copy still being drawn is never waited for. */
static inline unsigned khdays_dual_lower_step(KhdaysDualLower *s, uint32_t now, uint32_t every, int job, uint32_t cnt,
                                              uint32_t job_cnt, uint32_t job_sequence)
{
    const int fresh = !s->seen || now - s->seen_at > KHDAYS_DUAL_GAP;
    unsigned act = 0u;
    s->seen = 1;
    s->seen_at = now;
    if (fresh) {
        ++s->sequence;
        s->started_at = now;
        return KHDAYS_LOWER_DIRECT | (job == KHDAYS_COPY_DONE ? (unsigned)KHDAYS_LOWER_DROP : 0u);
    }
    if (job == KHDAYS_COPY_DONE) {
#ifdef DUAL_SABOTAGE_STALE_JOB
        (void)job_cnt;
        (void)job_sequence;
        act |= KHDAYS_LOWER_DELIVER;
#else
        act |= ((job_cnt ^ cnt) & 0x7fffffffu) == 0u && job_sequence == s->sequence ? KHDAYS_LOWER_DELIVER
                                                                                    : KHDAYS_LOWER_DROP;
#endif
    }
#ifdef DUAL_SABOTAGE_BUSY
    if (now - s->started_at >= every) {
#else
    if (job != KHDAYS_COPY_BUSY && now - s->started_at >= every) {
#endif
        s->started_at = now;
        act |= KHDAYS_LOWER_START;
    }
    return act;
}

#endif
