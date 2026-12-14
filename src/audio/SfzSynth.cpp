// SPDX-License-Identifier: GPL-3.0-or-later
#include "SfzSynth.h"
#include "Sounds.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include <sfizz.hpp>

namespace rt::audio {
namespace {

std::atomic<uint64_t> g_nextId{1};
// The SfzSynth whose render() this thread runs (see onAudioThread).
thread_local uint64_t t_audioOf = 0;

// sfizz's output at the level of FluidSynth's General MIDI sounds: measured on the same channel settings, a
// sample at full scale (0 dBFS) came out 3.2 to 4.6 dB below GeneralUser GS's piano (velocities 127 to 64); with
// +3 dB, the loudest possible sample stays just under that piano at its loudest. Real libraries, whose samples
// are rarely at full scale, are to be measured when chosen (the catalogue).
constexpr float kLevel = 1.4125f;   // +3 dB

// The gains of a channel from its volume (CC 7) and pan (CC 10).
void channelGains(int volume, int pan, float& left, float& right) {
    const float v = static_cast<float>(volume) / 127.0f;
    const float g = v * v * kLevel;
    const float x = std::clamp(static_cast<float>(pan - 64) / 63.0f, -1.0f, 1.0f);
    left = g * (x > 0 ? 1.0f - x : 1.0f);
    right = g * (x < 0 ? 1.0f + x : 1.0f);
}

} // namespace

SfzSynth::SfzSynth(double sampleRate, bool offline)
    : m_rate(sampleRate), m_offline(offline), m_id(g_nextId.fetch_add(1)), m_left(kBlock * 2), m_right(kBlock * 2),
      m_queue(kQueue) {
    for (auto& a : m_active) a.store(false, std::memory_order_relaxed);
    for (auto& t : m_trash) t.store(nullptr, std::memory_order_relaxed);
    m_status.fill(Status::None);
    for (Channel& c : m_ch) channelGains(c.volume, c.pan, c.gainL, c.gainR);
    if (!m_offline) m_thread = std::thread([this] { loader(); });
}

SfzSynth::~SfzSynth() {
    if (m_thread.joinable()) {
        {
            std::lock_guard<std::mutex> lock(m_lock);
            m_stop = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }
    // No audio thread runs any more (the owner's contract): what is left is deleted here.
    for (size_t i = m_head.load(); i != m_tail.load(); i = (i + 1) % kQueue)
        delete m_queue[i].instrument;
    for (Channel& c : m_ch) {
        delete c.now;
        delete c.leaving;
    }
    for (auto& t : m_trash) delete t.exchange(nullptr);
}

bool SfzSynth::onAudioThread() const { return m_offline || t_audioOf == m_id; }

std::unique_ptr<sfz::Sfizz> SfzSynth::make() const {
    auto s = std::make_unique<sfz::Sfizz>();
    s->setSampleRate(static_cast<float>(m_rate));
    s->setSamplesPerBlock(kBlock);
    if (m_offline) s->enableFreeWheeling();
    return s;
}

// --------------------------------------------------------------------------------------------- selection

void SfzSynth::select(int channel, const std::string& path) {
    if (channel < 0 || channel >= kChannels) return;
    if (m_offline) {
        if (m_loaded[channel] == path) return;
        m_loaded[channel] = path;
        m_wanted[channel] = path;
        if (path.empty()) {
            install(channel, nullptr, path);
            m_status[channel] = Status::None;
            return;
        }
        auto s = make();
        if (!s->loadSfzFile(path) || s->getNumRegions() == 0) {
            m_status[channel] = Status::Failed;
            m_errors[channel] = "The SFZ instrument could not be read: " + path;
            return;
        }
        install(channel, s.release(), path);
        m_status[channel] = Status::Ready;
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_lock);
        if (m_wanted[channel] == path) return;
        m_wanted[channel] = path;
        if (!path.empty()) m_status[channel] = Status::Loading;
    }
    m_wake.notify_all();
}

SfzSynth::Status SfzSynth::status(int channel) const {
    if (channel < 0 || channel >= kChannels) return Status::None;
    std::lock_guard<std::mutex> lock(m_lock);
    return m_status[channel];
}

std::string SfzSynth::error(int channel) const {
    if (channel < 0 || channel >= kChannels) return {};
    std::lock_guard<std::mutex> lock(m_lock);
    return m_errors[channel];
}

bool SfzSynth::active(int channel) const {
    return channel >= 0 && channel < kChannels && m_active[channel].load(std::memory_order_acquire);
}

namespace {
float linearGain(const std::string& path) {
    return std::pow(10.0f, std::clamp(sfzGainDb(path), -48.0f, 24.0f) / 20.0f);
}
} // namespace

void SfzSynth::install(int channel, sfz::Sfizz* s, const std::string& path) {
    Event e;
    e.op = Op::Install;
    e.channel = static_cast<uint8_t>(channel);
    e.instrument = s;
    e.gain = linearGain(path);
    e.map = path.empty() ? nullptr : sfzNoteMap(path);
    post(e);
}

void SfzSynth::updateGains() {
    std::array<std::string, kChannels> paths;
    {
        std::lock_guard<std::mutex> lock(m_lock);
        paths = m_loaded;
    }
    for (int c = 0; c < kChannels; ++c) {
        if (paths[static_cast<size_t>(c)].empty()) continue;
        Event e;
        e.op = Op::Gain;
        e.channel = static_cast<uint8_t>(c);
        e.gain = linearGain(paths[static_cast<size_t>(c)]);
        post(e);
    }
}

void SfzSynth::loader() {
    std::unique_lock<std::mutex> lock(m_lock);
    while (!m_stop) {
        int channel = -1;
        for (int c = 0; c < kChannels && channel < 0; ++c)
            if (m_wanted[c] != m_loaded[c]) channel = c;
        if (channel < 0) {
            m_wake.wait_for(lock, std::chrono::milliseconds(100));
            lock.unlock();
            emptyTrash();
            lock.lock();
            continue;
        }
        const std::string path = m_wanted[channel];
        m_loaded[channel] = path;
        lock.unlock();
        std::unique_ptr<sfz::Sfizz> s;
        std::string failure;
        if (!path.empty()) {
            s = make();
            if (!s->loadSfzFile(path) || s->getNumRegions() == 0) {
                failure = "The SFZ instrument could not be read: " + path;
                s.reset();
            }
        }
        lock.lock();
        if (m_wanted[channel] != path) continue;   // chosen again meanwhile: that one is loaded next
        if (!failure.empty()) {
            m_status[channel] = Status::Failed;    // the channel keeps what it played
            m_errors[channel] = failure;
            continue;
        }
        lock.unlock();
        install(channel, s.release(), path);
        lock.lock();
        m_status[channel] = path.empty() ? Status::None : Status::Ready;
        m_errors[channel].clear();
    }
}

void SfzSynth::retire(sfz::Sfizz* s) {
    if (!s) return;
    if (m_offline) {
        delete s;
        return;
    }
    for (auto& slot : m_trash) {
        sfz::Sfizz* expected = nullptr;
        if (slot.compare_exchange_strong(expected, s, std::memory_order_release)) return;
    }
    // 64 instruments replaced within 100 ms (one per choice of a sound): not seen. Deleting it here would stall
    // the sound (memory freed on the audio thread): it is left, counted.
    m_dropped.fetch_add(1, std::memory_order_relaxed);
}

void SfzSynth::emptyTrash() {
    for (auto& slot : m_trash) delete slot.exchange(nullptr, std::memory_order_acquire);
}

// -------------------------------------------------------------------------------------------------- MIDI

void SfzSynth::post(const Event& e) {
    if (onAudioThread()) {
        apply(e);
        return;
    }
    std::lock_guard<std::mutex> lock(m_postLock);
    // Room for an instrument is always kept: its loss would leak it and leave the channel on its old sound.
    for (;;) {
        const size_t tail = m_tail.load(std::memory_order_relaxed);
        const size_t next = (tail + 1) % kQueue;
        const size_t used = (tail + kQueue - m_head.load(std::memory_order_acquire)) % kQueue;
        if (next != m_head.load(std::memory_order_acquire) && (e.op == Op::Install || used < kQueue - 64)) {
            m_queue[tail] = e;
            m_tail.store(next, std::memory_order_release);
            return;
        }
        if (e.op != Op::Install) {
            m_dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));   // the loading thread only
    }
}

