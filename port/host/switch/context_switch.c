/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The contexts on the Switch (context.h): the switch is the port's own (context_aarch64.S); each
 * context runs on a stack the port allocates, in the game's memory when the runtime provides it
 * (memory_switch.c), as on Windows. There are no guard pages: the stacks area's granule below
 * each stack reads as zero instead of stopping a runaway -- a correctness (not gameplay) gap the
 * PC's memory map has and the Switch's one flat mapping cannot. */
#include "../app/context.h"

#include <stdlib.h>
/* memalign's declaration (newlib keeps it in malloc.h, not stdlib.h): without it the call is
 * implicit, int-typed, and the returned pointer is truncated to its sign-extended low half. */
#include <malloc.h>
#include <stdio.h>
#include <string.h>

struct KhdaysContext {
    void *sp;             /* its stack pointer where it stopped (khdays_context_jump) */
    unsigned char *stack; /* its stack's lowest address; NULL: the thread's own stack */
    size_t size;
    void (*release)(void *stack, size_t size); /* how its stack is given back */
    void (*entry)(void *argument);
    void *argument;
};

void khdays_context_jump(void **save_sp, void *load_sp);
void khdays_context_trampoline(void);

/* The game's threads all switch on one host thread, so one "current" is enough. */
static KhdaysContext *current;

static void *(*allocate_stack)(size_t size);
static void (*release_stack)(void *stack, size_t size);

void khdays_context_stack_source(void *(*allocate)(size_t size), void (*release)(void *stack, size_t size))
{
    allocate_stack = allocate;
    release_stack = release;
}

/* A stack in the host's own memory. There is no guard page below it (see the top of the file). */
static void *host_stack(size_t size)
{
    unsigned char *base = (unsigned char *)memalign(16, size);
    if (base == NULL) {
        return NULL;
    }
    return base;
}

static void host_release(void *stack, size_t size)
{
    (void)size;
    free(stack);
}

/* A context's stack size: what the executable asks for its main thread on the PC (its header's
 * stack reserve). The Switch's build has no header to read; the same 1 MiB MSVC gives a
 * windowed program by default is what the PC port runs with, so it is safe here too. */
static size_t stack_size(void)
{
    static const size_t reserve = 0x100000;
    return (reserve + 0xffff) & ~(size_t)0xffff;
}

void khdays_context_started(KhdaysContext *context)
{
    context->entry(context->argument);
    /* an entry must never return (context.h): stop the process at once. This was the port's one
     * fully silent stop -- no line, no report, nothing but the app gone (3 Dec 15:33: the field at
     * frame ~2018, healthy to its last logged second, closed with no Atmosphere report, no erpt,
     * and every other stop path leaves its own flushed stderr line). The entry's address below,
     * named against the ELF, is what says which context came back: the game's main, a DS thread's
     * entry, or the boot after a reset -- and if a future death still leaves nothing at all, the
     * stop was not ours but the host's, which is the diagnosis the class-B hunt needs. */
    fprintf(stderr, "khdays-native: a context entry returned (entry %p, context %p): stopping\n",
            (void *)context->entry, (void *)context);
    fflush(stderr);
    exit(3);
}

KhdaysContext *khdays_context_init(void)
{
    KhdaysContext *context = (KhdaysContext *)calloc(1, sizeof(*context));
    if (context != NULL) {
        current = context;
    }
    return context;
}

KhdaysContext *khdays_context_current(void)
{
    return current;
}

KhdaysContext *khdays_context_create(void (*entry)(void *argument), void *argument)
{
    KhdaysContext *context = (KhdaysContext *)calloc(1, sizeof(*context));
    unsigned long long *frame;
    if (context == NULL) {
        return NULL;
    }
    context->size = stack_size();
    context->stack = (unsigned char *)(allocate_stack ? allocate_stack(context->size) : host_stack(context->size));
    context->release = allocate_stack ? release_stack : host_release;
    if (context->stack == NULL) {
        free(context);
        return NULL;
    }
    context->entry = entry;
    context->argument = argument;
    /* Build the frame the first switch to it pops (context_aarch64.S): it returns into the
     * trampoline, which starts the context with its KhdaysContext in x19. */
    frame = (unsigned long long *)(context->stack + context->size);
    *--frame = (unsigned long long)khdays_context_trampoline; /* x30: the first return */
    *--frame = 0;                                           /* x29: the frame pointer */
    *--frame = 0; /* x28 */
    *--frame = 0; /* x27 */
    *--frame = 0; /* x26 */
    *--frame = 0; /* x25 */
    *--frame = 0; /* x24 */
    *--frame = 0; /* x23 */
    *--frame = 0; /* x22 */
    *--frame = 0; /* x21 */
    *--frame = 0; /* x20 */
    *--frame = (unsigned long long)context; /* x19: the trampoline's argument */
    *--frame = 0;                           /* d8 */
    *--frame = 0;                           /* d9 */
    *--frame = 0;                           /* d10 */
    *--frame = 0;                           /* d11 */
    *--frame = 0;                           /* d12 */
    *--frame = 0;                           /* d13 */
    *--frame = 0;                           /* d14 */
    *--frame = 0;                           /* d15 */
    context->sp = frame;
    return context;
}

void khdays_context_switch(KhdaysContext *to)
{
    KhdaysContext *from = current;
    if (to == from) {
        return;
    }
    current = to;
    khdays_context_jump(&from->sp, to->sp);
}

void khdays_context_delete(KhdaysContext *context)
{
    if (context->stack != NULL) {
        context->release(context->stack, context->size);
    }
    free(context);
}
