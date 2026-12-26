// SPDX-License-Identifier: MIT
// Copyright (c) 2026 fildicio and contributors
// room_half.h as EV_S 24 uses it: the Sandlot's two models drawn, the first hidden, the second shown alone.
#include "../../port/runtime/mods/room_half.h"
#include <cstdio>
static int bad = 0;
static void check(bool ok, const char *what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++bad;
    }
}
int main()
{
    const std::string w = "mi/wd/wd_tt", a = w + "@19", b = w + "@1a", c = w + "@20";
    for (int order = 0; order < 2; ++order) { // the whole drawn before the half, and after it
        khdays::room::Halves h;
        unsigned f = 10;
        for (; f < 20; ++f) {
            if (order == 0)
                h.whole(w, a, f);
            check(h.half(w, b, f, true) == nullptr, "both on the screen: nothing twice");
            if (order == 1)
                h.whole(w, a, f);
        }
        f += 9; // both hidden a while
        const std::string *p = h.half(w, b, f, true);
        check(p != nullptr && *p == a, "the half alone: the whole in its place");
        h.half(w, b, ++f, true);
        check(h.half(w, b, f, false) == nullptr, "no cutscene: never");
        h.whole(w, a, ++f);
        if (order == 0)
            check(h.half(w, b, f, true) == nullptr, "the whole shown again");
        check(h.half("mi/wd/wd_bb", "mi/wd/wd_bb@7", f, true) == nullptr, "another world: none known");
    }
    khdays::room::Halves h; // a second whole of the world drawn later in each frame does not take the half over
    for (unsigned f = 1; f < 5; ++f) {
        h.whole(w, a, f);
        h.half(w, b, f, true);
        h.whole(w, c, f);
    }
    const std::string *p = h.half(w, b, 9, true);
    check(p != nullptr && *p == a, "the pair kept");
    std::printf("room_half_test: %s\n", bad ? "FAIL" : "PASS");
    return bad != 0;
}
