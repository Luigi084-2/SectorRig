// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

#include "audio/MidiFile.h"
#include "audio/MidiTarget.h"
#include "audio/Sounds.h"

namespace rt::audio {

// One message of a loop, at its place in the loop (frames from the start of the loop).
struct LoopEvent {
    uint32_t frame = 0;
    uint8_t status = 0;    // note on / off, controller, pitch bend, with its channel
    uint8_t d1 = 0;
    uint8_t d2 = 0;
};

// One layer of the loop: what was played during one recording, with the sound, volume and pan it was played
// with. It can be placed several times along the loop (blocks: copies of the same recording), always on a
// unit of the loop (a bar, or the length of the first recording for a free loop), never overlapping.
struct LoopLayer {
    int channel = 1;              // synthesizer channel of its keys (2 to 9 in MIDI terms); drums stay on 10
    Sound sound;                  // the sound of the keys when the layer was recorded
    int volume = 100;             // its channel's volume (CC 7): the keys' volume while it was recorded (knob 1)
    int pan = 64;                 // its channel's pan (CC 10): knob 2 while it was recorded
    bool muted = false;
    bool hasKeys = false;         // notes played on the keys
    bool hasDrums = false;        // notes played on the pads
    int units = 1;                // the length of one block, in units of the loop
    std::vector<int> clips{0};    // where each block starts, in units, in order
    // Cut: what is heard of each block, in frames from its start (a slip at the start or the end of the
    // recording taken away). trimEnd 0: up to the end of the block. Nothing is deleted: the cut can move back.
    uint32_t trimStart = 0;
    uint32_t trimEnd = 0;
    std::vector<LoopEvent> events;   // one block, in time order (frames from the start of the block)
    // Quantize: the notes as they were played, while the layer is quantized (empty: not quantized). Not kept
    // in a project: a project keeps the notes as they are heard.
    std::vector<LoopEvent> asPlayed;
};

// How a loop gets its length: free (closed by Rec or Play, like a looper pedal) or a number of bars at a
// tempo (a bar of count-in, then the recording, closed by itself at the end of the last bar).
struct LoopGrid {
    bool bars = false;
    int bpm = 100;           // 40..240
    int beatsPerBar = 4;
    int barCount = 2;        // 1, 2, 4 or 8
    double beat = 0;         // seconds of a beat, when the tempo is not a whole number (made on the instruments' loop); 0: from bpm
};

// A loop as it can be kept in a file and given back (Looper::saved / restore).
struct LoopState {
    unsigned rate = 48000;        // the frames below are at this rate
    double unit = 0;              // frames of a unit (see Looper::unitFrames)
    bool hasGrid = false;
    LoopGrid grid;
    std::vector<LoopLayer> layers;
};

// The looper: records what is played (notes, sustain, modulation, pitch bend), then plays it again and
// again, and records new layers over it, each with its own sound. A MIDI looper: the synthesizer plays the
// layers, so they stay exact and keep their sound; recording to an audio file comes later.
//
//   Empty --record--> Armed --first note--> RecordingFirst --record/play--> Playing (loop length fixed)
//   Playing --record--> Playing + overdub (new layer) --record--> Playing (layer kept)
//   Playing <--play/stop--> Stopped; undo removes the layer being recorded, else the last one.
//
// Threads: every method is for the GUI thread, except render() (audio thread). The GUI keeps its own copy
// of the layers and hands a complete copy (snapshot) to the audio thread after each change; the audio
// thread takes it without waiting (try_lock) and never allocates nor frees memory.
class Looper {
public:
    enum class State { Empty, Armed, RecordingFirst, Playing, Stopped };
    static constexpr int kMaxLayers = 8;
    static constexpr int kDrumChannel = 9;          // MIDI channel 10
    static constexpr int kClickChannel = 15;        // MIDI channel 16: the metronome (a drum kit)
    static constexpr double kMinLoopSeconds = 0.3;  // shorter: a press by mistake

    Looper();
    ~Looper();
    Looper(const Looper&) = delete;
    Looper& operator=(const Looper&) = delete;

