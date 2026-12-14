// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "audio/MidiTarget.h"
#include "audio/SfzSynth.h"
#include "audio/Sounds.h"

struct _fluid_hashtable_t;
struct _fluid_synth_t;

namespace rt::audio {

// The synthesizer: FluidSynth playing SoundFont (.sf2) banks, and sfizz playing SFZ instruments (SfzSynth), one
// per channel, mixed. No Qt and no audio device here: render() fills a buffer, AudioOutput sends it to the sound
// card (or a test listens to it).
//
// Every method may be called from any thread: FluidSynth serialises the calls itself (its
// "synth.threadsafe-api" setting, on by default), SfzSynth queues them for the audio thread. render() is meant
// for the audio thread.
//
// A channel given an SFZ instrument (select) sends its new notes to sfizz once the instrument is loaded, and to
// FluidSynth until then; note releases, controllers and pitch bend go to both, so that no note is left on when
// the channel changes over.
class Synth : public MidiTarget {
public:
    // Sample rate of the sound card the synth will feed. Off line (the exporter): SFZ instruments are loaded at
    // once by select() and every sample is read before it is needed.
    explicit Synth(double sampleRate, bool offline = false);
    ~Synth() override;
    Synth(const Synth&) = delete;
    Synth& operator=(const Synth&) = delete;

    bool ok() const { return m_synth != nullptr; }

    // Sound controls, on every sound and every channel (the MiniLab's knobs 3 to 8): General MIDI 2 sound
    // controllers turned into SoundFont modulators. 64 leaves the sound as it is (0 for the wah depth).
    enum Control { Brightness, Resonance, Attack, Release, WahSpeed, WahDepth, ControlCount };
    static int controlCC(Control c);        // 74, 71, 73, 72, 76, 77
    static int controlDefault(Control c);   // 64, or 0 for the wah depth
    double sampleRate() const { return m_rate; }

    // Loads SoundFont banks (several seconds for a large one: not on the GUI thread), replacing those loaded
    // before: the first one is required (General MIDI sounds and drum kits), the others add their sounds
    // (Sound::sfont = their place in the list) and are skipped when they cannot be read. On failure, error
    // says why (English, technical).
    bool load(const std::vector<std::string>& paths, std::string& error);
    bool load(const std::string& path, std::string& error) { return load(std::vector<std::string>{path}, error); }
    bool loaded() const { return !m_sfonts.empty(); }
    int bankCount() const { return static_cast<int>(m_sfonts.size()); }
    const std::vector<Sound>& sounds() const { return m_sounds; }      // melodic, in browsing order
    const std::vector<Sound>& drumKits() const { return m_kits; }     // the SFZ kits first, then the bank's

    void select(int channel, const Sound& s);
    // The SFZ instruments to offer in sounds(), each at the head of its family (insertSfz).
    // The SFZ drum kits (family kDrumKitCategory) are also offered in drumKits(), at its head.
    void setSfzInstruments(const std::vector<Sound>& sfz);
    SfzSynth& sfz() { return *m_sfz; }
    void noteOn(int channel, int key, int velocity);
    void noteOff(int channel, int key);
    void controlChange(int channel, int controller, int value);
    void pitchBend(int channel, int value);         // -8192..8191
    void keyPressure(int channel, int key, int value);
    void channelPressure(int channel, int value);
    void allNotesOff();                             // every channel: notes released, sustain lifted
    void allSoundsOff();                            // every channel: silence at once
    // MidiTarget, for the looper (audio thread): a channel message, and one channel's notes released.
    void send(uint8_t status, uint8_t d1, uint8_t d2) override;
    void channelOff(int channel) override;
    void setGain(float gain);                       // master volume, 0..1, applied smoothly in render()

    // Interleaved stereo float, frames * 2 values, never past full scale (softLimit). Silence until a bank
    // is loaded.
    void render(float* interleaved, unsigned frames) override;
    // Leaves samples up to 0.8 untouched and bends louder ones smoothly towards 1.0 instead of clipping.
    static void softLimit(float* samples, size_t count);

    // The last error FluidSynth reported (English), for messages and logs.
    static std::string lastError();

private:
    _fluid_hashtable_t* m_settings = nullptr;
    _fluid_synth_t* m_synth = nullptr;
    double m_rate;
    std::vector<int> m_sfonts;          // FluidSynth ids, by Sound::sfont
    std::atomic<float> m_gain{0.5f};   // wanted master volume (any thread)
    float m_appliedGain = 0.5f;        // audio thread only: ramps towards m_gain
    std::vector<Sound> m_sounds;
    std::vector<Sound> m_kits;
    std::vector<Sound> m_bankSounds;   // sounds() without the SFZ instruments
    std::vector<Sound> m_bankKits;     // drumKits() without the SFZ kits
    std::vector<Sound> m_sfzList;
    std::unique_ptr<SfzSynth> m_sfz;
};

} // namespace rt::audio
