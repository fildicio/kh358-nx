/* diag.c's surface without Windows' debug machinery: the crash and stall reports walk the stack
 * through the PDB and vectored exception handling, neither of which the Switch has. Names answer
 * "?", the call stack says only the failing thread, and a fatal report is stderr and the log, as
 * ever. Nothing is guessed at: the reports keep their shape, their content says what the Switch
 * can tell. */
#include "../../runtime/core/runtime.h"

#include <stdio.h>

void khdays_diag_init(void)
{
}

unsigned long long khdays_diag_symbol(const char *name)
{
    (void)name;
    return 0;
}

const char *khdays_diag_function_at(const void *address)
{
    (void)address;
    return "?";
}

void khdays_diag_stack(void)
{
    fprintf(stderr, "khdays-native: (the Switch build reports no call stack)\n");
    fflush(stderr);
}

void khdays_diag_callers(char *out, int size, int skip)
{
    (void)skip;
    if (size > 0) {
        snprintf(out, (size_t)size, "?");
    }
}

/* The two scene-tracing hooks that live in diag.c on the PC (scene_trace.c names them): the
 * Switch's reports have no script tracer, so each step is simply not recorded. */
void khdays_trace_script(void *st, void *entry)
{
    (void)st;
    (void)entry;
}

void khdays_check_update(int fn, int next)
{
    (void)fn;
    (void)next;
}
