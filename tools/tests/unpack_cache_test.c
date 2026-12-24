/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* unpack_cache's host test: the real decoder (port/hal/sdk_mi.c's func_02004484, lz_feed and the cache's wrapper,
 * extracted by unpack_cache_test.sh) and the real cache (runtime/core/unpack_cache.c). Random and crafted LZ10 and
 * LZ11 streams -- compressible, random, near-copies of each other (one byte changed, the same length), repeated,
 * interleaved two at a time, malformed (back-references before the destination), cut short, chunked as the game's
 * sectors and in odd sizes, the cache flipped on and off between chunks, the budget so small the cache evicts --
 * run through lz_feed alone (the reference) and through func_02004484 (the cache); after every chunk the result and
 * the whole context, after every stream the whole destination (padding and slack included) must be identical. PASS
 * exit 0; any difference: FAIL, exit 1. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;

#include "unpack_cache.h"
#include LZ_INC

/* the decoder as it was before the cache (base commit's sdk_mi.c, built apart: unpack_cache_base.c) */
s32 base_func_02004484(MIUncompContextLZ *context, const u8 *data, u32 len);

static uint64_t rng_state = 88172645463325252ull;
static uint32_t rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}
static uint32_t rn(uint32_t n) { return rnd() % n; }

#define PAD 8192u
#define SLACK 1100000u

typedef struct {
    u8 *comp; /* the stream after its 4-byte header */
    size_t comp_n;
    u32 size;
    int ex; /* 0 = LZ10, 1 = LZ11 */
} Stream;

static size_t put_lz(const u8 *src, size_t n, int ex, u8 *out)
{
    size_t i = 0, o = 0;
    while (i < n) {
        size_t fl = o++;
        out[fl] = 0;
        for (int b = 0; b < 8 && i < n; ++b) {
            size_t best = 0, boff = 0;
            size_t maxl = ex ? 0x10110u : 18u;
            if (n - i < maxl)
                maxl = n - i;
            size_t lo = i > 4096 ? i - 4096 : 0;
            if (maxl >= 3) {
                for (size_t j = lo; j < i; ++j) {
                    size_t l = 0;
                    while (l < maxl && src[j + l] == src[i + l])
                        ++l;
                    if (l > best) {
                        best = l;
                        boff = i - j;
                        if (l == maxl)
                            break;
                    }
                }
            }
            if (best >= 3) {
                out[fl] |= (u8)(0x80 >> b);
                size_t off = boff - 1;
                if (!ex) {
                    out[o++] = (u8)(((best - 3) << 4) | (off >> 8));
                    out[o++] = (u8)off;
                } else if (best <= 16) {
                    out[o++] = (u8)(((best - 1) << 4) | (off >> 8));
                    out[o++] = (u8)off;
                } else if (best <= 272) {
                    out[o++] = (u8)((best - 17) >> 4);
                    out[o++] = (u8)((((best - 17) & 15) << 4) | (off >> 8));
                    out[o++] = (u8)off;
                } else {
                    size_t l = best - 273;
                    out[o++] = (u8)(0x10 | (l >> 12));
                    out[o++] = (u8)(l >> 4);
                    out[o++] = (u8)(((l & 15) << 4) | (off >> 8));
                    out[o++] = (u8)off;
                }
                i += best;
            } else {
                out[o++] = src[i++];
            }
        }
    }
    return o;
}

static void make_data(u8 *d, u32 n)
{
    static const char *words[] = {"the ", "keyblade ", "Roxas ", "Axel ", "heart ", "mission ", "\0\0\0\0", "AAAA", "xyz"};
    u32 kind = rn(4), i = 0;
    while (i < n) {
        if (kind == 0) { /* text */
            const char *w = words[rn(9)];
            size_t l = strlen(w) ? strlen(w) : 4;
            for (size_t k = 0; k < l && i < n; ++k)
                d[i++] = (u8)w[k];
        } else if (kind == 1) { /* runs */
            u32 r = 1 + rn(300);
            u8 v = (u8)rn(4);
            while (r-- && i < n)
                d[i++] = v;
        } else if (kind == 2) { /* random */
            d[i++] = (u8)rn(256);
        } else { /* records */
            for (u32 k = 0; k < 16 && i < n; ++k)
                d[i++] = (u8)((i / 16 + k * 7) & 0xff);
        }
        if (rn(40) == 0)
            kind = rn(4);
    }
}

static Stream pool[40];
static int pool_n;