    // The sound output: its rate, and the delay between rendering a sound and hearing it (the events
    // are placed where they were heard). Set when the output opens; safe while nothing plays.
    void setTiming(unsigned sampleRate, unsigned latencyFrames);
    unsigned sampleRate() const { return m_rate; }

    // --- GUI thread ---
    State state() const { return m_state; }
    bool overdubbing() const { return m_recLayer >= 0; }
    int recordingLayer() const { return m_recLayer; }       // index in layers(), or -1
    const std::vector<LoopLayer>& layers() const { return m_layers; }
    bool full() const { return static_cast<int>(m_layers.size()) >= kMaxLayers; }
    double lengthSeconds() const;                            // the whole loop, every block included
    uint32_t length() const { return m_length; }             // frames
    double recordedSeconds() const;                          // RecordingFirst: time since the first note
    double position() const;                                 // 0..1 in the loop being played

    // Arranging (Playing or Stopped, no layer being recorded): blocks of a layer duplicated, moved or removed,
    // always on a unit of the loop: a bar for a loop in bars, the first recording's length for a free loop.
    // The loop lasts until the end of its last block.
    static constexpr int kMaxUnits = 512;
    bool canArrange() const;
    double unitFrames() const { return m_unit; }             // 0 before the loop's length is known
    int unitCount() const;                                   // the loop's length in units
    uint32_t unitFrame(int unit) const;
    // times copies of a block, each after the previous one, on the first free places. Returns how many.
    int duplicate(int layer, int clip, int times);
    int moveClip(int layer, int clip, int toUnit);           // the block's new index, or -1 (place taken)
    bool removeClip(int layer, int clip);                    // the last block removes the layer
    // The cut of a layer (every block of it): start and end in frames from the block's start; end 0 or past
    // the block: up to its end. At least kMinCutSeconds kept. False when it cannot be done now.
    static constexpr double kMinCutSeconds = 0.05;
    bool setTrim(int layer, uint32_t start, uint32_t end);
    uint32_t blockFrames(int layer) const;                   // the length of one block of the layer
    // The layer as played: every block in place; a note still held at the end of a block that is not
    // followed by another block of the layer is released there.
    std::vector<LoopEvent> arranged(int layer) const;
    // Volume and pan of a layer (the caller sets them on the synthesizer).
    void setMix(int layer, int volume, int pan);
    // The keys' volume and pan (knobs 1 and 2): kept by the layers recorded from now on, and followed by the
    // one being recorded. Returns that layer's channel (the caller sets them on it), or -1.
    int setKeysMix(int volume, int pan);
    // The keys' controllers (sound controls) when a layer starts: written at the start of each new layer, so
    // that every turn of it starts with the sound it was recorded with.
    void setKeysControllers(const std::vector<std::pair<uint8_t, uint8_t>>& cc) { m_keysCC = cc; }

    // Free loops or bars: taken into account for the next loop (the current one keeps its own).
    void setGrid(const LoopGrid& grid);
    const LoopGrid& grid() const { return m_grid; }
    bool hasGrid() const { return m_loopHasGrid; }           // the current loop is made of bars
    const LoopGrid& loopGrid() const { return m_loopGrid; }
    // In step with another loop that plays (the instruments'). FOLLOW: what the next loop is made of, begun with a turn
    // of that one and closed by itself; JOIN: a stopped loop starts with its next turn instead of at once. Set before
    // record(), play() or a pad; both forgotten by it.
    struct Follow { double unit = 0; int units = 1; bool hasGrid = false; LoopGrid grid; };
    void follow(const Follow& f) { m_follow = f; m_hasFollow = f.unit > 0; }
    void join(bool on) { m_join = on; }
    void setMetronome(bool on) { m_metronome.store(on, std::memory_order_relaxed); }
    bool metronome() const { return m_metronome.load(std::memory_order_relaxed); }
    bool countingIn() const { return m_countingIn.load(std::memory_order_relaxed); }
    // To call regularly (a few times a second at least): closes the first recording of a loop in bars at
    // the end of its last bar. True when the state changed.
    bool poll();

