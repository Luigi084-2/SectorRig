// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "arrange/AlbumFiles.h"
#include "arrange/Wave.h"

namespace rt::arrange {

// A song of a side of a record: from START to END (frames of the recording).
struct VinylTrack { int64_t start = 0, end = 0; std::string title; };

// Where the songs are: between the silences, which on a record are not silent but as low as its surface noise. The needle
// put down, its way in and out of the groove are left aside. WANTED: how many songs the sleeve says (the best places are
// chosen), 0: as many as are heard. Empty: nothing but noise.
std::vector<VinylTrack> findTracks(const Wave& w, int wanted = 0, const std::atomic<bool>* cancel = nullptr);

// Told what comes in, while it is recorded: true once the needle has been in the last groove for half a minute. Only an
// even, low noise counts, far under a music that lasted: a soft passage moves.
class RunOut {
public:
    RunOut();
    bool push(const float* stereo, int frames);
private:
    struct Filters;
    std::shared_ptr<Filters> m_f;
    std::vector<float> m_levels;
};

// What is taken off. CLICKS: 0 nothing, 1 what is plainly a click, 2, 3 the small crackles too. A click is a very short
// thing the music around it does not explain; the few samples it covers are drawn again from that music, all the others
// stay as they were. RUMBLE: what is under 20 Hz (the motor, a warped record).
struct Cleaning { int clicks = 1; bool rumble = true; bool operator==(const Cleaning&) const = default; };
// The whole recording, piece after piece. REPAIRED: how many clicks. False: cancelled, or SINK said so.
bool cleanSide(const Wave& w, const Cleaning& c, const std::function<bool(const float* stereo, int frames)>& sink, int64_t& repaired, std::atomic<double>* progress = nullptr, const std::atomic<bool>* cancel = nullptr);

// The true peak of a part.
float peakOf(const Wave& w, int64_t from, int64_t to);

// The songs to files, one format after another in OUTPUTS (files and tags: one a piece).
struct VinylPiece { std::shared_ptr<const Wave> wave; int64_t start = 0, end = 0, fadeIn = 0, fadeOut = 0; };
bool writeVinyl(const std::vector<VinylPiece>& pieces, float gain, const std::vector<Output>& outputs, std::atomic<double>* progress, const std::atomic<bool>* cancel, std::string& error);

// A list of songs copied from a page or a text: "A1. So What 9:22" is "So What".
std::vector<std::string> titlesFrom(const std::string& text);

} // namespace rt::arrange
