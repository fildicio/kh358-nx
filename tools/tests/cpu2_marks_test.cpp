/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// CPU2 part 2 host test: the mission panel's mark gate (kh2_mission_panel.cpp's frame) keeps today's
// every-frame KHDAYS_UI_TEXT mark with cpu2 off, and with it on marks only while the panel's picture
// can still change -- the intro and outro's motion, a moving counter loop, a changed status, a moved
// pause spot -- and stays silent while the panel sits still. Every frame's picture is dumped as a
// hash: the gated run (emit only on marked frames, as the text collect's replay would) must come out
// bit-for-bit the always-mark run (the .sh diffs the dumps). The sabotage build (-DCPU2_SABOTAGE
// drops the status compare) leaves a changed counter unmarked and the replay stale, so its in-test
// beat checks and its dump both fail.
#define main kh2_mission_panel_test_main
#include "../../port/tests/kh2_mission_panel_test.cpp"
#undef main

#include <cstdio>
#include <functional>

namespace {
bool gated = false;
std::vector<char> marks; // per frame: did the frame mark

unsigned long long hash_bytes(const void *p, size_t n, unsigned long long h = 1469598103934665603ull)
{
    for (const unsigned char *c = static_cast<const unsigned char *>(p); n-- > 0;)
        h = (h ^ *c++) * 1099511628211ull;
    return h ? h : 1;
}

// The picture the compose would show: the panel's program (its quads), its element, its text image,
// and the state display.c reads beside them. Fields, not structs: the element's id is a pointer and
// padding bytes are uninitialised. On a replayed frame this is the last emit's -- which is exactly
// what the replay shows.
unsigned long long picture()
{
    unsigned long long h = hash_bytes(program.words, sizeof(program.words));
    h = hash_bytes(&test_element.screen, sizeof(test_element.screen), h);
    h = hash_bytes(&test_element.slot, sizeof(test_element.slot), h);
    h = hash_bytes(&test_element.x, sizeof(float) * 4, h); // x, y, w, h
    h = hash_bytes(&test_element.image, sizeof(test_element.image), h);
    if (text_image >= 0)
        h = hash_bytes(test_images.at(text_image).data(), test_images.at(text_image).size() * 4, h);
    const int state[] = {khdays_ui_mission_panel_owns(), int(khdays_ui_mission_panel_state())};
    return hash_bytes(state, sizeof(state), h);
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc != 2 || (std::string(argv[1]) != "baseline" && std::string(argv[1]) != "gated")) {
            std::cerr << "usage: cpu2_marks_test baseline|gated\n";
            return 2;
        }
        gated = std::string(argv[1]) == "gated";
        test_cpu2 = gated ? 1 : 0;
        setup();
        // The story: the intro, long stills, a moved gauge, a new description, the panel vanishing
        // and returning, a vanish-and-return mid-close, and a pause caught mid-intro. Each action's
        // frame must mark (the situation or status it changes is what the picture paints).
        std::vector<std::function<void()>> story(600);
        auto at = [&](int frame, std::function<void()> act) { story[size_t(frame) - 1] = std::move(act); };
        at(215, [] { store(0x02100194u, 140); }); // the gauge's goal moves
        at(315, [] {                              // the description is retyped
            std::memcpy(KHDAYS_W(0x02102000), u"Defeat the shadow globs", 48);
        });
        at(415, [] { test_visible = false; }); // the native panel hides: the outro
        at(465, [] { test_visible = true; });  // and returns: the intro again
        at(515, [] { test_visible = false; }); // a quick vanish and return,
        at(516, [] { test_visible = true; });  // to catch the mid-close restart
        at(520, [] { test_paused = true; });   // paused mid-intro: the motion freezes
        at(551, [] { test_paused = false; });  // and resumes

        std::vector<unsigned long long> hash;
        for (size_t i = 0; i < story.size(); ++i) {
            if (story[i])
                story[i]();
            const int before = test_marks;
            khdays_ui_mission_panel_frame(++test_tick);
            marks.push_back(char(test_marks > before));
            if (!gated || marks.back())
                khdays_ui_mission_panel_emit(); // the replay skips the emit on unmarked frames
            hash.push_back(picture());
            std::printf("%zu %016llx\n", i + 1, hash.back());
        }
        if (gated) {
            // exactness first: a frame whose picture moved and did not mark is stale on screen
            for (size_t i = 1; i < hash.size(); ++i)
                check(hash[i] == hash[i - 1] || marks[i], "the picture moved on an unmarked frame");
            // what the picture says must mark: the changed status and every situation flip
            for (int f : {215, 315, 415, 465, 515, 516, 520, 551})
                check(marks[size_t(f) - 1], "a changed input did not mark");
            // and the win: long still stretches the gate stays quiet through
            int quiet = 0, longest = 0;
            for (char m : marks) {
                quiet = m ? 0 : quiet + 1;
                longest = std::max(longest, quiet);
            }
            check(longest >= 100, "no still stretch of 100+ unmarked frames");
            int marked = 0;
            for (char m : marks)
                marked += m;
            std::fprintf(stderr, "cpu2_marks_test: gated marked %d of %zu frames\n", marked, marks.size());
        }
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
