/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu3d_probe proved on the host (port/host/switch/gpu3d_probe.c, the file the Switch builds -- no deko3d):
 *
 * 1. the groups: a mod's opaque static mesh is a room, a skinned draw skin, the game's opaque polygons DS,
 *    alpha 1-30 and every two-pass second draw translucent, shadow volumes and masks shadow, effects effect,
 *    clears and the rear plane other; the slim shaders' and layer bits never move a draw to another group;
 * 2. the segments and spans: a recorded frame (timestamps written as native3d_deko3d.c's record writes them,
 *    against a GPU model of each draw's cost) gives each group exactly its draws' time, the decode, clears,
 *    barrier and pack theirs, and the parts sum to the total;
 * 3. past PROBE3D_MAX_SEGMENTS the rest is one segment (other), counted as merged, the sum still the total;
 *    a missing or out-of-order stamp makes the frame untimed;
 * 4. the textures: each replacement once a frame (again the next), its class from hd_deko3d.c's format;
 * 5. the lines: the window's averages per frame, as the log shows them.
 *
 * The sabotage: -DKHDAYS_PROBE3D_SABOTAGE classifies by mesh alone (no translucent, shadow or effect) --
 * check 1 must FAIL.
 *
 * Build and run (host cc):
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/gpu3d_probe_test tools/tests/gpu3d_probe_test.c \
 *      port/host/switch/gpu3d_probe.c && build/gpu3d_probe_test
 * The sabotage (must FAIL):
 *   cc -std=c11 -O2 -DKHDAYS_PROBE3D_SABOTAGE -I port/host/switch -o build/gpu3d_probe_sabotage \
 *      tools/tests/gpu3d_probe_test.c port/host/switch/gpu3d_probe.c && build/gpu3d_probe_sabotage */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu3d_probe.h"
#include "native3d_sort.h"

static int failures;

#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            ++failures;                                                                                                \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static void check_groups(void)
{
    const int out = OUT_FIRST | OUT_DEPTH;
    const int opaque = KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 1, out, 1);
    const int same = KEY(DEPTH_LESS, 0, STENCIL_SAME_ID, 1, out, 1);
    const int any = KEY(DEPTH_LESS, 0, STENCIL_ANY_ID, 1, out, 1) | KEY_SECOND;
    const int second = KEY(DEPTH_EQUAL, 0, STENCIL_SECOND, 1, out, 1);
    const int extra[] = {0, KEY_HD, KEY_DS | KEY_WRAP_REPEAT, KEY_LAYER | KEY_BLENDS};
    for (unsigned e = 0; e < sizeof(extra) / sizeof(extra[0]); ++e) {
        CHECK(khdays_probe3d_group(opaque | extra[e], 0, 1) == PROBE3D_ROOM, "mod opaque (extra %u)", e);
        CHECK(khdays_probe3d_group(opaque | extra[e], 0, 0) == PROBE3D_DS, "DS opaque (extra %u)", e);
        CHECK(khdays_probe3d_group(opaque | extra[e], 1, 1) == PROBE3D_SKIN, "skinned opaque (extra %u)", e);
        CHECK(khdays_probe3d_group(same | extra[e], 0, 0) == PROBE3D_TRANS, "DS translucent (extra %u)", e);
        CHECK(khdays_probe3d_group(any | extra[e], 0, 1) == PROBE3D_TRANS, "mod second draw (extra %u)", e);
        CHECK(khdays_probe3d_group(second | extra[e], 0, 0) == PROBE3D_TRANS, "DS second draw (extra %u)", e);
    }
    CHECK(khdays_probe3d_group(any, 1, 1) == PROBE3D_SKIN, "a skinned mesh's second draw is the skin's");
    CHECK(khdays_probe3d_group(KEY(DEPTH_LESS, 0, STENCIL_MASK, 1, out, 1), 0, 0) == PROBE3D_SHADOW, "mask");
    CHECK(khdays_probe3d_group(KEY(DEPTH_ALWAYS, 0, STENCIL_SHADOW_PRE, 1, out, 1), 0, 0) == PROBE3D_SHADOW, "pre");
    CHECK(khdays_probe3d_group(KEY(DEPTH_LESS, 1, STENCIL_SHADOW, 1, out, 1), 0, 1) == PROBE3D_SHADOW, "shadow");
    CHECK(khdays_probe3d_group(EFFECT_KEY(KEY(DEPTH_LESS, 0, STENCIL_EFFECT, 1, out, 1), EFFECT_ADD), 0, 0) ==
              PROBE3D_EFFECT,
          "effect");
    CHECK(khdays_probe3d_group(CLEAR_MASKS, 0, 0) == PROBE3D_OTHER, "clear masks");
    CHECK(khdays_probe3d_group(CLEAR_TRANSLUCENT, 0, 0) == PROBE3D_OTHER, "clear translucent");
    CHECK(khdays_probe3d_group(REAR, 0, 0) == PROBE3D_OTHER, "rear");
}