static void build_pool(int count, u32 maxsize)
{
    for (int p = 0; p < count; ++p) {
        Stream *s = &pool[p];
        s->size = 64 + rn(maxsize);
        s->ex = (int)rn(2);
        u8 *d = (u8 *)malloc(s->size);
        make_data(d, s->size);
        u8 *c = (u8 *)malloc(s->size * 2 + 64);
        s->comp_n = put_lz(d, s->size, s->ex, c);
        s->comp = c;
        { /* the encoder is right: the reference decoder gives the data back (so the streams are real, not noise) */
            MIUncompContextLZ x;
            u8 *o = (u8 *)calloc(1, s->size + 1200000u);
            memset(&x, 0, sizeof(x));
            x.destp = o;
            x.destCount = (s32)s->size;
            x.lengthFlg = 3;
            x.exFormat = (u8)s->ex;
            if (lz_feed(&x, c, (u32)s->comp_n) != 0 || memcmp(o, d, s->size) != 0) {
                fprintf(stderr, "unpack_cache_test: FAIL the test's LZ%d encoder does not round-trip\n", s->ex ? 11 : 10);
                exit(1);
            }
            free(o);
        }
        free(d);
    }
    pool_n = count;
}

static int fails;
#define FAIL(...) \
    do { \
        fprintf(stderr, "unpack_cache_test: FAIL " __VA_ARGS__); \
        fputc('\n', stderr); \
        ++fails; \
        if (fails > 5) \
            exit(1); \
    } while (0)

typedef struct {
    u8 *buf, *ref_buf, *base_buf;
    MIUncompContextLZ ref, tst, base;
    size_t pos;
    u32 size;
    int done;
    unsigned long long garbage;
} Run;

static void run_init(Run *r, u32 size, int ex, u32 seed)
{
    size_t total = PAD + (size_t)size + SLACK;
    r->buf = (u8 *)malloc(total);
    r->ref_buf = (u8 *)malloc(total);
    r->base_buf = (u8 *)malloc(total);
    uint64_t g = 0x9E3779B97F4A7C15ull * (seed + 1);
    for (size_t i = 0; i < total; ++i) {
        g ^= g << 13;
        g ^= g >> 7;
        g ^= g << 17;
        r->buf[i] = r->ref_buf[i] = r->base_buf[i] = (u8)(g >> 24);
    }
    memset(&r->ref, 0, sizeof(r->ref));
    r->ref.destp = r->ref_buf + PAD;
    r->ref.destCount = (s32)size;
    r->ref.lengthFlg = 3;
    r->ref.exFormat = (u8)ex;
    r->tst = r->ref;
    r->tst.destp = r->buf + PAD;
    r->base = r->ref;
    r->base.destp = r->base_buf + PAD;
    r->pos = 0;
    r->size = size;
    r->done = 0;
}

static int ctx_equal(const Run *r)
{
    return r->ref.destp - r->ref_buf == r->tst.destp - r->buf && r->ref.destCount == r->tst.destCount &&
           r->ref.length == r->tst.length && r->ref.destTmp == r->tst.destTmp && r->ref.destTmpCnt == r->tst.destTmpCnt &&
           r->ref.flags == r->tst.flags && r->ref.flagIndex == r->tst.flagIndex && r->ref.lengthFlg == r->tst.lengthFlg &&
           r->ref.exFormat == r->tst.exFormat;
}

/* one chunk of `data` through both; copies of the chunk so the two see the same bytes */
static void feed(Run *r, const u8 *data, u32 len, int serial)
{
    u8 *copy = (u8 *)malloc(len ? len : 1);
    memcpy(copy, data, len);
    s32 a = lz_feed(&r->ref, copy, len);
    s32 b = func_02004484(&r->tst, copy, len);
    s32 c = base_func_02004484(&r->base, copy, len);
    free(copy);
    if (c != b || r->base.destCount != r->tst.destCount || r->base.length != r->tst.length ||
        r->base.flags != r->tst.flags || r->base.flagIndex != r->tst.flagIndex ||
        r->base.lengthFlg != r->tst.lengthFlg || r->base.exFormat != r->tst.exFormat ||
        r->base.destp - r->base_buf != r->tst.destp - r->buf)
        FAIL("stream %d: the pre-cache decoder and the wrapper differ (result %d vs %d)", serial, (int)c, (int)b);
    if (a != b)
        FAIL("stream %d: result %d vs %d", serial, (int)a, (int)b);
    if (!ctx_equal(r))
        FAIL("stream %d: the context differs after a chunk of %u", serial, len);
    if (a == 0)
        r->done = 1;
}

static void run_finish(Run *r, int serial)
{
    size_t total = PAD + (size_t)r->size + SLACK;
    if (memcmp(r->buf, r->ref_buf, total) != 0) {
        size_t i = 0;
        while (r->buf[i] == r->ref_buf[i])
            ++i;
        FAIL("stream %d: destination differs at %zu (stream byte %zd) size %u ref %02x tst %02x", serial, i, (ssize_t)i - (ssize_t)PAD, r->size, r->ref_buf[i], r->buf[i]);
    }
    if (memcmp(r->buf, r->base_buf, total) != 0)
        FAIL("stream %d: destination differs from the pre-cache decoder's", serial);
    free(r->buf);
    free(r->ref_buf);
    free(r->base_buf);
}