    // The Rec button. keysSound: the sound of the keys, kept by the new layer. Returns the channel of a
    // new layer whose sound the caller must set on the synthesizer, or -1.
    // channel: the layer's channel (1..8) when a pad chose it, or -1 for the first free one.
    int record(const Sound& keysSound, int channel = -1);
    void togglePlay();
    void play();
    void stop();
    bool undo();                                             // false: nothing to undo
    // The last layer undone back (as it was, the loop going on); false: nothing to redo. A new recording or a
    // new loop forgets what was undone.
    bool redo();
    bool canRedo() const { return !m_redo.empty(); }
    // The notes of the last layer placed on the grid: a sixteenth of a beat for a loop in bars, a sixteenth of
    // the first recording for a free loop; each note keeps its length. Again: the notes as played. Returns 1
    // quantized, -1 back as played, 0 nothing to quantize.
    int quantizeLast();
    bool remove(int layer);                                  // one layer, whichever
    int layerOnChannel(int channel) const;                   // index in layers(), or -1
    int armedChannel() const { return m_state == State::Armed ? m_armedChannel : -1; }   // chosen by a pad, or -1

    // Pads 9 to 16 of the MiniLab (bank B): one pad per layer, slot 0..7 = channel 1..8 (the layer's colour).
    //   empty slot: records a layer there (starting the loop when there is none);
    //   the slot being recorded: stops recording (closes a free loop);
    //   a slot with a layer: decided on release: short = mute / unmute (or play when stopped), long = remove.
    enum class PadAction { None, Armed, Cancelled, Recording, Closed, Kept, Muted, Unmuted, Started, Removed };
    static constexpr int kHoldToRemoveMs = 1500;
    PadAction padPress(int slot, const Sound& keysSound);
    PadAction padRelease(int slot, int heldMs);
    void clear();
    void setMuted(int layer, bool muted);
    // The loop to keep (a layer being recorded is left out), and a kept loop given back, stopped (frames
    // converted when the sound output's rate changed). restore() returns false for a loop it cannot take
    // (then nothing changes).
    LoopState saved() const;
    // The loop, once round, as a standard MIDI file: one track per layer heard (its sound as the nearest General
    // MIDI one, its volume and pan), the tempo of a loop in bars (120 for a free loop).
    MidiFileData toMidi() const;
    bool restore(const LoopState& state);

    // A message played live: keys on channel 1 (status 0x?0), pads on channel 10 (0x?9). Recorded when a
    // recording is going on; the keys go to the layer's channel. Returns true when the state changed
    // (the first note starts the first recording).
    bool input(uint8_t status, uint8_t d1, uint8_t d2);

    // --- audio thread ---
    void render(MidiTarget& target, float* out, unsigned frames);

    // Before render: the frames until a loop of wantedLength() can begin with the other one, -1 when that one does not play.
    void setLead(int64_t frames) { m_leadIn = frames; }
    double wantedLength() const { return m_wantedLength.load(std::memory_order_relaxed); }
    // After it, for the other loop. AT: the place in the loop of the first frame of the buffer (below 0: before its
    // start, or at the end of the turn before). STARTED: where in the buffer it began from its start, else -1.
    struct Pace { bool playing = false; int64_t at = 0, length = 0; int units = 1; int started = -1; };
    Pace pace() const { return m_pace; }

    // Tests: the clock (nanoseconds) used to place what is played between two buffers.
    using ClockFn = int64_t (*)();
    static void setTestClock(ClockFn clock);   // nullptr: the steady clock again

private:
    struct Snapshot {
        uint32_t length = 0;
        std::vector<LoopLayer> layers;
        std::vector<uint32_t> beats;    // loops in bars: the frame of every beat
        size_t beatsPerBar = 4;
        uint32_t barFrames = 0;         // the count-in
        int units = 1;                  // of the loop
        uint16_t silence = 0;           // channels whose notes stop when this version arrives (blocks moved)
    };

