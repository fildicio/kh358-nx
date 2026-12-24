/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The unpack cache (unpack_cache.h): one trie node per decoder call, LRU under a byte budget. */
#include "unpack_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#ifdef _MSC_VER
#define UC_TLS __declspec(thread)
#else
#define UC_TLS _Thread_local
#endif

volatile int khdays_unpack_cache;
volatile int khdays_unpack_cache_mb = 32;

#define MAX_IN 4096u            /* a chunk longer than a sector is run, never kept */
#define MAX_OUT (256u * 1024u)  /* so is a call that wrote more than this */
#define BUCKETS 8192u
#define SLOTS 16u               /* streams followed at once (the game's loaders hold two contexts) */

typedef struct Node {
    struct Node *hnext;
    struct Node *prev, *next; /* LRU: head = newest */
    unsigned long long id, parent, hash;
    int root;                  /* a stream's first kept call: keyed by the seed state, not a parent */
    int s_count, s_length;
    unsigned s_flags, s_flag_index, s_length_flg, s_ex;
    unsigned len, out_n;
    unsigned char *in, *out;
    int count, length, result; /* the state after the call */
    unsigned flags, flag_index, length_flg;
    unsigned long long total;  /* bytes written since the root, this call's included */
    size_t cost;
} Node;

typedef struct {
    const void *ctx;
    unsigned long long stamp; /* LRU of slots */
    int chain;                /* the state below is the one after a kept call: a following call may continue it */
    unsigned long long node_id, total;
    unsigned char *dest_next;
    int count, length;
    unsigned flags, flag_index, length_flg, ex;
    /* the call in progress (enter -> leave) */
    int pending, pre_count;
    int p_cont;
    unsigned long long p_parent, p_since;
    int s_count, s_length;
    unsigned s_flags, s_flag_index, s_length_flg, s_ex;
    double t0;
} Slot;

static Node *buckets[BUCKETS];
static Node *lru_head, *lru_tail;
static size_t used_bytes, node_count;
static unsigned long long next_id = 1, slot_clock;
static Slot slots[SLOTS];

/* the window's counters (khdays_unpack_stats_line) */
static unsigned c_calls, c_hits, c_decoded, c_stored, c_skipped, c_evicted;
static unsigned long long c_in, c_out_hit, c_out_dec;
static double c_ms_dec, c_ms_copy, c_ms_lookup, c_ms_store;

static UC_TLS int t_out[7];
static UC_TLS int t_reach;

#ifdef _WIN32
static SRWLOCK lock_ = SRWLOCK_INIT;
static void lock(void) { AcquireSRWLockExclusive(&lock_); }
static void unlock(void) { ReleaseSRWLockExclusive(&lock_); }
static double now_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (f.QuadPart == 0)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
static pthread_mutex_t lock_ = PTHREAD_MUTEX_INITIALIZER;
static void lock(void) { pthread_mutex_lock(&lock_); }
static void unlock(void) { pthread_mutex_unlock(&lock_); }
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
#endif

static unsigned long long mix(unsigned long long h, unsigned long long v)
{
    h ^= v;
    h *= 0x9E3779B97F4A7C15ull;
    h ^= h >> 29;
    return h;
}

static unsigned long long hash_bytes(unsigned long long h, const unsigned char *p, unsigned n)
{
    unsigned i = 0;
    for (; i + 8 <= n; i += 8) {
        unsigned long long w;
        memcpy(&w, p + i, 8);
        h = mix(h, w);
    }
    if (i < n) {
        unsigned long long w = 0;
        memcpy(&w, p + i, n - i);
        h = mix(h, w);
    }
    return mix(h, n);
}

static unsigned long long key_of(unsigned long long parent, int count, unsigned flags, unsigned flag_index, int length,
                                 unsigned length_flg, unsigned ex, const unsigned char *data, unsigned len)
{
    unsigned long long h = mix(0x1234567ull, parent);
    if (parent == 0) {
        h = mix(h, (unsigned long long)(unsigned)count);
        h = mix(h, flags | (unsigned long long)flag_index << 8 | (unsigned long long)length_flg << 16 |
                       (unsigned long long)ex << 24);
        h = mix(h, (unsigned long long)(unsigned)length);
    }
    return hash_bytes(h, data, len);
}

static void lru_unlink(Node *n)
{
    if (n->prev)
        n->prev->next = n->next;
    else
        lru_head = n->next;
    if (n->next)
        n->next->prev = n->prev;
    else
        lru_tail = n->prev;
    n->prev = n->next = NULL;
}

static void lru_push(Node *n)
{
    n->prev = NULL;
    n->next = lru_head;
    if (lru_head)
        lru_head->prev = n;
    lru_head = n;
    if (!lru_tail)
        lru_tail = n;
}

static void drop(Node *n)
{
    Node **pp = &buckets[n->hash & (BUCKETS - 1u)];
    while (*pp && *pp != n)
        pp = &(*pp)->hnext;
    if (*pp)
        *pp = n->hnext;
    lru_unlink(n);
    used_bytes -= n->cost;
    --node_count;
    free(n);
}

