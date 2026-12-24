// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "arrange/Arrange.h"

namespace rt::arrange {

// The loop of what is plugged in or sung: one loop for the guitar, the bass and the voice, a layer over another.
//
//   Empty --record--> (Waiting | Counting) --> First --record / play--> Playing (the length is fixed)
//   Playing --record--> Overdub --record--> Playing (the layer is kept)
//   Playing <--play--> Stopped; undo takes away the layer being recorded, else the last one.
//
// What is played comes in later than what it was played with (the delay of the sound card, there and back: "late").
// A layer is written that much earlier, and goes on that much longer after the button: it falls where it was heard.
// Every recording ends in a short crossfade with what follows it: no click where the loop closes.
//
// In step with another loop, the keyboard's (see Pace): a first recording begins with a turn of that one and lasts a
// whole number of its units (bars, or turns of a free loop); both start together; and a turn lasts exactly as long as so
// many units of the other, a frame more or less now and then, so that they never drift apart.
//
// Threads: process() is the audio thread's; the rest is for one other thread (the interface), which hands over
// commands and memory without either waiting. poll() must be called now and then: it takes back what is finished.
class AudioLoop {
public:
    enum class State { Empty, Waiting, Counting, First, Playing, Overdub, Stopped };
    static constexpr int kMaxLayers = 12, kLongest = 120 * kRate, kPeak = 512, kFade = 480;

    struct Grid { bool on = false; double bpm = 100; int beats = 4, bars = 2; bool click = true; };   // off: free length
    struct Sound {                              // of a layer: stereo, as long as the loop
        std::unique_ptr<float[], void (*)(void*)> data{nullptr, std::free};   // zeros that cost nothing until used
        std::unique_ptr<std::atomic<float>[]> peaks;
        std::atomic<float> volume{1};
        std::atomic<bool> mute{false};
        int64_t room = 0;
        explicit Sound(int64_t frames);
    };
    struct Layer { int id = 0; Source source = Source::Guitar; std::string name, file; float scale = 1; int64_t loop = 0; std::shared_ptr<Sound> sound; };

    // The other loop during this buffer. AT: the place in it of the first frame (below 0: before its start, or in the
    // turn before); STARTED: the frame where it began from its start, else -1.
    struct Pace { bool on = false, playing = false; int64_t at = 0, length = 0; int units = 1, started = -1; };
    // What a first recording follows: a unit of the other loop, in frames; UNITS: how many (0: until the button); BEATS: of
    // a unit, 0 when there are none.
    struct Follow { double unit = 0; int units = 0, beats = 0; };

    AudioLoop() = default;
    ~AudioLoop();

    void setGrid(const Grid& g) { m_grid = g; m_click.store(g.on && g.click); }
    const Grid& grid() const { return m_grid; }
    void setOnSound(bool on) { m_onSound = on; }        // free loop: begins with the first note, not with the button

    void record(Source source, const std::string& name, const Follow& follow);
    void record(Source source, const std::string& name) { record(source, name, Follow()); }
    // EXPECT: the other loop is about to start, wait for it.
    void expect() { m_expect = true; }
    void play();                                        // play / stop; closes what is being recorded
    void stop();
    void finish();                                      // a layer being recorded is kept as it is; a first one closed
    bool undo();
    bool redo();
    bool canRedo() const { return !m_undone.empty() && m_layers.size() < kMaxLayers && !m_writing.load(); }
    void clear();
    void setVolume(int layer, float v);
    void setMute(int layer, bool on);
    void setFile(int layer, const std::string& path, float scale);   // where it is kept; the file times SCALE is the sound
    void remove(int layer);
    bool poll();                                        // true: something changed (state, layers)

    State state() const { return m_state.load(std::memory_order_acquire); }
    const std::vector<Layer>& layers() const { return m_layers; }
    int64_t length() const { return m_length.load(); }  // 0: not known yet
    // What the loop is made of: its bars and their beats; 0: a free loop.
    int bars() const { return m_length.load() > 0 ? m_bars : 0; }
    int beats() const { return m_beats; }
    void setBars(int bars, int beats) { m_bars = bars; m_beats = beats; }
    int64_t position() const { return m_shown.load(); } // in the loop; while the first layer is recorded, its length
    int countIn() const { return m_beatsLeft.load(); }  // beats before the recording
    bool busy() const { return m_writing.load(); }      // a layer is still being written

