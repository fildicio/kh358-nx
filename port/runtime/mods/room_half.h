/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* room_half: Days builds many rooms of two models or more. A mod's room is one piece: its first model carries it all,
 * the others are files with no meshes. A cutscene's shot may hide the first and show another alone (EV_S 24, the
 * station behind Xion: wd_tt#26 without #25), which was then black: the whole room is drawn in its place. The two are
 * known by a frame both were drawn in. After upstream's shown_half (Yokimitsuro/khdays-port 8306434b, Disgustor, MIT).
 * tools/tests/room_half_test.sh. */
#ifndef KHDAYS_ROOM_HALF_H
#define KHDAYS_ROOM_HALF_H

#include <map>
#include <string>

namespace khdays::room {
class Halves {
public:
    // A room model with meshes drawn for the game in frame `now`; `world` its archive, `key` the model's
    void whole(const std::string &world, const std::string &key, unsigned now)
    {
        drawn_[key] = now;
        last_[world] = key;
    }

    // The empty model `key` of `world` drawn in frame `now`: the whole to draw in its place, or null (the whole is on
    // the screen itself, no cutscene runs, or none is known)
    const std::string *half(const std::string &world, const std::string &key, unsigned now, bool cutscene)
    {
        const auto last = last_.find(world);
        if (last != last_.end()) {
            const unsigned ago = now - drawn_[last->second];
            // drawn before it in this frame: known; in the last one: it comes after it, or it is hidden from now on
            if (ago == 0 || (ago == 1 && pairs_.count(key) == 0))
                pairs_[key] = {last->second, ago != 0};
        }
        const auto pair = pairs_.find(key);
        if (!cutscene || pair == pairs_.end())
            return nullptr;
#ifdef ROOM_HALF_SABOTAGE
        return nullptr;
#endif
        return now - drawn_[pair->second.whole] <= (pair->second.after ? 1U : 0U) ? nullptr : &pair->second.whole;
    }

private:
    struct Pair {
        std::string whole;
        bool after; // the whole is drawn after this one: its last frame is the one before
    };
    std::map<std::string, unsigned> drawn_;
    std::map<std::string, std::string> last_;
    std::map<std::string, Pair> pairs_;
};
} // namespace khdays::room
#endif
