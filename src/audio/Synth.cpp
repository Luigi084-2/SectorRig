// SPDX-License-Identifier: GPL-3.0-or-later
#include "Synth.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include <fluidsynth.h>

namespace rt::audio {
namespace {

std::mutex g_logMutex;
std::string g_lastError;

void logError(int, const char* message, void*) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_lastError = message ? message : "";
}

void quiet(int, const char*, void*) {}

// FluidSynth writes its messages to the console by default; here errors are kept for the user's
// message and the rest is dropped (a GUI application has no console on Windows).
void installLog() {
    static std::once_flag once;
    std::call_once(once, [] {
        fluid_set_log_function(FLUID_PANIC, logError, nullptr);
        fluid_set_log_function(FLUID_ERR, logError, nullptr);
        fluid_set_log_function(FLUID_WARN, quiet, nullptr);
        fluid_set_log_function(FLUID_INFO, quiet, nullptr);
        fluid_set_log_function(FLUID_DBG, quiet, nullptr);
    });
}


// One modulator for every voice: a controller moving a SoundFont generator by up to `amount`.
void addControl(fluid_synth_t* synth, int cc, bool bipolar, bool negative, int dest, double amount) {
    fluid_mod_t* mod = new_fluid_mod();
    if (!mod) return;
    fluid_mod_set_source1(mod, cc, FLUID_MOD_CC | FLUID_MOD_LINEAR | (bipolar ? FLUID_MOD_BIPOLAR : FLUID_MOD_UNIPOLAR) |
                                       (negative ? FLUID_MOD_NEGATIVE : FLUID_MOD_POSITIVE));
    fluid_mod_set_source2(mod, FLUID_MOD_NONE, FLUID_MOD_GC);
    fluid_mod_set_dest(mod, dest);
    fluid_mod_set_amount(mod, amount);
    fluid_synth_add_default_mod(synth, mod, FLUID_SYNTH_ADD);
    delete_fluid_mod(mod);
}

} // namespace

Synth::Synth(double sampleRate, bool offline)
    : m_rate(sampleRate), m_sfz(std::make_unique<SfzSynth>(sampleRate, offline)) {
    installLog();
    m_settings = new_fluid_settings();
    if (!m_settings) return;
    fluid_settings_setnum(m_settings, "synth.sample-rate", sampleRate);
    fluid_settings_setint(m_settings, "synth.polyphony", 256);
    // FluidSynth renders at unity gain; the master volume is applied in render() (same behaviour whatever the
    // FluidSynth version, and without clicks).
    fluid_settings_setnum(m_settings, "synth.gain", 1.0);
    // Reverb and chorus as the author of GeneralUser GS recommends for FluidSynth
    // (GeneralUser GS v2.0.3, support/FluidSynth).
    fluid_settings_setnum(m_settings, "synth.reverb.damp", 0.3);
    fluid_settings_setnum(m_settings, "synth.reverb.level", 0.7);
    fluid_settings_setnum(m_settings, "synth.reverb.room-size", 0.5);
    fluid_settings_setnum(m_settings, "synth.reverb.width", 0.8);
    fluid_settings_setnum(m_settings, "synth.chorus.depth", 3.6);
    fluid_settings_setnum(m_settings, "synth.chorus.level", 0.55);
    fluid_settings_setint(m_settings, "synth.chorus.nr", 4);
    fluid_settings_setnum(m_settings, "synth.chorus.speed", 0.36);
    m_synth = new_fluid_synth(m_settings);
    if (m_synth) {
        // Brightness: the filter's cutoff, 5 octaves down or up. Resonance: up to 48 dB more or less (the
        // filter keeps it between 0 and 96). Attack: up to 2 s longer, or much shorter. Release: 64 times
        // longer or shorter. Wah: the sound's modulation LFO (8 Hz when it has none) 16 times slower to 16 times
        // faster, moving the cutoff by up to 5 octaves (none at 0: every sound as it is).
        addControl(m_synth, controlCC(Brightness), true, false, GEN_FILTERFC, 6000);
        addControl(m_synth, controlCC(Resonance), true, false, GEN_FILTERQ, 480);
        addControl(m_synth, controlCC(Attack), true, false, GEN_VOLENVATTACK, 13200);
        addControl(m_synth, controlCC(Release), true, false, GEN_VOLENVRELEASE, 7200);
        addControl(m_synth, controlCC(WahSpeed), true, false, GEN_MODLFOFREQ, 4800);
        addControl(m_synth, controlCC(WahDepth), false, false, GEN_MODLFOTOFILTERFC, -6000);
    }
    // The rate FluidSynth really took (it refuses rates out of its range and keeps its default).
    double rate = 0;
    if (fluid_settings_getnum(m_settings, "synth.sample-rate", &rate) == FLUID_OK && rate > 0) m_rate = rate;
}