/* The record's own order (native3d_deko3d.c): start, decode, clears, a stamp before each draw that opens a
 * segment, the last segment's end, the draws' barrier, the pack. `cost` each draw's GPU ticks. */
static void record(Probe3dSegments *s, const int *groups, const uint64_t *cost, int n, uint64_t *ticks,
                   uint64_t decode, uint64_t clears, uint64_t barrier, uint64_t pack)
{
    uint64_t t = 123456789u;
    memset(ticks, 0, PROBE3D_STAMPS * sizeof(uint64_t));
    khdays_probe3d_segments_begin(s);
    ticks[PROBE3D_AT_START] = t;
    t += decode;
    ticks[PROBE3D_AT_DECODE] = t;
    t += clears;
    ticks[PROBE3D_AT_CLEARS] = t;
    for (int i = 0; i < n; ++i) {
        if (khdays_probe3d_segment_draw(s, groups[i])) {
            ticks[PROBE3D_AT_SEGMENT(s->count - 2)] = t;
        }
        t += cost[i];
    }
    if (s->count > 0) {
        ticks[PROBE3D_AT_SEGMENT(s->count - 1)] = t;
    }
    t += barrier;
    ticks[PROBE3D_AT_DRAWS(s->count)] = t;
    t += pack;
    ticks[PROBE3D_AT_PACK(s->count)] = t;
}

static uint64_t parts(const Probe3dSpans *sp)
{
    uint64_t sum = sp->decode + sp->clears + sp->barrier + sp->pack;
    for (int g = 0; g < PROBE3D_GROUPS; ++g) {
        sum += sp->group[g];
    }
    return sum;
}

static void check_spans(void)
{
    static const int groups[] = {PROBE3D_ROOM, PROBE3D_ROOM, PROBE3D_SKIN, PROBE3D_DS, PROBE3D_ROOM,
                                 PROBE3D_TRANS, PROBE3D_SHADOW, PROBE3D_SHADOW, PROBE3D_EFFECT, PROBE3D_SKIN};
    static const uint64_t cost[] = {100, 200, 4000, 70, 30, 900, 11, 12, 5, 6000};
    const int n = (int)(sizeof(groups) / sizeof(groups[0]));
    uint64_t want[PROBE3D_GROUPS] = {0}, ticks[PROBE3D_STAMPS];
    Probe3dSegments s;
    Probe3dSpans sp;
    for (int i = 0; i < n; ++i) {
        want[groups[i]] += cost[i];
    }
    record(&s, groups, cost, n, ticks, 300, 40, 25, 600);
    CHECK(s.count == 8 && s.merged == 0, "segments %d merged %d (8, 0)", s.count, s.merged);
    CHECK(khdays_probe3d_frame(&s, ticks, &sp), "a whole frame is timed");
    for (int g = 0; g < PROBE3D_GROUPS; ++g) {
        CHECK(sp.group[g] == want[g], "group %d: %llu ticks, want %llu", g, (unsigned long long)sp.group[g],
              (unsigned long long)want[g]);
    }
    CHECK(sp.decode == 300 && sp.clears == 40 && sp.barrier == 25 && sp.pack == 600, "decode %llu clears %llu "
          "barrier %llu pack %llu", (unsigned long long)sp.decode, (unsigned long long)sp.clears,
          (unsigned long long)sp.barrier, (unsigned long long)sp.pack);
    CHECK(parts(&sp) == sp.total, "the parts %llu sum to the total %llu", (unsigned long long)parts(&sp),
          (unsigned long long)sp.total);

    /* no draws: decode, clears, barrier and pack alone */
    record(&s, groups, cost, 0, ticks, 10, 20, 30, 40);
    CHECK(khdays_probe3d_frame(&s, ticks, &sp) && sp.total == 100 && parts(&sp) == 100, "an empty frame");

    /* a missing stamp, then one out of order */
    record(&s, groups, cost, n, ticks, 300, 40, 25, 600);
    ticks[PROBE3D_AT_SEGMENT(3)] = 0;
    CHECK(!khdays_probe3d_frame(&s, ticks, &sp), "a missing stamp is untimed");
    record(&s, groups, cost, n, ticks, 300, 40, 25, 600);
    ticks[PROBE3D_AT_SEGMENT(3)] += 100000u;
    CHECK(!khdays_probe3d_frame(&s, ticks, &sp), "an out-of-order stamp is untimed");
}