    int64_t audibleFrame() const;      // the frame being heard now, on the audio thread's clock
    uint32_t loopOffset() const;       // where in the loop the user is now (Playing)
    int freeChannel() const;
    void closeFirstLoop();
    int startGridLoop(const Sound& keysSound, int channel);
    int startFollowing(const Sound& keysSound, int channel);
    void startCommand(bool countIn);   // from the start: at once, after a bar, or with the other loop
    double beatFrames() const;
    void finishOverdub();
    void releaseHeld(uint32_t frame);  // note-offs for the notes still held in the layer being recorded
    void publish();
    void relength();                   // the loop's length from its blocks
    bool fits(const LoopLayer& l, int start, int skipClip) const;
    LoopLayer newLayer(const Sound& keysSound, int channel) const;
    void silenceLayer(const LoopLayer& l);
    static void insertSorted(std::vector<LoopEvent>& v, const LoopEvent& e);

    // GUI thread
    struct RedoStep {
        LoopLayer layer;
        LoopState whole;      // the loop it was the last layer of (it was emptied), else empty
        bool playing = false;
    };
    std::vector<RedoStep> m_redo;
    State m_state = State::Empty;
    std::vector<LoopLayer> m_layers;
    uint32_t m_length = 0;             // the whole loop
    double m_unit = 0;                 // frames of a unit: a bar, or the first recording of a free loop
    int m_keysVolume = 100;
    int m_keysPan = 64;
    std::vector<std::pair<uint8_t, uint8_t>> m_keysCC;
    uint16_t m_silence = 0;            // for the next version
    int m_recLayer = -1;
    Sound m_armedSound;
    int m_armedChannel = -1;
    std::array<bool, kMaxLayers> m_padPending{};   // pressed on a layer: decided on release
    bool m_armedSustain = false;
    LoopGrid m_grid;                   // for the next loop
    LoopGrid m_loopGrid;               // of the current loop
    bool m_loopHasGrid = false;
    bool m_autoFinish = false;         // the first recording of a loop in bars ends by itself
    int64_t m_firstStart = 0;          // RecordingFirst: audible frame of the first note
    std::set<std::pair<uint8_t, uint8_t>> m_held;   // (status channel, note) held in the recording
    Follow m_follow;
    bool m_hasFollow = false, m_join = false, m_following = false;   // FOLLOWING: the recording waits for the other loop
    unsigned m_rate = 48000;
    unsigned m_latency = 0;

    // GUI -> audio
    std::mutex m_swap;
    Snapshot* m_pending = nullptr;     // under m_swap
    Snapshot* m_retired = nullptr;     // under m_swap: given back by the audio thread, freed by the GUI
    std::atomic<bool> m_hasPending{false};
    enum Command { None = 0, PlayFromStart = 1, Stop = 2 };
    std::atomic<int> m_command{None};
    std::atomic<bool> m_countInRequest{false};   // with PlayFromStart: a bar of count-in first
    std::atomic<bool> m_leadRequest{false};      // with PlayFromStart: with the next turn of the other loop
    std::atomic<double> m_wantedLength{0};
    std::atomic<bool> m_metronome{true};

    // audio -> GUI
    std::atomic<uint64_t> m_blockFrame{0};    // frames rendered before the current buffer
    std::atomic<int64_t> m_blockNs{0};        // when the current buffer started
    std::atomic<uint64_t> m_zeroFrame{UINT64_MAX};   // frame at which the loop was at its start (Playing)
    std::atomic<uint32_t> m_audioPos{0};
    std::atomic<uint32_t> m_audioLength{0};
    std::atomic<bool> m_countingIn{false};

    // audio thread
    Snapshot* m_current = nullptr;
    Snapshot* m_oldToGive = nullptr;   // replaced, not yet handed to the GUI (m_retired was still taken)
    bool m_playing = false;
    bool m_seek = false;
    bool m_sentAtPos = false;          // the messages at m_pos were already sent
    uint32_t m_pos = 0;
    uint64_t m_frame = 0;
    std::array<size_t, kMaxLayers + 1> m_cursor{};
    size_t m_beatCursor = 0;
    uint32_t m_countLeft = 0;          // frames of count-in still to play
    uint32_t m_countPos = 0;
    size_t m_countBeat = 0;
    int64_t m_leadIn = -1;
    uint32_t m_leadWait = 0;           // frames left to wait for the other loop to play at all
    bool m_fresh = false;              // starts from its start
    Pace m_pace;

    static ClockFn s_clock;
};

} // namespace rt::audio