int Synth::controlCC(Control c) {
    static const int cc[ControlCount] = {74, 71, 73, 72, 76, 77};
    return c >= 0 && c < ControlCount ? cc[c] : 0;
}

int Synth::controlDefault(Control c) { return c == WahDepth ? 0 : 64; }


Synth::~Synth() {
    m_sfz.reset();
    if (m_synth) delete_fluid_synth(m_synth);
    if (m_settings) delete_fluid_settings(m_settings);
}

std::string Synth::lastError() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    return g_lastError;
}

bool Synth::load(const std::vector<std::string>& paths, std::string& error) {
    if (!m_synth) {
        error = "The synthesizer could not be created: " + lastError();
        return false;
    }
    if (paths.empty()) {
        error = "No sound bank";
        return false;
    }
    std::vector<int> ids;
    for (size_t i = 0; i < paths.size(); ++i) {
        const int id = fluid_synth_sfload(m_synth, paths[i].c_str(), 1);
        if (id == FLUID_FAILED) {
            if (i > 0) continue;   // an extra bank: its sounds are missing, the rest plays
            error = lastError();
            if (error.empty()) error = "Cannot read " + paths[i];
            for (int loaded : ids) fluid_synth_sfunload(m_synth, loaded, 1);
            return false;
        }
        ids.push_back(id);
        if (i > 0 && ids.size() != i + 1) {
            // A bank before it was skipped: keep the places of the list (Sound::sfont) right.
            fluid_synth_sfunload(m_synth, id, 1);
            ids.pop_back();
        }
    }
    for (int old : m_sfonts) fluid_synth_sfunload(m_synth, old, 1);
    m_sfonts = ids;
    // The sound controls at rest on every channel (FluidSynth starts its controllers at 0).
    for (int ch = 0; ch < 16; ++ch)
        for (int c = 0; c < ControlCount; ++c)
            fluid_synth_cc(m_synth, ch, controlCC(static_cast<Control>(c)), controlDefault(static_cast<Control>(c)));

    std::vector<Sound> all;
    for (size_t i = 0; i < m_sfonts.size(); ++i) {
        fluid_sfont_t* sf = fluid_synth_get_sfont_by_id(m_synth, m_sfonts[i]);
        if (!sf) continue;
        fluid_sfont_iteration_start(sf);
        while (fluid_preset_t* p = fluid_sfont_iteration_next(sf)) {
            Sound s;
            s.bank = fluid_preset_get_banknum(p);
            s.program = fluid_preset_get_num(p);
            const char* name = fluid_preset_get_name(p);
            s.name = name ? name : "";
            s.sfont = static_cast<int>(i);
            if (i > 0 && s.isDrumKit()) continue;   // the drum kits come from the main bank
            all.push_back(s);
        }
    }
    sortSounds(all, m_bankSounds, m_bankKits);
    setSfzInstruments(m_sfzList);
    if (m_bankSounds.empty() && m_bankKits.empty()) {
        error = "No sound in " + paths.front();
        return false;
    }
    return true;
}

void Synth::setSfzInstruments(const std::vector<Sound>& sfz) {
    m_sfzList = sfz;
    m_sounds = m_bankSounds;
    insertSfz(m_sounds, m_sfzList);
    m_kits.clear();
    for (const Sound& s : m_sfzList)
        if (s.isKit()) m_kits.push_back(s);
    std::stable_sort(m_kits.begin(), m_kits.end(), [](const Sound& a, const Sound& b) { return a.name < b.name; });
    m_kits.insert(m_kits.end(), m_bankKits.begin(), m_bankKits.end());
}