void SfzSynth::noteOn(int channel, int key, int velocity) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::Note, static_cast<uint8_t>(channel), key & 0x7F, std::clamp(velocity, 1, 127)});
}

void SfzSynth::noteOff(int channel, int key) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::Off, static_cast<uint8_t>(channel), key & 0x7F, 0});
}

void SfzSynth::controlChange(int channel, int controller, int value) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::Cc, static_cast<uint8_t>(channel), controller & 0x7F, value & 0x7F});
}

void SfzSynth::pitchBend(int channel, int value) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::Bend, static_cast<uint8_t>(channel), std::clamp(value, -8192, 8191), 0});
}

void SfzSynth::keyPressure(int channel, int key, int value) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::KeyPressure, static_cast<uint8_t>(channel), key & 0x7F, value & 0x7F});
}

void SfzSynth::channelPressure(int channel, int value) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::Pressure, static_cast<uint8_t>(channel), value & 0x7F, 0});
}

void SfzSynth::channelOff(int channel) {
    if (channel < 0 || channel >= kChannels) return;
    post({Op::ChannelOff, static_cast<uint8_t>(channel), 0, 0});
}

void SfzSynth::allNotesOff() { post({Op::AllNotesOff, 0, 0, 0}); }
void SfzSynth::allSoundsOff() { post({Op::AllSoundsOff, 0, 0, 0}); }