    // TURNS times the layer, as it can go to a track or a file. Not while it is recorded.
    std::vector<float> render(const Layer& l, int turns) const;
    // A loop from a project: stopped.
    void restore(int64_t length, std::vector<Layer> layers, int bars = 0, int beats = 0);

    // WET: what comes in, after the rig, or null; DRY: before it (its level starts a waiting loop). OUT: added to.
    // PACE: the other loop, in this same buffer.
    void process(const float* wet, const float* dry, float* out, unsigned frames, int64_t late, const Pace& pace);
    void process(const float* wet, const float* dry, float* out, unsigned frames, int64_t late) { process(wet, dry, out, frames, late, Pace()); }
    // Audio thread, between two buffers: the frames until another loop of so many frames can begin with this one; -1: not
    // playing.
    int64_t framesTo(double length) const;

private:
    struct Slots { Sound* s[kMaxLayers]{}; int n = 0; Slots* next = nullptr; };
    struct Command { enum Kind { Record, Close, Play, Stop, Finish, Drop, Clear, Load } kind; Sound* sound = nullptr; int64_t length = 0; bool onSound = false; Grid grid; Follow follow; bool expect = false; };
    void send(Command c);
    void flush();
    void publish();
    void run(const Command& c);                         // audio thread, like what follows
    void frame(const float* wet, const float* dry, float* out, int64_t late);
    void close();

    // Interface.
    Grid m_grid;
    bool m_onSound = false, m_expect = false;
    int m_bars = 0, m_beats = 0;
    Follow m_follow;
    std::vector<Layer> m_layers, m_undone;
    int m_next = 1;
    State m_seen = State::Empty;
    bool m_sawBusy = false;
    std::vector<std::pair<uint64_t, std::shared_ptr<Sound>>> m_bin;   // freed once the audio thread has gone past
    std::vector<Command> m_waitingCommands;             // no sound output: nobody takes them yet, none is lost
    static constexpr unsigned kCommands = 64;
    Command m_commands[kCommands];
    std::atomic<uint64_t> m_sent{0}, m_done{0}, m_blocks{0};
    std::atomic<Slots*> m_pending{nullptr}, m_retired{nullptr};
    // Shared.
    std::atomic<State> m_state{State::Empty};
    std::atomic<int64_t> m_length{0}, m_shown{0};
    std::atomic<int> m_beatsLeft{0};
    std::atomic<bool> m_writing{false}, m_click{false};
    // Audio thread.
    Slots* m_slots = nullptr;
    int64_t m_pos = 0, m_len = 0;
    int64_t m_turn = 0;                                 // how long this turn lasts: M_LEN, or a frame more or less
    int64_t m_num = 0, m_den = 1, m_rest = 0;           // of a turn, in step: NUM / DEN frames; 0: alone
    Pace m_pace;
    int m_patience = 0;                                 // frames waited for the other loop
    bool m_leadWait = false, m_stopThen = false;
    void turn();
    void align(int64_t at);
    void keepStep();
    float m_gate = 0;                                   // the loop comes in and goes out without a click
    bool m_playing = false;
    float m_gain[kMaxLayers]{};
    struct Take { Sound* sound = nullptr; int64_t at = 0, begin = 0, end = -1; bool first = false; int64_t lead = 0; } m_take, m_tail;   // TAIL: one that ends while the next has begun
     // AT: of the next frame that comes in
    bool m_waiting = false, m_onSoundNow = false;
    Command m_wanted{};                                 // the first recording, waiting or counting in
    int64_t m_count = 0, m_clock = 0, m_late = 1;
    static constexpr int kBefore = 512;                 // kept from before the first note
    float m_before[2 * kBefore]{};
    int m_beforeAt = 0;
    void write(Take& t, const float* wet);
    void setState(State s) { m_state.store(s, std::memory_order_release); }
};

} // namespace rt::arrange