void Synth::select(int channel, const Sound& s) {
    if (s.isSfz()) {
        m_sfz->select(channel, s.sfz);   // FluidSynth keeps its preset until the instrument is ready
        return;
    }
    m_sfz->select(channel, std::string());
    if (!m_synth || s.sfont < 0 || s.sfont >= static_cast<int>(m_sfonts.size())) return;
    fluid_synth_program_select(m_synth, channel, m_sfonts[s.sfont], s.bank, s.program);
}

void Synth::noteOn(int channel, int key, int velocity) {
    if (m_sfz->active(channel)) m_sfz->noteOn(channel, key, velocity);
    else if (m_synth) fluid_synth_noteon(m_synth, channel, key, velocity);
}

void Synth::noteOff(int channel, int key) {
    if (m_synth) fluid_synth_noteoff(m_synth, channel, key);
    m_sfz->noteOff(channel, key);
}

void Synth::controlChange(int channel, int controller, int value) {
    if (m_synth) fluid_synth_cc(m_synth, channel, controller, value);
    m_sfz->controlChange(channel, controller, value);
}

void Synth::pitchBend(int channel, int value) {
    if (m_synth) fluid_synth_pitch_bend(m_synth, channel, std::clamp(value + 8192, 0, 16383));
    m_sfz->pitchBend(channel, value);
}

void Synth::keyPressure(int channel, int key, int value) {
    if (m_synth) fluid_synth_key_pressure(m_synth, channel, key, value);
    m_sfz->keyPressure(channel, key, value);
}

void Synth::channelPressure(int channel, int value) {
    if (m_synth) fluid_synth_channel_pressure(m_synth, channel, value);
    m_sfz->channelPressure(channel, value);
}

void Synth::allNotesOff() {
    m_sfz->allNotesOff();
    if (!m_synth) return;
    for (int ch = 0; ch < 16; ++ch) {
        fluid_synth_cc(m_synth, ch, 64, 0);
        fluid_synth_all_notes_off(m_synth, ch);
    }
}

void Synth::send(uint8_t status, uint8_t d1, uint8_t d2) {
    const int ch = status & 0x0F;
    switch (status & 0xF0) {
    case 0x90:
        if (d2) noteOn(ch, d1, d2);
        else noteOff(ch, d1);
        break;
    case 0x80:
        noteOff(ch, d1);
        break;
    case 0xB0:
        controlChange(ch, d1, d2);
        break;
    case 0xE0:
        pitchBend(ch, ((d2 & 0x7F) << 7 | (d1 & 0x7F)) - 8192);
        break;
    default:
        break;
    }
}

void Synth::channelOff(int channel) {
    if (channel < 0 || channel > 15) return;
    m_sfz->channelOff(channel);
    if (!m_synth) return;
    fluid_synth_cc(m_synth, channel, 64, 0);
    fluid_synth_pitch_bend(m_synth, channel, 8192);
    fluid_synth_all_notes_off(m_synth, channel);
}

void Synth::allSoundsOff() {
    m_sfz->allSoundsOff();
    if (!m_synth) return;
    for (int ch = 0; ch < 16; ++ch) fluid_synth_all_sounds_off(m_synth, ch);
}

void Synth::setGain(float gain) { m_gain.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed); }

void Synth::render(float* out, unsigned frames) {
    if (m_synth && !m_sfonts.empty()) fluid_synth_write_float(m_synth, static_cast<int>(frames), out, 0, 2, out, 1, 2);
    else std::memset(out, 0, sizeof(float) * frames * 2);
    m_sfz->render(out, frames);   // the SFZ instruments, added
    // Master volume, moved linearly over the buffer when it changed (no click).
    const float target = m_gain.load(std::memory_order_relaxed);
    const float start = m_appliedGain;
    const float step = frames ? (target - start) / static_cast<float>(frames) : 0.0f;
    for (unsigned i = 0; i < frames; ++i) {
        const float g = start + step * static_cast<float>(i + 1);
        out[2 * i] *= g;
        out[2 * i + 1] *= g;
    }
    m_appliedGain = target;
    softLimit(out, static_cast<size_t>(frames) * 2);
}

void Synth::softLimit(float* s, size_t count) {
    constexpr float knee = 0.8f, room = 1.0f - knee;
    for (size_t i = 0; i < count; ++i) {
        const float a = std::fabs(s[i]);
        if (a <= knee) continue;
        const float bent = knee + room * std::tanh((a - knee) / room);
        s[i] = s[i] < 0 ? -bent : bent;
    }
}

} // namespace rt::audio
