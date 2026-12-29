/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Work the game's thread splits with a helper thread (split.h). */
#include "split.h"
#include "waits.h" /* cpu_trim's window's ms (khdays_waits_ms) */

#ifdef KHDAYS_SWITCH
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>

int khdays_switch_sys_pin(int core, const char *who); /* switch_sys.c */
int khdays_switch_sys_pin_spare(int fallback, const char *who);
int khdays_switch_cloth_core(void); /* profile_switch.c: settings.ini cloth_core */
void khdays_switch_sys_raise(int steps, const char *who);
int khdays_switch_cpu_trim_on(void); /* host/switch/compose2d_deko3d.c: cpu_trim's ab turn */

/* One job at a time, numbered from 1. The helper joins a job by taking its number from `open_job`;
 * the caller, its own pieces done, takes it back if the helper never came (then nothing waits on a
 * helper still asleep or busy with the compose), else waits for `finished_job`: a piece at most. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t go = PTHREAD_COND_INITIALIZER;
static pthread_cond_t done_cv = PTHREAD_COND_INITIALIZER; /* cpu_trim's wait (below) */
static struct {
    KhdaysSplitFn fn;
    void *ctx;
    int n, grain;
    unsigned id;
    int signal; /* cpu_trim: the helper ends this job with a done_cv signal, not a yield-spin */
} job;
static atomic_int next_piece;
static atomic_uint open_job, finished_job;
static unsigned posted;
static atomic_flag in_use = ATOMIC_FLAG_INIT; /* a second caller at once (or a piece's own split) runs alone */
static int state; /* 0 not started, 1 running, -1 would not start */

static void run_pieces(KhdaysSplitFn fn, void *ctx, int n, int grain)
{
    for (;;) {
        const int begin = atomic_fetch_add_explicit(&next_piece, grain, memory_order_relaxed);
        if (begin >= n) {
            return;
        }
        fn(ctx, begin, begin + grain < n ? begin + grain : n);
    }
}

static void *helper_main(void *unused)
{
    unsigned seen = 0;
    (void)unused;
    khdays_switch_sys_pin(2, "the game's helper");
    /* above the tasks' worker on the same core: a split the game's thread waits on comes before a
     * cloth tick nothing waits on (equal priorities never take turns while one runs) */
    khdays_switch_sys_raise(1, "the game's helper");
    for (;;) {
        KhdaysSplitFn fn;
        void *ctx;
        int n, grain, signal;
        unsigned id;
        pthread_mutex_lock(&lock);
        while (posted == seen) {
            pthread_cond_wait(&go, &lock);
        }
        seen = posted;
        fn = job.fn;
        ctx = job.ctx;
        n = job.n;
        grain = job.grain;
        signal = job.signal;
        id = job.id;
        pthread_mutex_unlock(&lock);
        unsigned expected = id;
        if (atomic_compare_exchange_strong_explicit(&open_job, &expected, 0u, memory_order_acq_rel,
                                                    memory_order_relaxed)) {
            run_pieces(fn, ctx, n, grain);
            atomic_store_explicit(&finished_job, id, memory_order_release);
            if (signal) {
                /* cpu_trim's wait (below): the caller may be on done_cv -- wake it. The store above
                 * comes before the lock, so the caller either sees it before waiting or gets this */
                pthread_mutex_lock(&lock);
                pthread_cond_broadcast(&done_cv);
                pthread_mutex_unlock(&lock);
            }
        }
    }
    return NULL;
}

/* CPU_TRIM's window's numbers (khdays_split_stats_log below): the helper waits, and how the caller
 * waited for them (a yield-spin today, a condvar wait behind cpu_trim) */
static unsigned long long split_stat_waits, split_stat_spun, split_stat_ticks, split_stat_cv, split_stat_cv_ticks;

