// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace rt::rig {

// How a guitar or a bass is tuned: a MIDI note for each string, the lowest first.
struct Tuning {
    enum Kind { Shifted, Drop, Dadgad, OpenG, OpenD, OpenE };
    Kind kind = Shifted;     // Shifted: standard, or all strings lower by the same
    int shift = 0;           // semitones (0 or less)
    std::string id;          // in the settings: never changed
    std::vector<int> notes;
};

inline std::vector<int> stringCounts(bool bass) { return bass ? std::vector<int>{4, 5, 6} : std::vector<int>{6, 7, 8}; }

inline std::vector<int> standardNotes(bool bass, int strings) {
    if (bass) {
        std::vector<int> n{28, 33, 38, 43};                          // E1 A1 D2 G2
        if (strings >= 5) n.insert(n.begin(), 23);                   // B0
        if (strings >= 6) n.push_back(48);                           // C3
        return n;
    }
    std::vector<int> n{40, 45, 50, 55, 59, 64};                      // E2 A2 D3 G3 B3 E4
    if (strings >= 7) n.insert(n.begin(), 35);                       // B1
    if (strings >= 8) n.insert(n.begin(), 30);                       // F#1
    return n;
}

// The standard one is always the first.
inline std::vector<Tuning> tunings(bool bass, int strings) {
    const std::vector<int> base = standardNotes(bass, strings);
    std::vector<Tuning> out;
    const int lowest = base.front() > 27 && !(strings > 6 && !bass) ? -5 : -3;   // the longer necks are low enough
    for (int s = 0; s >= -3; --s) {
        Tuning t{Tuning::Shifted, s, s ? "shift" + std::to_string(s) : "standard", base};
        for (int& n : t.notes) n += s;
        out.push_back(t);
    }
    for (int s = 0; s >= lowest; --s) {                              // drop: the lowest string two semitones under the others
        Tuning t{Tuning::Drop, s, "drop" + std::to_string(s), base};
        for (int& n : t.notes) n += s;
        t.notes.front() -= 2;
        out.push_back(t);
    }
    if (!bass && strings == 6) {
        out.push_back({Tuning::Dadgad, 0, "dadgad", {38, 45, 50, 55, 57, 62}});
        out.push_back({Tuning::OpenG, 0, "openg", {38, 43, 50, 55, 59, 62}});
        out.push_back({Tuning::OpenD, 0, "opend", {38, 45, 50, 54, 57, 62}});
        out.push_back({Tuning::OpenE, 0, "opene", {40, 47, 52, 56, 59, 64}});
    }
    return out;
}

// The string nearest to what is played, -1 when it is further than five semitones from all of them.
inline int nearestString(const std::vector<int>& notes, double midi) {
    int best = -1;
    double d = 5;
    for (size_t i = 0; i < notes.size(); ++i) if (std::fabs(midi - notes[i]) < d) { d = std::fabs(midi - notes[i]); best = static_cast<int>(i); }
    return best;
}

} // namespace rt::rig