static size_t budget(void)
{
    int mb = khdays_unpack_cache_mb;
    if (mb < 1)
        mb = 1;
    if (mb > 512)
        mb = 512;
    return (size_t)mb * 1024u * 1024u;
}

static Slot *slot_for(const void *ctx)
{
    Slot *oldest = &slots[0];
    unsigned i;
    for (i = 0; i < SLOTS; ++i) {
        if (slots[i].ctx == ctx) {
            slots[i].stamp = ++slot_clock;
            return &slots[i];
        }
        if (slots[i].stamp < oldest->stamp)
            oldest = &slots[i];
    }
    memset(oldest, 0, sizeof(*oldest));
    oldest->ctx = ctx;
    oldest->stamp = ++slot_clock;
    return oldest;
}

static int overlaps(const unsigned char *a, size_t an, const unsigned char *b, size_t bn)
{
    return a < b + bn && b < a + an;
}

static Node *find(unsigned long long key, unsigned long long parent, int count, unsigned flags, unsigned flag_index,
                  int length, unsigned length_flg, unsigned ex, const unsigned char *data, unsigned len)
{
    Node *n;
    for (n = buckets[key & (BUCKETS - 1u)]; n; n = n->hnext) {
        if (n->hash != key || n->parent != parent || n->len != len)
            continue;
        if (parent == 0 && (n->s_count != count || n->s_flags != flags || n->s_flag_index != flag_index ||
                            n->s_length != length || n->s_length_flg != length_flg || n->s_ex != ex))
            continue;
        if (len != 0 && memcmp(n->in, data, len) != 0) /* the chunk, byte for byte */
            continue;
        return n;
    }
    return NULL;
}

#ifdef KHDAYS_SWITCH
#include "stall_parts.h"
static unsigned long long part_at; /* STALLPARTS: the call's start (the decoder is the game's host thread's alone) */
#endif
int khdays_unpack_enter(const void *context, unsigned char *dest, const unsigned char *data, unsigned int len,
                        int dest_count, unsigned int flags, unsigned int flag_index, int length,
                        unsigned int length_flg, unsigned int ex_format)
{
    const double ta = now_ms();
#ifdef KHDAYS_SWITCH
    part_at = khdays_stall_part_now();
#endif
    Slot *s;
    Node *n = NULL;
    unsigned long long parent, since, key;
    int cont;
    double tb;

    lock();
    ++c_calls;
    c_in += len;
    s = slot_for(context);
    s->pre_count = dest_count;
    s->pending = 0;
    if (!khdays_unpack_cache || len > MAX_IN) {
        s->chain = 0;
        s->t0 = now_ms();
        unlock();
        return 0;
    }
    cont = s->chain && s->dest_next == dest && s->count == dest_count && s->flags == flags &&
           s->flag_index == flag_index && s->length == length && s->length_flg == length_flg && s->ex == ex_format;
    parent = cont ? s->node_id : 0;
    since = cont ? s->total : 0;
    key = key_of(parent, dest_count, flags, flag_index, length, length_flg, ex_format, data, len);
    n = find(key, parent, dest_count, flags, flag_index, length, length_flg, ex_format, data, len);
    if (n && overlaps(dest, n->out_n, data, len))
        n = NULL;
    if (n) {
        if (n->out_n != 0)
            memcpy(dest, n->out, n->out_n);
        lru_unlink(n);
        lru_push(n);
        t_out[0] = (int)n->out_n;
        t_out[1] = n->count;
        t_out[2] = (int)n->flags;
        t_out[3] = (int)n->flag_index;
        t_out[4] = n->length;
        t_out[5] = (int)n->length_flg;
        t_out[6] = n->result;
        s->chain = 1;
        s->node_id = n->id;
        s->total = n->total;
        s->dest_next = dest + n->out_n;
        s->count = n->count;
        s->flags = n->flags;
        s->flag_index = n->flag_index;
        s->length = n->length;
        s->length_flg = n->length_flg;
        s->ex = ex_format;
        ++c_hits;
        c_out_hit += n->out_n;
        c_ms_copy += now_ms() - ta;
        unlock();
#ifdef KHDAYS_SWITCH
        khdays_stall_part_add(KHDAYS_STALL_UNPACK, part_at);
#endif
        return 1;
    }
    tb = now_ms();
    c_ms_lookup += tb - ta;
    s->pending = 1;
    s->p_cont = cont;
    s->p_parent = parent;
    s->p_since = since;
    s->s_count = dest_count;
    s->s_flags = flags;
    s->s_flag_index = flag_index;
    s->s_length = length;
    s->s_length_flg = length_flg;
    s->s_ex = ex_format;
    s->t0 = tb;
    unlock();
    return 0;
}

int khdays_unpack_out(int which)
{
    return which >= 0 && which < 7 ? t_out[which] : 0;
}

void khdays_unpack_reach(int bytes)
{
    t_reach = bytes;
}