void khdays_split(KhdaysSplitFn fn, void *ctx, int n, int grain)
{
    unsigned id, expected;
    if (grain < 1) {
        grain = 1;
    }
    if (n <= grain || atomic_flag_test_and_set_explicit(&in_use, memory_order_acquire)) {
        fn(ctx, 0, n);
        return;
    }
    if (state == 0) {
        pthread_t thread;
        state = pthread_create(&thread, NULL, helper_main, NULL) == 0 ? 1 : -1;
        if (state < 0) {
            fprintf(stderr, "split: the game's helper would not start: one core does the work\n");
        }
    }
    if (state < 0) {
        fn(ctx, 0, n);
        atomic_flag_clear_explicit(&in_use, memory_order_release);
        return;
    }
    pthread_mutex_lock(&lock);
    id = job.id + 1u ? job.id + 1u : 1u;
    job.fn = fn;
    job.ctx = ctx;
    job.n = n;
    job.grain = grain;
    job.id = id;
    /* cpu_trim's cut (done_cv above): waited on instead of yield-spun -- the spin burns the game
     * thread's whole quantum until the helper's chunk lands; the wait burns none. Same results:
     * the same pieces, the same finish, only how the caller sleeps until it. The helper is told
     * once here, per job, so the two sides of a window's flip can never disagree (a wait with no
     * signal coming would hang the game) */
    job.signal = khdays_switch_cpu_trim_on() ? 1 : 0;
    atomic_store_explicit(&next_piece, 0, memory_order_relaxed);
    atomic_store_explicit(&open_job, id, memory_order_release);
    ++posted;
    pthread_cond_signal(&go);
    pthread_mutex_unlock(&lock);
    run_pieces(fn, ctx, n, grain);
    expected = id;
    if (atomic_compare_exchange_strong_explicit(&open_job, &expected, 0u, memory_order_acq_rel,
                                                memory_order_relaxed)) {
        atomic_flag_clear_explicit(&in_use, memory_order_release);
        return; /* the helper never joined: all the pieces ran here */
    }
    {
        const unsigned long long wait_at = khdays_waits_begin(); /* waits.h: a halt's `split helper' piece */
        const unsigned long long span_at = khdays_waits_ticks();
        if (job.signal) {
#ifdef CPU_TRIM_SPLIT_SABOTAGE
            /* the careless cut: nobody waits -- the caller runs on while the helper's chunk is
             * still out (cpu_split_test.sh must catch the half-done pieces) */
#else
            pthread_mutex_lock(&lock);
            while (atomic_load_explicit(&finished_job, memory_order_acquire) != id) {
                pthread_cond_wait(&done_cv, &lock);
            }
            pthread_mutex_unlock(&lock);
#endif
            ++split_stat_cv;
            split_stat_cv_ticks += khdays_waits_ticks() - span_at;
        } else {
            while (atomic_load_explicit(&finished_job, memory_order_acquire) != id) {
                sched_yield();
            }
            ++split_stat_spun;
            split_stat_ticks += khdays_waits_ticks() - span_at;
        }
        khdays_waits_end(KHDAYS_WAITS_SPLIT, wait_at);
        ++split_stat_waits; /* cpu_trim's window's numbers */
    }
    atomic_flag_clear_explicit(&in_use, memory_order_release);
}

void khdays_split_stats_log(const char *label)
{
    void log_present(const char *format, ...); /* host/switch's present thread's */
    const unsigned long long waits = split_stat_waits, spun = split_stat_spun, cv = split_stat_cv;
    const double spin_ms = khdays_waits_ms(split_stat_ticks), cv_ms = khdays_waits_ms(split_stat_cv_ticks);
    split_stat_waits = split_stat_spun = split_stat_ticks = split_stat_cv = split_stat_cv_ticks = 0;
    log_present("cpu_trim: split: %llu helper waits in the window that just ran: %llu yield-spun "
                "(%.2f ms of the game thread's CPU burned), %llu waited on the condition "
                "(%.2f ms slept, that much of the game thread's CPU kept) [%s]",
                waits, spun, spin_ms, cv, cv_ms, label);
}

/* The tasks: a ring taken from in order, `taken` and `queued` counting up. Ticket t is slot (t - 1) % TASKS, whose
 * `ticket` stays its last one and `over` says whether that has run; a slot is given again only once over, so a slot
 * holding another ticket means the one asked about is over. Two workers: with several bodies in cloth (the castle's
 * hub: five, 21 ms a frame, 29 Dec's log) one worker held core 3 for two thirds of the time, and the HUD's drawings
 * and the loads there waited 0.3-1.5 s; the second, on core 2, takes a task only when the first has one behind it.
 * Two tasks at once must share nothing they write (secondary/model_link.cpp: each its actor's own state, the rig
 * read only, the room under its lock). Everything here is under task_lock. */
#define TASKS 32
static pthread_mutex_t task_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t task_go = PTHREAD_COND_INITIALIZER, task_go2 = PTHREAD_COND_INITIALIZER,
                      task_done = PTHREAD_COND_INITIALIZER;
static struct {
    KhdaysTaskFn fn;
    void *ctx;
    unsigned long long ticket;
    int over;
} tasks[TASKS];
static unsigned long long queued, taken; /* 64 bits: never wrap, a ticket never 0 */
static int task_first_busy;              /* the first worker runs one */
static int task_state;                   /* as `state` */
static int task2_state;                  /* the second worker's; the poster's alone */
static atomic_int task_on_spare;         /* the first worker has core 3: core 2 has room for a second */

static void run_tasks(pthread_cond_t *wake, int first)
{
    for (;;) {
        pthread_mutex_lock(&task_lock);
        while (taken == queued) {
            pthread_cond_wait(wake, &task_lock);
        }
        const unsigned slot = (unsigned)(taken++ % TASKS);
        const KhdaysTaskFn fn = tasks[slot].fn;
        void *const ctx = tasks[slot].ctx;
        task_first_busy |= first;
        pthread_mutex_unlock(&task_lock);
        fn(ctx);
        pthread_mutex_lock(&task_lock);
        if (first) {
            task_first_busy = 0;
        }
#ifndef TASKS_SABOTAGE
        tasks[slot].over = 1;
#else
        for (int i = 0; i < TASKS; ++i) {
            tasks[i].over = 1; /* one worker's old rule: a later ticket's end taken for the earlier ones' */
        }
#endif
        pthread_cond_broadcast(&task_done);
        pthread_mutex_unlock(&task_lock);
    }
}

