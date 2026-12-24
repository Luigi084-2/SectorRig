// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "arrange/Wave.h"
#include "rig/Block.h"

namespace rt::arrange {

// What a track holds, for its colour, its name and where recordings go. A group has no clip of its own: it is what
// the tracks sent into it give, together.
enum class Source { Guitar, Bass, Voice, Keys, File, Group };
constexpr int kSourceCount = 6;

// The knobs of a channel of the mixing desk, set by the interface, read by the audio thread.
struct Strip {
    enum Knob { Volume, Pan, Low, Mid, High, Comp, Reverb, Delay, KnobCount };
    static constexpr const char* kKeys[KnobCount] = {"volume", "pan", "low", "mid", "high", "comp", "reverb", "delay"};
    static constexpr float kMin[KnobCount] = {-60, -100, -12, -12, -12, 0, 0, 0};
    static constexpr float kMax[KnobCount] = {12, 100, 12, 12, 12, 10, 100, 100};
    std::atomic<float> knob[KnobCount]{};
    std::atomic<bool> mute{false}, solo{false};
    std::atomic<float> peakL{0}, peakR{0};       // since the interface last took them
    std::atomic<bool> bare{false};               // heard without its effects, whatever each of them says
    std::atomic<uint64_t> held{0};               // one bit a knob: in the hand, its automation waits
    // The last sound after the effects, for the drawing of the equalizer, while it is wanted.
    static constexpr unsigned kScope = 4096;
    std::atomic<bool> watched{false};
    std::atomic<unsigned> scopeAt{0};
    std::atomic<float> scope[kScope]{};
};
// The master: volume, low and high shelves, glue (compressor), loudness (drive into the limiter).
struct Master {
    enum Knob { Volume, Low, High, Glue, Loudness, DelayTime, KnobCount };
    static constexpr const char* kKeys[KnobCount] = {"volume", "low", "high", "glue", "loudness", "delayTime"};
    static constexpr float kMin[KnobCount] = {-60, -9, -9, 0, 0, 60};
    static constexpr float kMax[KnobCount] = {6, 9, 9, 10, 18, 1200};
    static constexpr float kDefault[KnobCount] = {0, 0, 0, 2, 0, 375};
    std::atomic<float> knob[KnobCount];
    std::atomic<float> ceiling{-1};              // dB, true peak: the wave between the samples too
    std::atomic<float> peakL{0}, peakR{0}, reduction{0}, loudness{-70};   // limiter (dB), short-term LUFS
    Master() { for (int i = 0; i < KnobCount; ++i) knob[i].store(kDefault[i]); }
};

struct Channel;   // the filters of a track while it plays (Arrange.cpp)

// An effect of a track: any block of the rigs, and the precise equalizer.
struct FxLive { float wet = 0; std::atomic<uint64_t> held{0}; };   // wet: audio thread
struct Fx {
    int id = 0;
    std::shared_ptr<rig::Block> block;
    std::shared_ptr<FxLive> live;
};

// A knob that moves by itself along the arrangement: straight lines from point to point. FX 0: one of the strip.
struct Point { int64_t at = 0; float value = 0; };
struct Curve {
    int fx = 0, param = 0;
    std::vector<Point> points;                   // in order, at least one
    float value(int64_t at) const;
};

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
    std::vector<Fx> fx;         // in the order of the sound
    std::vector<Curve> curves;
    int into = 0;               // the group it goes through, 0: straight to the master
    const Curve* curve(int fx, int param) const { for (const Curve& c : curves) if (c.fx == fx && c.param == param) return &c; return nullptr; }
};

// Something recorded on the page of an instrument, whether the arrangement uses it or not: nothing recorded is lost
// when another take is preferred. The sound itself is read from its file when it is needed.
struct Take {
    static constexpr int64_t kNowhere = INT64_MIN;
    int id = 0;
    int number = 0;                 // among those of its instrument: "Take 3", unless it has a name
    Source source = Source::File;
    std::string name, file;         // UTF-8
    int64_t at = kNowhere;          // where it was played along the arrangement (may be a little before 0)
    int64_t frames = 0;
    int track = 0;                  // the track it was recorded for; 0, or one that is gone: none
    bool star = false;
    std::shared_ptr<const std::vector<float>> peaks;   // of its drawing (see Wave::peaks), null until it was read
    std::weak_ptr<const Wave> wave;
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

    // Effects of a track.
    int addFx(int track, const std::string& specId, int index = -1);      // its id, 0: unknown
    void removeFx(int track, int fx);                    // its curves too
    void moveFx(int track, int fx, int delta);
    bool loadFx(int track, int fx, const std::string& path, std::string& error);   // the file of an amp capture...
    bool setGroup(int track, int group);                 // 0: none