void khdays_unpack_leave(const void *context, unsigned char *dest, const unsigned char *data, unsigned int len,
                         int dest_count, unsigned int flags, unsigned int flag_index, int length,
                         unsigned int length_flg, int result)
{
    const double tc = now_ms();
#ifdef KHDAYS_SWITCH
    khdays_stall_part_add(KHDAYS_STALL_UNPACK, part_at);
#endif
    const int reach = t_reach;
    Slot *s;
    int written;
    Node *n;
    size_t cost;
    unsigned long long key;

    t_reach = 0;
    lock();
    s = slot_for(context);
    written = s->pre_count - dest_count;
    ++c_decoded;
    c_ms_dec += tc - s->t0;
    if (written > 0)
        c_out_dec += (unsigned)written;
    if (!s->pending) {
        s->chain = 0;
        unlock();
        return;
    }
    s->pending = 0;
    /* kept only when the call's reads stayed inside what this stream wrote since its root */
    if (written < 0 || (unsigned)written > MAX_OUT || len > MAX_IN || reach < 0 ||
        (unsigned long long)reach > s->p_since || overlaps(dest, (size_t)written, data, len)) {
        s->chain = 0;
        ++c_skipped;
        unlock();
        return;
    }
    key = key_of(s->p_cont ? s->p_parent : 0, s->s_count, s->s_flags, s->s_flag_index, s->s_length, s->s_length_flg,
                 s->s_ex, data, len);
    cost = sizeof(Node) + len + (size_t)written;
    if (cost > budget() / 8u) {
        s->chain = 0;
        ++c_skipped;
        unlock();
        return;
    }
    n = (Node *)malloc(cost);
    if (!n) {
        s->chain = 0;
        unlock();
        return;
    }
    memset(n, 0, sizeof(*n));
    n->in = (unsigned char *)(n + 1);
    n->out = n->in + len;
    memcpy(n->in, data, len);
    memcpy(n->out, dest, (size_t)written);
    n->len = len;
    n->out_n = (unsigned)written;
    n->id = next_id++;
    n->parent = s->p_cont ? s->p_parent : 0;
    n->hash = key;
    n->root = !s->p_cont;
    n->s_count = s->s_count;
    n->s_flags = s->s_flags;
    n->s_flag_index = s->s_flag_index;
    n->s_length = s->s_length;
    n->s_length_flg = s->s_length_flg;
    n->s_ex = s->s_ex;
    n->count = dest_count;
    n->flags = flags & 0xffu;
    n->flag_index = flag_index & 0xffu;
    n->length = length;
    n->length_flg = length_flg & 0xffu;
    n->result = result;
    n->total = s->p_since + (unsigned)written;
    n->cost = cost;
    n->hnext = buckets[key & (BUCKETS - 1u)];
    buckets[key & (BUCKETS - 1u)] = n;
    lru_push(n);
    used_bytes += cost;
    ++node_count;
    ++c_stored;
    s->chain = 1;
    s->node_id = n->id;
    s->total = n->total;
    s->dest_next = dest + written;
    s->count = dest_count;
    s->flags = n->flags;
    s->flag_index = n->flag_index;
    s->length = length;
    s->length_flg = n->length_flg;
    s->ex = s->s_ex;
    while (used_bytes > budget() && lru_tail && lru_tail != n) {
        drop(lru_tail);
        ++c_evicted;
    }
    c_ms_store += now_ms() - tc;
    unlock();
}

/* The bytes kept (the 5-minute memory line's): a plain read, a line's worth of exactness. */
unsigned long long khdays_unpack_cache_bytes(void)
{
    return (unsigned long long)used_bytes;
}

int khdays_unpack_stats_line(char *line, unsigned int room)
{
    lock();
    snprintf(line, room,
             "unpack_cache: %s: calls %u (hit %u, decoded %u, kept %u, uncacheable %u, evicted %u), in %.0f KB, "
             "out %.0f KB (%.0f from the cache), decode %.2f ms, copy+verify %.2f ms, lookup %.2f ms, keep %.2f ms; "
             "cache %.1f of %d MB in %u nodes",
             khdays_unpack_cache ? "on" : "off", c_calls, c_hits, c_decoded, c_stored, c_skipped, c_evicted,
             (double)c_in / 1024.0, (double)(c_out_hit + c_out_dec) / 1024.0, (double)c_out_hit / 1024.0, c_ms_dec,
             c_ms_copy, c_ms_lookup, c_ms_store, (double)used_bytes / 1048576.0, (int)(budget() / 1048576u),
             (unsigned)node_count);
    c_calls = c_hits = c_decoded = c_stored = c_skipped = c_evicted = 0;
    c_in = c_out_hit = c_out_dec = 0;
    c_ms_dec = c_ms_copy = c_ms_lookup = c_ms_store = 0.0;
    unlock();
    return 1;
}

void khdays_unpack_cache_reset(void)
{
    lock();
    while (lru_head)
        drop(lru_head);
    memset(slots, 0, sizeof(slots));
    unlock();
}
