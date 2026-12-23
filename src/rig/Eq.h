// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

#include "rig/Block.h"
#include "rig/Dsp.h"

namespace rt::rig {

// The precise equalizer of the mixing desk ("studio.eq"): two cuts of 24 dB per octave, two shelves, three bells
// wherever they are wanted. Its knobs, in order:
struct EqKnobs {
    enum { LowCut, LowFreq, LowGain, Freq1, Gain1, Q1, Freq2, Gain2, Q2, Freq3, Gain3, Q3, HighFreq, HighGain, HighCut, Level, Count };
    static constexpr float kNoLowCut = 20, kNoHighCut = 20000;   // there, a cut does nothing
};
constexpr int kEqFilters = 9;
void eqFilters(const float* knobs, double rate, std::array<Biquad, kEqFilters>& f);   // the states are kept
double eqResponse(const float* knobs, double freq, double rate);                      // in dB, for its drawing

// Another block like this one: its knobs, its file, not its state. Not on the audio thread.
std::shared_ptr<Block> sameBlock(const Block& b, double rate);

void addStudio(std::vector<Spec>& out);

} // namespace rt::rig
