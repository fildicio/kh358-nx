/* capture_fast (port/host/switch/capture_fast.h): the capture slice's fast paths -- the policy
 * (off | on | ab in turns of 300 frames, as settings.ini says) and the sequence-token set the
 * frame package's `*_commands` programs ask instead of walking the 3D list per question.
 *
 * What is proven here:
 *   1. the policy: off never, on always, ab its turn's; the turn flips every 300 frames;
 *   2. the set's answer == the old walk's answer (khdays_capture_tokens_scan, the very predicate
 *      the flag's off path runs) for every token of random lists and of edge cases (empty, no
 *      sequence polygons, all sequence, duplicates, the extremes 0 and 0xffffffff, and the canvas
 *      token -1 the heart counter casts to unsigned);
 *   3. the five programs' canvas rules keep their answers with the set: the last matching canvas
 *      (reticles, hearts, prizes) and the first (the pictures, the reaction mark), old walk
 *      against new set, over random canvases and lists.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/capture_tokens_test tools/tests/capture_tokens_test.c && build/tests/capture_tokens_test
 * Sabotage (must print FAIL and exit 1): the same with -DCAPTURE_FAST_SABOTAGE.
 */
#include <stdio.h>
#include <string.h>

#include "capture_fast.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* --- 1. the policy ---------------------------------------------------------------------------------------------- */

static void test_setting(void)
{
    CHECK(khdays_capture_fast_setting(NULL) == 0);
    CHECK(khdays_capture_fast_setting("") == 0);
    CHECK(khdays_capture_fast_setting("off") == 0);
    CHECK(khdays_capture_fast_setting("on") == 1);
    CHECK(khdays_capture_fast_setting("ab") == 2);
    CHECK(khdays_capture_fast_setting("ON") == 0);  /* as settings.ini's parser hands it: lower case */
    CHECK(khdays_capture_fast_setting("abc") == 0); /* "ab" and nothing longer */
}

static void test_active(void)
{
    /* off: never; on: always; ab: its turn's */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_capture_fast_active(0, turn));
        CHECK(khdays_capture_fast_active(1, turn));
        CHECK(khdays_capture_fast_active(2, turn) == turn);
    }
}

static void test_turns(void)
{
    /* ab over 1200 game frames as capture_3d counts them: 300 on (turn 1 starts), 300 off, 300 on,
     * 300 off -- comparable 300-frame windows either way, the beats' */
    int turn = 1, on = 0, flips = 0;
    uint32_t frames = 0;
    for (int frame = 0; frame < 1200; ++frame) {
        const int active = khdays_capture_fast_active(2, turn);
        on += active;
        CHECK(active == (turn != 0));
        if (++frames == KHDAYS_CAPTURE_TURN) {
            const int next = khdays_capture_fast_next_turn(turn, frames);
            flips += next != turn;
            turn = next;
            frames = 0;
        } else {
            CHECK(khdays_capture_fast_next_turn(turn, frames) == turn);
        }
    }
    CHECK(on == 600 && flips == 4);
}

/* --- 2. the set's answer == the old walk's --------------------------------------------------------------------- */