// A message to both instruments of the channel (the leaving one still has notes to end).
void SfzSynth::toBoth(Channel& c, const Event& e) {
    for (int which = 0; which < 2; ++which) {
        sfz::Sfizz* s = which == 0 ? c.now : c.leaving;
        if (!s) continue;
        // A key through the instrument's note map (a drum kit), the notes it plays being mapped too.
        const int8_t* map = which == 0 ? c.mapNow : c.mapLeaving;
        const int key = (e.op == Op::Off || e.op == Op::KeyPressure) && map ? map[e.a] : e.a;
        switch (e.op) {
        case Op::Off:
            if (key >= 0) s->noteOff(0, key, 0);
            break;
        case Op::Cc: s->cc(0, e.a, e.b); break;
        case Op::Bend: s->pitchWheel(0, e.a); break;
        case Op::KeyPressure:
            if (key >= 0) s->polyAftertouch(0, key, e.b);
            break;
        case Op::Pressure: s->channelAftertouch(0, e.a); break;
        default: break;
        }
    }
}

void SfzSynth::apply(const Event& e) {
    Channel& c = m_ch[e.channel];
    switch (e.op) {
    case Op::Note:
        if (c.now) {
            const int key = c.mapNow ? c.mapNow[e.a] : e.a;
            if (key >= 0) c.now->noteOn(0, key, e.b);
            c.held[static_cast<size_t>(e.a)] = true;
        }
        break;
    case Op::Off:
        c.held[static_cast<size_t>(e.a)] = false;
        toBoth(c, e);
        break;
    case Op::Cc:
        if (e.a == 7) c.volume = e.b;
        else if (e.a == 10) c.pan = e.b;
        else {
            c.cc[static_cast<size_t>(e.a)] = static_cast<int16_t>(e.b);
            toBoth(c, e);
        }
        break;
    case Op::Bend:
        c.bend = e.a;
        toBoth(c, e);
        break;
    case Op::KeyPressure:
    case Op::Pressure:
        toBoth(c, e);
        break;
    case Op::ChannelOff:
    case Op::AllNotesOff: {
        const int first = e.op == Op::ChannelOff ? e.channel : 0;
        const int last = e.op == Op::ChannelOff ? e.channel : kChannels - 1;
        for (int ch = first; ch <= last; ++ch) {
            Channel& k = m_ch[static_cast<size_t>(ch)];
            for (int key = 0; key < 128; ++key)
                if (k.held[static_cast<size_t>(key)]) toBoth(k, {Op::Off, static_cast<uint8_t>(ch), key, 0});
            k.held.fill(false);
            k.cc[64] = 0;
            toBoth(k, {Op::Cc, static_cast<uint8_t>(ch), 64, 0});
            if (e.op == Op::ChannelOff) {
                k.bend = 0;
                toBoth(k, {Op::Bend, static_cast<uint8_t>(ch), 0, 0});
            }
        }
        break;
    }
    case Op::AllSoundsOff:
        for (Channel& k : m_ch) {
            if (k.now) k.now->allSoundOff();
            retire(k.leaving);
            k.leaving = nullptr;
            k.held.fill(false);
        }
        break;
    case Op::Install: {
        // The one leaving before goes now; the one playing finishes its notes; the new one takes the channel's
        // state (controllers, pitch bend) and its new notes.
        retire(c.leaving);
        c.leaving = c.now;
        c.gainLeaving = c.gainNow;
        c.mapLeaving = c.mapNow;
        c.now = e.instrument;
        c.gainNow = e.gain;
        c.mapNow = e.map;
        if (c.now) {
            for (int n = 0; n < 128; ++n)
                if (c.cc[static_cast<size_t>(n)] >= 0) c.now->cc(0, n, c.cc[static_cast<size_t>(n)]);
            if (c.bend) c.now->pitchWheel(0, c.bend);
        }
        m_active[e.channel].store(c.now != nullptr, std::memory_order_release);
        break;
    }
    case Op::Gain:
        c.gainNow = e.gain;   // the instrument leaving keeps its own
        break;
    }
}