    // Automation. A curve without points is taken away.
    void setCurve(int track, Curve c);
    // What moves by itself in [FROM, TO) of a track goes BY frames later, over what is there (COPY: it stays where it was
    // too). BEFORE: the curves as they were, so that a clip can be dragged about without a trace. Curves without a point
    // in this part do not change.
    void moveCurves(int track, const std::vector<Curve>& before, int64_t from, int64_t to, int64_t by, bool copy = false);
    bool range(int track, int fx, int param, float& min, float& max) const;
    float knob(int track, int fx, int param) const;      // as it is now
    void setKnob(int track, int fx, int param, float value);
    // Knobs in the hand (two for a point of the equalizer): their automation waits. WRITE, while it plays: what they do
    // is written, until released.
    void hold(int track, int fx, int param, bool write);
    void release();
    void follow();                                       // to be called now and then while something is held
    bool holding(int track, int fx, int param) const;

    // Takes. They are not part of undo.
    const std::vector<Take>& takes() const { return m_takes; }
    const Take* take(int id) const;
    const Take* takeOf(const Clip& c) const;            // the one a clip plays, or null
    int addTake(Take t, std::shared_ptr<const Wave> wave = nullptr);   // its id and its number are given here
    void changeTake(const Take& t);                      // name, star, drawing, track, place
    void removeTake(int id);                             // from the list: clips and the file stay
    std::shared_ptr<const Wave> waveOf(int take, std::string& error);
    // The take heard on the track from FROM to TO (as far as it goes) in place of what was there. SHIFT: how far the
    // music was moved since it was recorded. False: it has nothing there, or cannot be read.
    bool useTake(int track, int take, int64_t from, int64_t to, std::string& error, int64_t shift = 0);
    void carve(int track, int64_t from, int64_t to);     // nothing left there

    // The part chosen on the ruler: repeated, or recorded again.
    void setPart(int64_t from, int64_t to) { m_partFrom = from; m_partTo = to; }
    int64_t partFrom() const { return m_partFrom; }
    int64_t partTo() const { return m_partTo; }
    bool hasPart() const { return m_partTo > m_partFrom; }

    // While something is recorded for a track, what it had there is not heard, and nothing goes round.
    void beginRecording(int track, int64_t from, int64_t to);
    void endRecording();

    // Undo: tracks and clips (not the knobs). remember() before a change made in one go.
    void remember();
    bool undo();
    bool redo();

    // Transport.
    void play();
    void stop();
    bool playing() const { return m_wanted.load(); }
    void seek(int64_t frame);
    // A recording that needs time to get ready: from COUNT frames before FROM, below 0 if it must; the metronome is heard
    // until TO, whether it is on or not.
    void seekBefore(int64_t from, int64_t count, int64_t to);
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
    // One track alone with its effects and its group, all of them (0), without the master: to be mixed elsewhere.
    std::vector<float> stem(int track, std::atomic<double>* progress, const std::atomic<bool>* cancel) const;
    // The mix as the album takes it: with the master's equalizer and glue, not its loudness nor its limiter. It may go
    // over 0 dB.
    std::vector<float> premaster(std::atomic<double>* progress, const std::atomic<bool>* cancel) const;
    enum class Upto { Tracks, Mix, All };                // how much of the master
    static double loudness(const std::vector<float>& stereo);   // integrated, ITU-R BS.1770-4

private:
    friend class Mixdown;
    struct Plan;
    std::unique_ptr<Plan> makePlan() const;
    std::unique_ptr<Plan> ownPlan(int only = 0) const;   // with knobs and effects of its own: to write files
    std::vector<float> run(Plan& plan, const Master& m, Upto upto, std::atomic<double>* progress, double from, double part, const std::atomic<bool>* cancel) const;
    struct Hand { int track = 0, fx = 0, param = 0; bool write = false; int64_t from = 0, last = 0; std::vector<Point> points; float before = 0; };
    std::vector<Hand> m_hands;
    const Track* seen(int id) const { for (const Track& t : m_tracks) if (t.id == id) return &t; return nullptr; }
    void setHeld(const Hand& h, bool on);
    void publish();
    Track* find(int id);
    std::vector<Track> m_tracks;
    std::vector<Take> m_takes;
    int64_t m_partFrom = 0, m_partTo = 0;
    int m_hushTrack = 0;
    int64_t m_hushFrom = 0, m_hushTo = 0;
    std::atomic<bool> m_recording{false};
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
    static constexpr int64_t kNoSeek = INT64_MIN;
    std::atomic<int64_t> m_seek{kNoSeek}, m_shown{0}, m_countTo{INT64_MIN}, m_cycleFrom{0}, m_cycleTo{0};
    std::atomic<bool> m_cycle{false}, m_clickOn{false};
    std::atomic<double> m_bpm{100};
    std::atomic<int> m_beats{4};
};

} // namespace rt::arrange
