// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sfz {
class Sfizz;
}

namespace rt::audio {

// SFZ instruments, played by sfizz: one instrument per MIDI channel, mixed by Synth with FluidSynth (Synth sends
// a channel's notes here once its SFZ instrument is ready, see active()).
//
// Threads. select() and the MIDI calls may come from any thread; render() from one audio thread. The audio
// thread never waits: a call from another thread is queued (under a lock taken by those threads only) and
// applied at the start of the next render(); a call from the audio thread itself (the looper, between two
// parts of a buffer) is applied at once. Instruments are loaded by a thread of their own and handed to the
// audio thread ready; the one they replace finishes its notes first, then is deleted off the audio thread.
//
// Off line (the exporter): everything happens in the calling thread, select() loads at once and sfizz reads
// every sample before it is needed (its "free wheeling" mode).
//
// sfizz does not apply the channel volume (CC 7) and pan (CC 10) unless the instrument asks for it: they are
// applied here, on the channel's output, as FluidSynth does for General MIDI (volume squared; pan as a balance,
// the centre leaving both sides as they are), with +3 dB to sit level with FluidSynth (SfzSynth.cpp, kLevel),
// and each instrument's own gain (sfzGainDb: the catalogue's, or the one chosen in the SFZ window).
// Other controllers go to sfizz.
class SfzSynth {
public:
    enum class Status { None, Loading, Ready, Failed };

    SfzSynth(double sampleRate, bool offline);
    ~SfzSynth();
    SfzSynth(const SfzSynth&) = delete;
    SfzSynth& operator=(const SfzSynth&) = delete;

    // The instrument of CHANNEL: an .sfz file, or "" for none (the channel goes back to FluidSynth). Loading
    // takes from a moment to several seconds; until then the channel keeps what it played.
    void select(int channel, const std::string& path);
    Status status(int channel) const;
    std::string error(int channel) const;     // why the last instrument of CHANNEL failed (English)
    // The instrument of CHANNEL is ready on the audio thread: its new notes go to it.
    bool active(int channel) const;
    // The instruments playing take their gain again (sfzGainDb, after it changed).
    void updateGains();

    void noteOn(int channel, int key, int velocity);
    void noteOff(int channel, int key);
    void controlChange(int channel, int controller, int value);
    void pitchBend(int channel, int value);   // -8192..8191
    void keyPressure(int channel, int key, int value);
    void channelPressure(int channel, int value);
    void channelOff(int channel);             // notes released, sustain lifted, pitch bend centred
    void allNotesOff();
    void allSoundsOff();                      // silence at once (the instruments being replaced too)

    // Adds the instruments' sound to INTERLEAVED (stereo float, FRAMES frames).
    void render(float* interleaved, unsigned frames);

    static constexpr int kChannels = 16;
    static constexpr int kBlock = 512;        // sfizz's block: longer buffers are rendered in parts

    // Messages lost because the queue was full (should stay 0).
    uint64_t dropped() const { return m_dropped.load(std::memory_order_relaxed); }

private:
    enum class Op : uint8_t { Note, Off, Cc, Bend, KeyPressure, Pressure, ChannelOff, AllNotesOff, AllSoundsOff, Install, Gain };
    struct Event {
        Op op = Op::Note;
        uint8_t channel = 0;
        int a = 0, b = 0;
        sfz::Sfizz* instrument = nullptr;    // Install (owned by the event until applied)
        float gain = 1;                      // Install, Gain: the instrument's own gain (linear)
        const int8_t* map = nullptr;         // Install: its note map (sfzNoteMap), or none
    };
    struct Channel {
        sfz::Sfizz* now = nullptr;           // audio thread: plays the channel's new notes
        sfz::Sfizz* leaving = nullptr;       // audio thread: the one replaced, until its notes are over
        float gainNow = 1, gainLeaving = 1;  // their own gains (linear)
        const int8_t* mapNow = nullptr;      // their note maps (a drum kit not laid out as General MIDI)
        const int8_t* mapLeaving = nullptr;
        std::array<bool, 128> held{};        // audio thread: keys down (for channelOff)
        int volume = 100, pan = 64;          // CC 7 and 10 (applied here)
        std::array<int16_t, 128> cc = filled(-1);   // the other controllers' last values, for a new instrument
        int bend = 0;
        float gainL = 0, gainR = 0;          // applied at the end of the last part (ramps towards the target)
        bool started = false;
    };

    static std::array<int16_t, 128> filled(int16_t v) {
        std::array<int16_t, 128> a{};
        a.fill(v);
        return a;
    }
    bool onAudioThread() const;
    void post(const Event& e);               // queued, or applied at once on the audio thread / off line
    void apply(const Event& e);              // audio thread (or off line)
    void toBoth(Channel& c, const Event& e);
    void retire(sfz::Sfizz* s);              // audio thread: to be deleted elsewhere
    void install(int channel, sfz::Sfizz* s, const std::string& path);
    std::unique_ptr<sfz::Sfizz> make() const;
    void loader();                           // the loading thread
    void emptyTrash();

    const double m_rate;
    const bool m_offline;
    const uint64_t m_id;                     // to recognise the audio thread (see onAudioThread)
    std::array<Channel, kChannels> m_ch;
    std::array<std::atomic<bool>, kChannels> m_active{};
    std::vector<float> m_left, m_right;      // kBlock frames each

    // Queue towards the audio thread: written under m_postLock by any other thread, read by the audio thread.
    static constexpr size_t kQueue = 8192;
    std::vector<Event> m_queue;
    std::atomic<size_t> m_head{0}, m_tail{0};
    std::mutex m_postLock;
    std::atomic<uint64_t> m_dropped{0};

    // Instruments replaced, from the audio thread to the loading thread (which deletes them).
    static constexpr size_t kTrash = 64;
    std::array<std::atomic<sfz::Sfizz*>, kTrash> m_trash{};

    // What each channel should play, and how its loading went (m_lock).
    mutable std::mutex m_lock;
    std::condition_variable m_wake;
    std::array<std::string, kChannels> m_wanted, m_loaded, m_errors;
    std::array<Status, kChannels> m_status{};
    bool m_stop = false;
    std::thread m_thread;
};

} // namespace rt::audio