// ------------------------------------------------------------------------------------------------- sound

void SfzSynth::render(float* out, unsigned frames) {
    t_audioOf = m_id;
    // What other threads sent since the last buffer.
    for (size_t head = m_head.load(std::memory_order_relaxed); head != m_tail.load(std::memory_order_acquire);) {
        apply(m_queue[head]);
        head = (head + 1) % kQueue;
        m_head.store(head, std::memory_order_release);
    }
    float* l = m_left.data();
    float* r = m_right.data();
    float* l2 = l + kBlock;
    float* r2 = r + kBlock;
    for (size_t ci = 0; ci < m_ch.size(); ++ci) {
        Channel& c = m_ch[ci];
        if (!c.now && !c.leaving) continue;
        float targetL, targetR;
        channelGains(c.volume, c.pan, targetL, targetR);
        if (!c.started) {   // no ramp from silence on the first buffer
            c.gainL = targetL;
            c.gainR = targetR;
            c.started = true;
        }
        const float startL = c.gainL, startR = c.gainR;
        for (unsigned done = 0; done < frames;) {
            const unsigned n = std::min<unsigned>(kBlock, frames - done);
            // Each instrument at its own gain: the one leaving may have another than the one playing.
            if (c.now) {
                float* b[2] = {l, r};
                c.now->renderBlock(b, n);
                for (unsigned i = 0; i < n; ++i) {
                    l[i] *= c.gainNow;
                    r[i] *= c.gainNow;
                }
            } else {
                std::fill(l, l + n, 0.0f);
                std::fill(r, r + n, 0.0f);
            }
            if (c.leaving) {
                float* b[2] = {l2, r2};
                c.leaving->renderBlock(b, n);
                for (unsigned i = 0; i < n; ++i) {
                    l[i] += l2[i] * c.gainLeaving;
                    r[i] += r2[i] * c.gainLeaving;
                }
            }
            for (unsigned i = 0; i < n; ++i) {
                const float t = static_cast<float>(done + i + 1) / static_cast<float>(frames);
                const size_t o = 2 * static_cast<size_t>(done + i);
                out[o] += l[i] * (startL + (targetL - startL) * t);
                out[o + 1] += r[i] * (startR + (targetR - startR) * t);
            }
            done += n;
        }
        c.gainL = targetL;
        c.gainR = targetR;
        if (c.leaving && c.leaving->getNumActiveVoices() == 0) {
            retire(c.leaving);
            c.leaving = nullptr;
        }
    }
}

} // namespace rt::audio