static void check_overflow(void)
{
    enum { N = PROBE3D_MAX_SEGMENTS + 40 };
    int groups[N];
    uint64_t cost[N], sum = 0, ticks[PROBE3D_STAMPS];
    Probe3dSegments s;
    Probe3dSpans sp;
    for (int i = 0; i < N; ++i) {
        groups[i] = i & 1 ? PROBE3D_ROOM : PROBE3D_DS;
        cost[i] = (uint64_t)(i + 1);
        sum += cost[i];
    }
    record(&s, groups, cost, N, ticks, 1, 1, 1, 1);
    CHECK(s.count == PROBE3D_MAX_SEGMENTS, "segments %d (the most)", s.count);
    CHECK(s.merged == N - PROBE3D_MAX_SEGMENTS, "merged %d (%d)", s.merged, N - PROBE3D_MAX_SEGMENTS);
    CHECK(s.group[s.count - 1] == PROBE3D_OTHER, "the rest's segment is other");
    CHECK(khdays_probe3d_frame(&s, ticks, &sp) && sp.total == sum + 4u && parts(&sp) == sp.total,
          "the overflowed frame still sums (%llu of %llu)", (unsigned long long)parts(&sp),
          (unsigned long long)sp.total);
}

static void check_textures(void)
{
    Probe3dTexSeen t;
    Probe3dCounts c;
    memset(&t, 0, sizeof(t));
    memset(&c, 0, sizeof(c));
    CHECK(khdays_probe3d_tex_class(1) == 0 && khdays_probe3d_tex_class(5) == 0 && khdays_probe3d_tex_class(2) == 1 &&
              khdays_probe3d_tex_class(8) == 2 && khdays_probe3d_tex_class(9) == 3 && khdays_probe3d_tex_class(0) < 0,
          "the classes");
    khdays_probe3d_tex_frame(&t);
    CHECK(khdays_probe3d_tex_first(&t, 7), "the first read of 7");
    CHECK(!khdays_probe3d_tex_first(&t, 7), "7 again in the same frame");
    CHECK(khdays_probe3d_tex_first(&t, 5000), "a far id grows the marks");
    CHECK(!khdays_probe3d_tex_first(&t, 7), "7 kept after the growth");
    khdays_probe3d_tex_frame(&t);
    CHECK(khdays_probe3d_tex_first(&t, 7) && khdays_probe3d_tex_first(&t, 5000), "counted again the next frame");
    khdays_probe3d_tex_add(&c, 2, 512u * 1024u, 1024, 1024);
    khdays_probe3d_tex_add(&c, 0, 4u * 256u * 512u, 256, 512);
    khdays_probe3d_tex_add(&c, -1, 999u, 9, 9);
    CHECK(c.tex_count[2] == 1 && c.tex_count[0] == 1 && c.tex_bytes[2] == 512u * 1024u &&
              c.tex_texels == 1024u * 1024u + 256u * 512u && c.tex_largest == 1024u,
          "the counts");
    khdays_probe3d_tex_free(&t);
}

static void check_format(void)
{
    Probe3dWindow w;
    Probe3dSpans sp;
    Probe3dCounts c;
    char first[768], second[1024];
    memset(&w, 0, sizeof(w));
    memset(&sp, 0, sizeof(sp));
    memset(&c, 0, sizeof(c));
    sp.group[PROBE3D_ROOM] = 614400u * 3u; /* 3 ms */
    sp.group[PROBE3D_SKIN] = 614400u;      /* 1 ms */
    sp.pack = 614400u / 2u;
    sp.total = 614400u * 9u / 2u;
    c.draws[PROBE3D_ROOM] = 10;
    c.corners[PROBE3D_ROOM] = 3000;
    c.verts[PROBE3D_ROOM] = 1500;
    c.tex_count[2] = 4;
    c.tex_bytes[2] = 2u * 1048576u;
    for (int i = 0; i < 2; ++i) {
        khdays_probe3d_add_spans(&w, &sp, 0);
        khdays_probe3d_add_counts(&w, &c);
        khdays_probe3d_add_others(&w, 1.5, 0.25, 0.0);
    }
    khdays_probe3d_format(&w, "tiny_viewport ", first, sizeof(first), second, sizeof(second));
    printf("%s\n%s\n", first, second);
    CHECK(strstr(first, "room 3.00 skin 1.00") != NULL, "the first line's groups");
    CHECK(strstr(first, "pack 0.50 = 4.50 (worst 4.50)") != NULL, "the first line's total");
    CHECK(strstr(first, "skin kernel 1.50 raster3d 0.25") != NULL, "the pass's others");
    CHECK(strstr(first, "toggles tiny_viewport") != NULL, "the toggles");
    CHECK(strstr(second, "room 10 draws 1000 tris 1500 verts") != NULL, "the second line's room");
    CHECK(strstr(second, "all 1000 tris, 3000 vertex runs") != NULL, "the totals");
    CHECK(strstr(second, "bc1 4 2.0 MB") != NULL, "the textures");
}

int main(void)
{
    check_groups();
    check_spans();
    check_overflow();
    check_textures();
    check_format();
    if (failures) {
        printf("gpu3d_probe_test: %d FAILED\n", failures);
        return 1;
    }
    printf("gpu3d_probe_test: all passed\n");
    return 0;
}