/* A deterministic pseudo-random sequence (the same run every build). */
static uint32_t random_state = 0x2545f491u;
static uint32_t random_next(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

#define MAX_POLYS 4096
static KhdaysG3dPolygon polys[MAX_POLYS];
static KhdaysG3dList list;

static void set_list(int npolys)
{
    memset(&list, 0, sizeof(list));
    list.npolys = npolys;
    list.polys = polys;
}

static void test_set_matches_walk(void)
{
    static const int32_t sizes[] = {0, 1, 2, 63, 64, 65, 100, 1000, MAX_POLYS};
    KhdaysCaptureTokens tokens = {0, 0, 0};
    for (int s = 0; s < (int)(sizeof(sizes) / sizeof(sizes[0])); ++s) {
        for (int round = 0; round < 8; ++round) {
            const int n = sizes[s];
            uint32_t tokens_seen[64];
            int seen = 0;
            set_list(n);
            for (int i = 0; i < n; ++i) {
                /* mostly small shared tokens (a list's polygons come of few materials), some wild */
                const uint32_t r = random_next();
                polys[i].flags = (r & 3u) == 0 ? KHDAYS_G3D_SEQUENCE : (int32_t)(r & 0xffffu);
                polys[i].pltt = (r & 0xffu) < 200u ? random_next() % 24u : r;
                polys[i].tex = r;
                if ((polys[i].flags & KHDAYS_G3D_SEQUENCE) && seen < 64) {
                    int known = 0;
                    for (int k = 0; k < seen; ++k) {
                        known |= tokens_seen[k] == polys[i].pltt;
                    }
                    if (!known) {
                        tokens_seen[seen++] = polys[i].pltt;
                    }
                }
            }
            /* the extremes, once in a while: a token of 0, of 0xffffffff (the heart counter's
             * undrawn canvas asks with it), and of the largest pltt in the list */
            if (n > 0 && (round & 1) != 0) {
                polys[n - 1].flags = KHDAYS_G3D_SEQUENCE;
                polys[n - 1].pltt = (round & 2) != 0 ? 0u : 0xffffffffu;
            }
            khdays_capture_tokens_build(&tokens, &list);
            CHECK(tokens.count >= 0);
            for (uint32_t t = 0; t < 40; ++t) { /* small tokens */
                CHECK(khdays_capture_tokens_has(&tokens, t) == khdays_capture_tokens_scan(&list, t));
            }
            for (int k = 0; k < seen; ++k) { /* every token the list carries */
                CHECK(khdays_capture_tokens_has(&tokens, tokens_seen[k]) ==
                      khdays_capture_tokens_scan(&list, tokens_seen[k]));
            }
            CHECK(khdays_capture_tokens_has(&tokens, 0u) == khdays_capture_tokens_scan(&list, 0u));
            CHECK(khdays_capture_tokens_has(&tokens, 0xffffffffu) == khdays_capture_tokens_scan(&list, 0xffffffffu));
            CHECK(khdays_capture_tokens_has(&tokens, 0x80000000u) == khdays_capture_tokens_scan(&list, 0x80000000u));
        }
    }
    khdays_capture_tokens_free(&tokens);
    CHECK(tokens.values == 0 && tokens.count == 0 && tokens.room == 0);
}

static void test_set_edges(void)
{
    KhdaysCaptureTokens tokens = {0, 0, 0};
    /* one polygon: the set's only value is also its last (the sabotage drops it) */
    set_list(1);
    polys[0].flags = KHDAYS_G3D_SEQUENCE;
    polys[0].pltt = 7;
    khdays_capture_tokens_build(&tokens, &list);
    CHECK(tokens.count == 1 && tokens.values[0] == 7);
    CHECK(khdays_capture_tokens_has(&tokens, 7) == khdays_capture_tokens_scan(&list, 7));
    CHECK(!khdays_capture_tokens_has(&tokens, 8));
    /* duplicates collapse; order does not matter */
    set_list(4);
    polys[0].flags = KHDAYS_G3D_SEQUENCE, polys[0].pltt = 5;
    polys[1].flags = KHDAYS_G3D_SEQUENCE, polys[1].pltt = 5;
    polys[2].flags = KHDAYS_G3D_SEQUENCE, polys[2].pltt = 3;
    polys[3].flags = 0, polys[3].pltt = 3; /* not a sequence polygon: its pltt is not in the set */
    khdays_capture_tokens_build(&tokens, &list);
    CHECK(tokens.count == 2 && tokens.values[0] == 3 && tokens.values[1] == 5);
    CHECK(khdays_capture_tokens_has(&tokens, 3) && khdays_capture_tokens_has(&tokens, 5));
    CHECK(!khdays_capture_tokens_has(&tokens, 0));
    /* no sequence polygons: an empty set answers nothing */
    set_list(3);
    for (int i = 0; i < 3; ++i) {
        polys[i].flags = KHDAYS_G3D_MOD;
        polys[i].pltt = 4;
    }
    khdays_capture_tokens_build(&tokens, &list);
    CHECK(tokens.count == 0);
    CHECK(!khdays_capture_tokens_has(&tokens, 4));
    khdays_capture_tokens_free(&tokens);
}

/* --- 3. the five programs' canvas rules with the set ------------------------------------------------------------ */

typedef struct Canvas {
    int token;
    int commands; /* the program's commands it would give out */
} Canvas;

/* reticles / hearts / prizes: the last canvas whose token the list draws answers (the walk's
 * `break` left later canvases to overwrite). `skip_negative`: the hearts do not skip -1 (it asks
 * with (unsigned)-1), the others do. -1: none answered (out keeps its cleared value). */
static int pick_last(const KhdaysG3dList *l, const KhdaysCaptureTokens *tokens, const Canvas *c, int n,
                     int skip_negative)
{
    int found = -1;
    for (int i = 0; i < n; ++i) {
        if (skip_negative && c[i].token < 0) {
            continue;
        }
        const int drawn = tokens != NULL ? khdays_capture_tokens_has(tokens, (unsigned)c[i].token)
                                         : khdays_capture_tokens_scan(l, (unsigned)c[i].token);
        if (drawn) {
            found = i;
        }
    }
    return found;
}

/* the pictures / the reaction mark: the first canvas whose token the list draws answers, and that
 * is all. */
static int pick_first(const KhdaysG3dList *l, const KhdaysCaptureTokens *tokens, const Canvas *c, int n)
{
    for (int i = 0; i < n; ++i) {
        if (c[i].token < 0) {
            continue;
        }
        const int drawn = tokens != NULL ? khdays_capture_tokens_has(tokens, (unsigned)c[i].token)
                                         : khdays_capture_tokens_scan(l, (unsigned)c[i].token);
        if (drawn) {
            return i;
        }
    }
    return -1;
}

static void test_canvas_rules(void)
{
    KhdaysCaptureTokens tokens = {0, 0, 0};
    for (int round = 0; round < 2000; ++round) {
        Canvas canvases[8];
        const int n = (int)(random_next() % 8u) + 1;
        set_list((int)(random_next() % 200u));
        for (int i = 0; i < list.npolys; ++i) {
            polys[i].flags = (random_next() & 3u) == 0 ? KHDAYS_G3D_SEQUENCE : 0;
            polys[i].pltt = random_next() % 16u;
        }
        for (int i = 0; i < n; ++i) {
            const uint32_t r = random_next();
            canvases[i].token = (r & 7u) == 0 ? -1 : (int)(r % 16u); /* some never drawn: -1 */
            canvases[i].commands = 100 + i;
        }
        khdays_capture_tokens_build(&tokens, &list);
        CHECK(tokens.count >= 0);
        /* the last-match rule (the reticles', the hearts', the prizes'), with and without the -1
         * skip: the set's answer is the walk's */
        CHECK(pick_last(&list, &tokens, canvases, n, 1) == pick_last(&list, NULL, canvases, n, 1));
        CHECK(pick_last(&list, &tokens, canvases, n, 0) == pick_last(&list, NULL, canvases, n, 0));
        /* the first-match rule (the pictures', the reaction mark's) */
        CHECK(pick_first(&list, &tokens, canvases, n) == pick_first(&list, NULL, canvases, n));
    }
    khdays_capture_tokens_free(&tokens);
}

int main(void)
{
    test_setting();
    test_active();
    test_turns();
    test_set_matches_walk();
    test_set_edges();
    test_canvas_rules();
    if (failures) {
        fprintf(stderr, "capture_tokens_test: %d FAIL\n", failures);
        return 1;
    }
    printf("capture_tokens_test: OK\n");
    return 0;
}