static void *task_main(void *unused)
{
    (void)unused;
    /* cloth_core: core 3 (default), the NSP's 4th, off the sound's core 2 (Roxas's cloth and hair ticks: 10-12%
     * of it); 2 as before. hbmenu's NRO has no core 3: core 2 there. Raised below, it runs ahead of core 3's
     * loads (imports, first texture reads) and the log, so a load does not hold up a tick the game waits for. */
    if (khdays_switch_cloth_core() == 2) {
        khdays_switch_sys_pin(2, "the game's tasks");
    } else if (khdays_switch_sys_pin_spare(2, "the game's tasks") == 3) {
        atomic_store_explicit(&task_on_spare, 1, memory_order_release);
    }
    /* above core 2's equal threads (the HUD's worker draws 40-130 ms at a time, and the kernel never switches
     * between equal priorities on its own): the game's thread waits for these (khdays_task_wait) */
    khdays_switch_sys_raise(1, "the game's tasks");
    run_tasks(&task_go, 1);
    return NULL;
}

static void *task2_main(void *unused)
{
    (void)unused;
    /* not raised: the sound, the game's helper and the compose helper (all waited for) go before it on core 2 */
    khdays_switch_sys_pin(2, "the game's second tasks");
    run_tasks(&task_go2, 0);
    return NULL;
}

static int task_thread(void *(*body)(void *))
{
    pthread_attr_t attr;
    pthread_t thread;
    int made;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    made = pthread_create(&thread, &attr, body, NULL) == 0 ? 1 : -1;
    pthread_attr_destroy(&attr);
    return made;
}

int khdays_tasks_later(void)
{
    return task_state >= 0;
}

unsigned long long khdays_task_post(KhdaysTaskFn fn, void *ctx)
{
    unsigned long long ticket = 0;
    if (task_state == 0) {
        task_state = task_thread(task_main);
        if (task_state < 0) {
            fprintf(stderr, "split: the game's task worker would not start: its tasks run where posted\n");
        }
    }
    if (task_state > 0) {
        int behind = 0;
        pthread_mutex_lock(&task_lock);
        const unsigned slot = (unsigned)(queued % TASKS);
        if (tasks[slot].ticket == 0 || tasks[slot].over) {
            tasks[slot].fn = fn;
            tasks[slot].ctx = ctx;
            tasks[slot].over = 0;
            ticket = tasks[slot].ticket = ++queued;
            behind = queued - taken + (unsigned long long)task_first_busy > 1;
            pthread_cond_signal(&task_go);
            if (behind && task2_state > 0) {
                pthread_cond_signal(&task_go2);
            }
        }
        pthread_mutex_unlock(&task_lock);
        if (behind && task2_state == 0 && atomic_load_explicit(&task_on_spare, memory_order_acquire)) {
            task2_state = task_thread(task2_main); /* it looks at the ring before it waits */
        }
    }
    if (ticket == 0) {
        fn(ctx);
    }
    return ticket;
}

/* under task_lock */
static int task_over(unsigned long long ticket)
{
    const unsigned slot = (unsigned)((ticket - 1u) % TASKS);
    return tasks[slot].ticket != ticket || tasks[slot].over;
}

void khdays_task_wait(unsigned long long ticket)
{
    unsigned long long wait_at;
    if (ticket == 0) {
        return;
    }
    wait_at = khdays_waits_begin(); /* waits.h: a halt's `cloth task' piece */
    pthread_mutex_lock(&task_lock);
    while (!task_over(ticket)) {
        pthread_cond_wait(&task_done, &task_lock);
    }
    pthread_mutex_unlock(&task_lock);
    khdays_waits_end(KHDAYS_WAITS_TASK, wait_at);
}

int khdays_task_done(unsigned long long ticket)
{
    int finished;
    if (ticket == 0) {
        return 1;
    }
    pthread_mutex_lock(&task_lock);
    finished = task_over(ticket);
    pthread_mutex_unlock(&task_lock);
    return finished;
}

#else

void khdays_split(KhdaysSplitFn fn, void *ctx, int n, int grain)
{
    (void)grain;
    fn(ctx, 0, n);
}

int khdays_tasks_later(void)
{
    return 0;
}

unsigned long long khdays_task_post(KhdaysTaskFn fn, void *ctx)
{
    fn(ctx);
    return 0;
}

void khdays_task_wait(unsigned long long ticket)
{
    (void)ticket;
}

int khdays_task_done(unsigned long long ticket)
{
    (void)ticket;
    return 1;
}

#endif