static unsigned st_hit, st_dec, st_kept, st_unc, st_ev;
static void take_stats(void)
{
    char line[600];
    unsigned a, b, c, d, e;
    khdays_unpack_stats_line(line, sizeof(line));
    const char *p = strstr(line, "(hit ");
    if (p && sscanf(p, "(hit %u, decoded %u, kept %u, uncacheable %u, evicted %u)", &a, &b, &c, &d, &e) == 5) {
        st_hit += a;
        st_dec += b;
        st_kept += c;
        st_unc += d;
        st_ev += e;
    } else {
        FAIL("stats line unreadable: %s", line);
    }
}

static u32 next_chunk(int mode, int first)
{
    if (mode == 0)
        return first ? 0x200u - 4u : 0x200u;
    return 1 + rn(700);
}

/* a stream (or two interleaved) from pool entries, possibly mutated or random, cut or not */
static void scenario(int serial, int flips)
{
    int two = rn(3) == 0;
    Run run[2];
    const u8 *src[2];
    size_t n[2];
    u8 *own[2] = {NULL, NULL};
    int mode = rn(4) == 0;
    for (int k = 0; k < 1 + two; ++k) {
        Stream *s = &pool[rn((u32)pool_n)];
        u32 size = s->size;
        int ex = s->ex;
        src[k] = s->comp;
        n[k] = s->comp_n;
        u32 kind = rn(12);
        if (kind == 0) { /* one byte changed, the same length */
            own[k] = (u8 *)malloc(n[k]);
            memcpy(own[k], s->comp, n[k]);
            own[k][rn((u32)n[k])] ^= (u8)(1 + rn(255));
            src[k] = own[k];
        } else if (kind == 1) { /* random bytes: malformed, back-references before the destination */
            n[k] = 1 + rn(3000);
            own[k] = (u8 *)malloc(n[k]);
            for (size_t i = 0; i < n[k]; ++i)
                own[k][i] = (u8)rn(256);
            src[k] = own[k];
            size = 1 + rn(20000);
        } else if (kind == 2) { /* cut short */
            n[k] = 1 + rn((u32)n[k]);
        } else if (kind == 3) { /* the header says a different size */
            size = 1 + rn(size + 100);
        }
        run_init(&run[k], size, ex, (u32)serial * 2 + (u32)k);
    }
    size_t pos[2] = {0, 0};
    int live = 1 + two;
    while (live) {
        for (int k = 0; k < 1 + two; ++k) {
            if (run[k].done || pos[k] >= n[k])
                continue;
            u32 c = next_chunk(mode, pos[k] == 0);
            if (c > n[k] - pos[k])
                c = (u32)(n[k] - pos[k]);
            if (flips && rn(5) == 0)
                khdays_unpack_cache = (int)rn(2);
            feed(&run[k], src[k] + pos[k], c, serial);
            pos[k] += c;
        }
        live = 0;
        for (int k = 0; k < 1 + two; ++k)
            if (!run[k].done && pos[k] < n[k])
                live = 1;
    }
    for (int k = 0; k < 1 + two; ++k) {
        run_finish(&run[k], serial);
        free(own[k]);
    }
}

int main(void)
{
    rng_state ^= 12345;
    /* phase 1: plenty of room, repeats: hits must happen */
    khdays_unpack_cache = 1;
    khdays_unpack_cache_mb = 64;
    build_pool(12, 60000);
    for (int i = 0; i < 1500; ++i)
        scenario(i, 0);
    take_stats();
    printf("phase 1: hit %u decoded %u kept %u uncacheable %u evicted %u\n", st_hit, st_dec, st_kept, st_unc, st_ev);
    if (st_hit < 200)
        FAIL("phase 1: too few hits (%u): the cache is not exercised", st_hit);
    /* phase 2: ab flips between chunks */
    for (int i = 0; i < 1500; ++i)
        scenario(2000 + i, 1);
    take_stats();
    /* phase 3: 1 MB budget against about 8 MB of streams: evictions */
    khdays_unpack_cache_reset();
    khdays_unpack_cache = 1;
    khdays_unpack_cache_mb = 1;
    build_pool(40, 400000);
    unsigned ev0 = st_ev;
    for (int i = 0; i < 1500; ++i)
        scenario(5000 + i, i & 1);
    take_stats();
    printf("phase 3: hit %u evicted %u\n", st_hit, st_ev - ev0);
    if (st_ev - ev0 == 0)
        FAIL("phase 3: no eviction happened");
    /* phase 4: off throughout: nothing kept, nothing hit */
    khdays_unpack_cache_reset();
    khdays_unpack_cache = 0;
    take_stats();
    unsigned h0 = st_hit, k0 = st_kept;
    for (int i = 0; i < 300; ++i)
        scenario(9000 + i, 0);
    take_stats();
    if (st_hit != h0 || st_kept != k0)
        FAIL("phase 4: the cache kept or hit while off");
    if (fails) {
        printf("unpack_cache_test: FAIL (%d)\n", fails);
        return 1;
    }
    printf("unpack_cache_test: PASS (%u hits, %u kept, %u evicted over 4 phases)\n", st_hit, st_kept, st_ev);
    return 0;
}
