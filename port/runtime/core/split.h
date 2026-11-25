/* Work the game's thread splits with a helper thread (the Switch's third core): the chunks of [0, n)
 * taken by whichever thread is free, so a helper busy elsewhere costs nothing but its own chunk.
 * Elsewhere (the PC) the caller runs them all, in order. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Runs fn(ctx, begin, end) over [0, n) in pieces of `grain`; returns when all have run. The pieces
 * may run at once on two threads: each must touch only its own part of what it writes. */
typedef void (*KhdaysSplitFn)(void *ctx, int begin, int end);
void khdays_split(KhdaysSplitFn fn, void *ctx, int n, int grain);

#ifdef __cplusplus
}
#endif
