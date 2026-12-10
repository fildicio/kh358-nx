/* hd_hw_tex2d = ab's lever (wip-compress): the ++lever_turn guard in port/host/switch/compose2d_deko3d.c
 * (the gpu2d line's block, the ab levers' turn) proven to advance for the documented measurement pair
 * gpu2d_split = on, gpu2d_empty = on, hd_hw_tex2d = ab -- the pair HWTEX2D_REPORT.md's numbers came from.
 *
 * The bug this pins: the guard listed every ab lever's flag but hd_hw_tex2d's, so with that pair (no
 * other flag = ab) lever_turn never moved, hd_hw_tex2d_on's bit 3 stayed 0, and the variant took 0
 * composes in every window -- sd-1210-1034.log's "the lever off or ab's off turn all window", the
 * 22.1 ms all walk.
 *
 * The machinery below is compose2d_deko3d.c's own copied (lever_turn, the guard, hd_hw_tex2d_on); the
 * source-text section then reads the real file (from the repository root) and fails if the guard there
 * stops naming hd_hw_tex2d -- so a change to the code, not only to this copy, is caught.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -Werror \
 *      -o build/tests/compr_lever_test tools/tests/compr_lever_test.c && build/tests/compr_lever_test
 * Sabotage (must print FAIL and exit 1): the same with -DCOMPR_LEVER_SABOTAGE (the guard drops
 * hd_hw_tex2d again -- the pair's lever stuck, (2) catches it).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int ok, const char *what, unsigned long long a, unsigned long long b)
{
    if (!ok) {
        printf("FAIL %s: %llu vs %llu\n", what, a, b);
        ++failures;
    }
}

/* the settings the guard and the lever read (switch_sys.h's fields, only these) */
typedef struct Flags {
    int hd_2d_fast, hd_2d_texcache, hd_2d_split, hd_2d_gl, gpu2d_quads, gpu2d_split, gpu2d_screen_rows,
        gpu2d_hoists, gpu2d_empty, hd_hw_tex2d;
} Flags;

/* compose2d_deko3d.c's ++lever_turn guard, copied; the sabotage is the guard before the fix
 * (every ab lever but hd_hw_tex2d's named) */
static int lever_guard(const Flags *f)
{
    return f->hd_2d_fast == 2 || f->hd_2d_texcache == 2 || f->hd_2d_split == 2 || f->hd_2d_gl == 2 ||
           f->gpu2d_quads == 2 || f->gpu2d_split == 2 || f->gpu2d_screen_rows == 2 || f->gpu2d_hoists == 2 ||
           f->gpu2d_empty == 2
#ifndef COMPR_LEVER_SABOTAGE
           || f->hd_hw_tex2d == 2
#endif
        ;
}

/* compose2d_deko3d.c's hd_hw_tex2d_on, copied (its own lever_turn bit: 8-turn blocks) */
static int hd_hw_tex2d_on(unsigned lever_turn, int setting)
{
    return setting == 2 ? (int)((lever_turn >> 3) & 1u) : setting;
}

int main(void)
{
    /* (1) the documented pair: gpu2d_split = on, gpu2d_empty = on, hd_hw_tex2d = ab */
    const Flags pair = {0, 0, 0, 0, 0, 1, 0, 0, 1, 2};
    unsigned lever_turn = 0u;
    unsigned on_turns = 0u, off_turns = 0u;

    /* (2) 24 turns (7200 composes, 300 a turn): the lever must move and the variant must see both
     * its on and its off turns -- 8-turn blocks ((turn >> 3) & 1), the turn's composes before the
     * increment as compose2d_deko3d.c runs them */
    for (unsigned turn = 0; turn < 24u; ++turn) {
        if (hd_hw_tex2d_on(lever_turn, pair.hd_hw_tex2d)) {
            ++on_turns;
        } else {
            ++off_turns;
        }
        if (lever_guard(&pair)) {
            ++lever_turn;
        }
    }
    check(lever_turn == 24u, "the lever moves every turn", lever_turn, 24u);
    check(on_turns == 8u, "the variant's on turns", on_turns, 8u);  /* turns 8-15 */
    check(off_turns == 16u, "its off turns", off_turns, 16u);

    /* (3) a pair with no ab flag at all: the lever must NOT move (no spurious windows) */
    lever_turn = 0u;
    const Flags plain = {0, 0, 0, 0, 0, 1, 0, 0, 1, 1};
    for (unsigned turn = 0; turn < 24u; ++turn) {
        if (lever_guard(&plain)) {
            ++lever_turn;
        }
    }
    check(lever_turn == 0u, "no ab flag: no turn", lever_turn, 0u);

    /* (4) the source-text section: the real guard still names hd_hw_tex2d (run from the repo root) */
    {
        FILE *f = fopen("port/host/switch/compose2d_deko3d.c", "rb");
        if (f != NULL) {
            char text[1 << 20];
            size_t n = fread(text, 1, sizeof(text) - 1u, f);
            char *lever, *named;
            text[n] = '\0';
            fclose(f);
            lever = strstr(text, "++lever_turn");
            named = strstr(text, "hd_hw_tex2d == 2"); /* the fix's own line, in the guard before it */
            check(lever != NULL && named != NULL && named < lever, "the guard names hd_hw_tex2d", 1, 0);
        } else {
            printf("note: compose2d_deko3d.c not found (not run from the repo root?): the source check skipped\n");
        }
    }

    if (failures) {
        printf("FAIL compr_lever: %d checks\n", failures);
        return 1;
    }
    printf("PASS compr_lever\n");
    return 0;
}
