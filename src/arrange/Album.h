// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "arrange/Arrange.h"

namespace rt::arrange {

// One song of the album: a finished mix, and what was measured of it.
struct Song {
    int id = 0;
    std::string title, artist, isrc;   // UTF-8; no artist: the album's
    std::string project;               // the project it was mixed in, or empty
    std::shared_ptr<const Wave> wave;
    double lufs = -120;                // of the mix itself
    double gap = 2;                    // seconds of silence before it; below 0: over the end of the one before
    double offset = 0;                 // dB, by hand
    int64_t fadeIn = 0, fadeOut = 0;
    std::vector<float> spectrum;       // see spectrum()
    // The master of it: measured with the settings of now, or else (KNOWN) with those of a moment ago.
    bool measured = false, known = false;
    double gain = 0, aim = 0;          // dB, from the chain to the limiter, to reach AIM (LUFS)
    double masterLufs = -120, peak = -120, limited = 0;   // LUFS, dBTP, the most the limiter takes off (dB)
};

// The songs one after the other, one chain of effects for all (precise equalizer, three-band compressor, width, and any
// other), each brought to its loudness, then the limiter. Songs come to the chain at the same loudness, so that it does
// the same to all of them; afterwards the quiet ones may stay a little quieter.
// Played by an Arrange with a single track; written by Mastered, which gives the same sound.
class Album {
public:
    static constexpr double kInto = -18;       // LUFS, what the chain is given
    static constexpr int64_t kSector = 640;    // 1/75 s: where the tracks of a CD can begin

    Album();
    Arrange& desk() { return m_desk; }
    const Arrange& desk() const { return m_desk; }
    int track() const { return m_track; }

    std::string title, artist, year, genre, cover;       // COVER: a picture's path

    const std::vector<Song>& songs() const { return m_songs; }
    const Song* song(int id) const;
    int add(Song s, int index = -1);
    void remove(int id);
    void move(int id, int delta);
    void change(const Song& s);                // by its id
    void clear();

    // The loudness of the loudest song (LUFS), how much of the difference the others keep (0 to 1), the ceiling (dBTP).
    double target() const { return m_target; }
    double keep() const { return m_keep; }
    double ceiling() const { return m_ceiling; }
    void setLevels(double target, double keep, double ceiling);
    double wanted(int index) const;            // the loudness this song should have
    double gain(int index) const;              // measured, or the best guess there is

    int64_t start(int index) const { return m_starts[static_cast<size_t>(index)]; }
    int64_t end(int index) const;
    int64_t length() const { return m_songs.empty() ? 0 : end(static_cast<int>(m_songs.size()) - 1); }
    int at(int64_t frame) const;               // the song there (in the silence before one: that one), -1: none

    void setBare(bool on);                     // before mastering, as loud
    bool bare() const { return m_bare; }

    // Something changed that the measures depend on.
    void changed();
    int state() const { return m_state; }      // another number each time

private:
    void lay();
    void reached();                            // the measures that no longer hold, now that the loudest song may be another
    Arrange m_desk;
    int m_track = 0, m_next = 1, m_state = 0;
    std::vector<Song> m_songs;
    std::vector<int64_t> m_starts;
    double m_target = -14, m_keep = .4, m_ceiling = -1;
    bool m_bare = false;
};

// The album as it was when this was made, with effects of its own: to measure and to write files on any thread.
class Mastered {
public:
    explicit Mastered(const Album& a);
    struct Measure { bool ok = false; double gain = 0, aim = 0, lufs = -120, peak = -120, limited = 0; };
    Measure measure(int index, const std::atomic<bool>* cancel) const;
    void setMeasure(int index, const Measure& m) { m_songs[static_cast<size_t>(index)].gain = m.gain; }
    // Everything in one go: SINK gets each piece with its place. False: cancelled, or the sink said so.
    bool run(const std::function<bool(const float* stereo, int frames, int64_t at)>& sink, std::atomic<double>* progress, const std::atomic<bool>* cancel) const;
    int songs() const { return static_cast<int>(m_songs.size()); }
    int64_t start(int index) const { return m_songs[static_cast<size_t>(index)].start; }
    int64_t end(int index) const { return start(index) + m_songs[static_cast<size_t>(index)].wave->frames; }
    int64_t length() const { return m_length; }

private:
    struct Piece { std::shared_ptr<const Wave> wave; int64_t start = 0, fadeIn = 0, fadeOut = 0; float into = 1; double gain = 0, wanted = -14; };
    using Chain = std::vector<std::shared_ptr<rig::Block>>;
    Chain chain() const;
    static void read(const Piece& p, int64_t from, float* add, int n);
    std::vector<Piece> m_songs;
    Chain m_chain;
    int64_t m_length = 0;
    double m_ceiling = -1;
};

// How much of each part of the spectrum there is, on average: dB, one a third of an octave from 20 Hz, for a sound
// brought to kInto LUFS.
constexpr int kSpectrum = 30;
std::vector<float> spectrum(const Wave& w, double lufs);
double loudnessOf(const Wave& w);

} // namespace rt::arrange
