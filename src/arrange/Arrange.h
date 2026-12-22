// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "arrange/Wave.h"

namespace rt::arrange {

// What a track holds, for its colour, its name and where recordings go.
enum class Source { Guitar, Bass, Voice, Keys, File };

// The knobs of a channel of the mixing desk, set by the interface, read by the audio thread.
struct Strip {
    enum Knob { Volume, Pan, Low, Mid, High, Comp, Reverb, Delay, KnobCount };
    static constexpr const char* kKeys[KnobCount] = {"volume", "pan", "low", "mid", "high", "comp", "reverb", "delay"};
    static constexpr float kMin[KnobCount] = {-60, -100, -12, -12, -12, 0, 0, 0};
    static constexpr float kMax[KnobCount] = {12, 100, 12, 12, 12, 10, 100, 100};
    std::atomic<float> knob[KnobCount]{};
    std::atomic<bool> mute{false}, solo{false};
    std::atomic<float> peakL{0}, peakR{0};       // since the interface last took them
};
// The master: volume, low and high shelves, glue (compressor), loudness (drive into the limiter).
struct Master {
    enum Knob { Volume, Low, High, Glue, Loudness, DelayTime, KnobCount };
    static constexpr const char* kKeys[KnobCount] = {"volume", "low", "high", "glue", "loudness", "delayTime"};
    static constexpr float kMin[KnobCount] = {-60, -9, -9, 0, 0, 60};
    static constexpr float kMax[KnobCount] = {6, 9, 9, 10, 18, 1200};
    static constexpr float kDefault[KnobCount] = {0, 0, 0, 2, 0, 375};
    std::atomic<float> knob[KnobCount];
    std::atomic<float> peakL{0}, peakR{0}, reduction{0}, loudness{-70};   // limiter (dB), short-term LUFS
    Master() { for (int i = 0; i < KnobCount; ++i) knob[i].store(kDefault[i]); }
};

struct Channel;   // the filters of a track while it plays (Arrange.cpp)

struct Clip {
    int id = 0;
    std::shared_ptr<const Wave> wave;
    int64_t start = 0;          // on the timeline (frames at 48 kHz)
    int64_t from = 0;           // first frame of the wave heard
    int64_t length = 0;
    int64_t fadeIn = 0, fadeOut = 0;
    float gainDb = 0;
    int64_t end() const { return start + length; }
};
struct Track {
    int id = 0;
    std::string name;
    Source source = Source::File;
    std::vector<Clip> clips;    // in order of start; they may overlap (both are heard)
    std::shared_ptr<Strip> strip;
    std::shared_ptr<Channel> live;
};

class Mixdown;

// The tracks, and the transport. Everything but render() is called on one thread (the interface); each change
// gives the audio thread a new list of clips, without any wait.
class Arrange {
public:
    Arrange();
    ~Arrange();

    const std::vector<Track>& tracks() const { return m_tracks; }
    Master& master() { return m_master; }
    const Master& master() const { return m_master; }
    int addTrack(const std::string& name, Source source);
    void removeTrack(int id);
    void renameTrack(int id, const std::string& name);
    void moveTrack(int id, int delta);
    int addClip(int track, std::shared_ptr<const Wave> wave, int64_t start);
    // Where a recording goes: a track of its instrument free at that place, or a new one.
    int trackFor(Source source, const std::string& name, int64_t start, int64_t length);
    void setClip(int track, const Clip& c);              // by its id: moved, cut shorter, faded
    int splitClip(int track, int clip, int64_t at);      // the second part's id, 0: not possible
    void removeClip(int track, int clip);
    int duplicateClip(int track, int clip);
    bool moveClipTo(int fromTrack, int clip, int toTrack);
    void clear();
    int64_t length() const;

    // Undo: tracks and clips (not the knobs). remember() before a change made in one go.
    void remember();
    bool undo();
    bool redo();

    // Transport.
    void play();
    void stop();
    bool playing() const { return m_wanted.load(); }
    void seek(int64_t frame);
    int64_t position() const { return m_shown.load(std::memory_order_relaxed); }
    void setCycle(bool on, int64_t from, int64_t to);
    void setClick(bool on, double bpm, int beatsPerBar);
    bool click() const { return m_clickOn.load(); }
    double bpm() const { return m_bpm.load(); }
    int beats() const { return m_beats.load(); }
    double frame(double beat) const { return beat * kRate * 60 / m_bpm.load(); }

    void render(float* out, unsigned frames);            // audio thread: written, not added
    // The whole mix, as heard, faster than real time. LUFS: aimed at with the loudness knob when not 0.
    std::vector<float> mixdown(double lufs, double& measured, std::atomic<double>* progress, const std::atomic<bool>* cancel) const;
    static double loudness(const std::vector<float>& stereo);   // integrated, ITU-R BS.1770-4

private:
    friend class Mixdown;
    struct Plan;
    std::unique_ptr<Plan> makePlan() const;
    void publish();
    Track* find(int id);
    std::vector<Track> m_tracks;
    Master m_master;
    int m_next = 1;
    std::vector<std::vector<Track>> m_undo, m_redo;
    std::atomic<Plan*> m_pending{nullptr}, m_retired{nullptr};
    Plan* m_plan = nullptr;                              // audio thread, like what follows
    std::unique_ptr<Mixdown> m_live;
    int64_t m_at = 0;
    float m_gate = 0;
    int m_tail = 0;
    std::atomic<bool> m_wanted{false};
    std::atomic<int64_t> m_seek{-1}, m_shown{0}, m_cycleFrom{0}, m_cycleTo{0};
    std::atomic<bool> m_cycle{false}, m_clickOn{false};
    std::atomic<double> m_bpm{100};
    std::atomic<int> m_beats{4};
};

} // namespace rt::arrange
