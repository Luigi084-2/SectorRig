// SPDX-License-Identifier: GPL-3.0-or-later
#include "Looper.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace rt::audio {
namespace {

int64_t steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr uint8_t kSustainMark = 128;   // in the held set: the sustain pedal is down

} // namespace

Looper::ClockFn Looper::s_clock = &steadyNs;

Looper::Looper() = default;

Looper::~Looper() {
    delete m_current;
    delete m_pending;
    delete m_retired;
    delete m_oldToGive;
}

void Looper::setTestClock(ClockFn clock) { s_clock = clock ? clock : &steadyNs; }

void Looper::setTiming(unsigned sampleRate, unsigned latencyFrames) {
    if (sampleRate) m_rate = sampleRate;
    m_latency = latencyFrames;
}

void Looper::setGrid(const LoopGrid& grid) {
    m_grid = grid;
    m_grid.bpm = std::clamp(m_grid.bpm, 40, 240);
    m_grid.beatsPerBar = std::clamp(m_grid.beatsPerBar, 1, 12);
    m_grid.barCount = std::clamp(m_grid.barCount, 1, 16);
    m_grid.beat = 0;
}

double Looper::beatFrames() const { return m_loopGrid.beat > 0 ? m_rate * m_loopGrid.beat : m_rate * 60.0 / m_loopGrid.bpm; }

LoopLayer Looper::newLayer(const Sound& keysSound, int channel) const {
    LoopLayer layer;
    layer.channel = channel > 0 ? channel : freeChannel();
    layer.sound = keysSound;
    layer.volume = m_keysVolume;
    layer.pan = m_keysPan;
    for (const auto& [cc, value] : m_keysCC) {
        LoopEvent e;
        e.status = static_cast<uint8_t>(0xB0 | (layer.channel & 0x0F));
        e.d1 = cc;
        e.d2 = value;
        layer.events.push_back(e);
    }
    return layer;
}

int Looper::startGridLoop(const Sound& keysSound, int channel) {
    m_loopGrid = m_grid;
    m_loopHasGrid = true;
    m_unit = beatFrames() * m_loopGrid.beatsPerBar;   // a bar
    LoopLayer layer = newLayer(keysSound, channel);
    layer.units = m_loopGrid.barCount;
    m_layers.assign(1, layer);
    relength();
    m_recLayer = 0;
    m_held.clear();
    m_autoFinish = true;
    m_state = State::Playing;
    publish();
    startCommand(true);
    return layer.channel;
}

// A first recording as long as the other loop, or as many of its bars as asked: it begins and ends with it.
int Looper::startFollowing(const Sound& keysSound, int channel) {
    m_loopGrid = m_follow.grid;
    m_loopHasGrid = m_follow.hasGrid;
    m_unit = m_follow.unit;
    LoopLayer layer = newLayer(keysSound, channel);
    layer.units = m_follow.units;
    m_layers.assign(1, layer);
    relength();
    m_recLayer = 0;
    m_held.clear();
    m_autoFinish = true;
    m_state = State::Playing;
    publish();
    m_join = true;
    startCommand(false);
    m_following = true;
    return layer.channel;
}

void Looper::startCommand(bool countIn) {
    m_zeroFrame.store(UINT64_MAX, std::memory_order_release);
    m_following = false;
    m_wantedLength.store(m_length, std::memory_order_relaxed);
    m_leadRequest.store(m_join, std::memory_order_release);
    m_countInRequest.store(countIn && !m_join, std::memory_order_release);
    m_join = m_hasFollow = false;
    m_command.store(PlayFromStart, std::memory_order_release);
}

bool Looper::poll() {
    if (!m_autoFinish || m_recLayer < 0) return false;
    const uint64_t zero = m_zeroFrame.load(std::memory_order_acquire);
    if (zero == UINT64_MAX || audibleFrame() < static_cast<int64_t>(zero) + static_cast<int64_t>(m_length)) return false;
    finishOverdub();   // one whole turn recorded: the loop is made
    return true;
}

bool Looper::remove(int layer) {
    if (layer < 0 || layer >= static_cast<int>(m_layers.size())) return false;
    if (layer == m_recLayer) {
        m_recLayer = -1;
        m_held.clear();
        m_autoFinish = false;
    } else if (m_recLayer > layer) {
        --m_recLayer;
    }
    m_layers.erase(m_layers.begin() + layer);
    if (m_layers.empty() && m_recLayer < 0) {
        clear();
        return true;
    }
    relength();
    publish();
    return true;
}

bool Looper::canArrange() const {
    return (m_state == State::Playing || m_state == State::Stopped) && m_recLayer < 0 && m_unit > 0;
}

uint32_t Looper::unitFrame(int unit) const { return static_cast<uint32_t>(std::llround(unit * m_unit)); }

int Looper::unitCount() const {
    if (m_unit <= 0) return 0;
    int n = 0;
    for (const LoopLayer& l : m_layers)
        for (int c : l.clips) n = std::max(n, c + l.units);
    return n;
}

void Looper::relength() {
    if (m_unit > 0) m_length = unitFrame(std::max(1, unitCount()));
}

bool Looper::fits(const LoopLayer& l, int start, int skipClip) const {
    if (start < 0 || start + l.units > kMaxUnits) return false;
    if ((start + l.units) * m_unit > 2147483647.0) return false;   // frames stay well within 32 bits
    for (size_t j = 0; j < l.clips.size(); ++j) {
        if (static_cast<int>(j) == skipClip) continue;
        const int c = l.clips[j];
        if (start < c + l.units && c < start + l.units) return false;
    }
    return true;
}

void Looper::silenceLayer(const LoopLayer& l) {
    m_silence = static_cast<uint16_t>(m_silence | (1u << l.channel));
    if (l.hasDrums) m_silence = static_cast<uint16_t>(m_silence | (1u << kDrumChannel));
}

int Looper::duplicate(int layer, int clip, int times) {
    if (!canArrange() || layer < 0 || layer >= static_cast<int>(m_layers.size()) || times < 1) return 0;
    LoopLayer& l = m_layers[layer];
    if (clip < 0 || clip >= static_cast<int>(l.clips.size())) return 0;
    int from = l.clips[clip] + l.units;   // right after it, or the first free place after that
    int made = 0;
    for (; made < times; ++made) {
        int at = from;
        while (at + l.units <= kMaxUnits && !fits(l, at, -1)) ++at;
        if (!fits(l, at, -1)) break;
        l.clips.insert(std::upper_bound(l.clips.begin(), l.clips.end(), at), at);
        from = at + l.units;
    }
    if (made) {
        relength();
        publish();
    }
    return made;
}

int Looper::moveClip(int layer, int clip, int toUnit) {
    if (!canArrange() || layer < 0 || layer >= static_cast<int>(m_layers.size())) return -1;
    LoopLayer& l = m_layers[layer];
    if (clip < 0 || clip >= static_cast<int>(l.clips.size())) return -1;
    if (l.clips[clip] == toUnit) return clip;
    if (!fits(l, toUnit, clip)) return -1;
    l.clips.erase(l.clips.begin() + clip);
    const auto at = l.clips.insert(std::upper_bound(l.clips.begin(), l.clips.end(), toUnit), toUnit);
    silenceLayer(l);
    relength();
    publish();
    return static_cast<int>(at - l.clips.begin());
}

bool Looper::removeClip(int layer, int clip) {
    if (!canArrange() || layer < 0 || layer >= static_cast<int>(m_layers.size())) return false;
    LoopLayer& l = m_layers[layer];
    if (clip < 0 || clip >= static_cast<int>(l.clips.size())) return false;
    if (l.clips.size() == 1) return remove(layer);
    l.clips.erase(l.clips.begin() + clip);
    silenceLayer(l);
    relength();
    publish();
    return true;
}

uint32_t Looper::blockFrames(int layer) const {
    if (layer < 0 || layer >= static_cast<int>(m_layers.size())) return 0;
    return m_unit > 0 ? unitFrame(m_layers[layer].units) : m_length;
}

bool Looper::setTrim(int layer, uint32_t start, uint32_t end) {
    if (!canArrange() || layer < 0 || layer >= static_cast<int>(m_layers.size())) return false;
    const uint32_t len = blockFrames(layer);
    if (end == 0 || end >= len) end = 0;   // up to the end
    const uint32_t realEnd = end ? end : len;
    if (start >= realEnd || realEnd - start < static_cast<uint32_t>(kMinCutSeconds * m_rate)) return false;
    LoopLayer& l = m_layers[layer];
    if (l.trimStart == start && l.trimEnd == end) return true;
    l.trimStart = start;
    l.trimEnd = end;
    silenceLayer(l);
    publish();
    return true;
}

std::vector<LoopEvent> Looper::arranged(int index) const {
    if (index < 0 || index >= static_cast<int>(m_layers.size())) return {};
    const LoopLayer& l = m_layers[index];
    const int total = unitCount();
    const bool cut = l.trimStart > 0 || l.trimEnd > 0;
    // One block over the whole loop (or a loop whose length is not known yet), not cut: as recorded.
    if (!cut && (m_unit <= 0 || (l.clips.size() == 1 && l.clips[0] == 0 && l.units >= total))) return l.events;
    const auto has = [&l](int u) { return std::binary_search(l.clips.begin(), l.clips.end(), u); };
    std::vector<LoopEvent> out;
    out.reserve(l.events.size() * l.clips.size() + 16);
    const std::vector<int> clips = m_unit > 0 ? l.clips : std::vector<int>{0};
    for (int c : clips) {
        const uint32_t base = m_unit > 0 ? unitFrame(c) : 0;
        const uint32_t blockEnd = std::max(base + 1, m_unit > 0 ? unitFrame(c + l.units) : m_length);
        // The part heard: from the cut's start to its end.
        const uint32_t from = base + l.trimStart;
        const uint32_t end = l.trimEnd ? std::min(blockEnd, base + l.trimEnd) : blockEnd;
        if (from >= end) continue;
        std::set<std::pair<uint8_t, uint8_t>> held;   // (channel, note), or (channel, sustain mark)
        std::set<uint8_t> bent;
        for (const LoopEvent& e : l.events) {
            LoopEvent x = e;
            x.frame = std::min(base + e.frame, blockEnd - 1);
            const uint8_t type = e.status & 0xF0, ch = e.status & 0x0F;
            if (x.frame >= end) break;   // cut away at the end
            if (x.frame < from) {
                // Cut away at the start: the notes go, the controllers and the pitch bend still set the sound.
                if (type != 0xB0 && type != 0xE0) continue;
                x.frame = from;
            }
            out.push_back(x);
            if (type == 0x90 && e.d2 > 0) held.insert({ch, e.d1});
            else if (type == 0x80 || type == 0x90) held.erase({ch, e.d1});
            else if (type == 0xB0 && e.d1 == 64) {
                if (e.d2 >= 64) held.insert({ch, kSustainMark});
                else held.erase({ch, kSustainMark});
            } else if (type == 0xE0) {
                if (e.d1 == 0 && e.d2 == 64) bent.erase(ch);
                else bent.insert(ch);
            }
        }
        // Followed by a block of the same layer (also over the end of the loop), nothing cut: it releases what
        // is held.
        const int next = c + l.units;
        if (!cut && m_unit > 0 && (has(next) || (next >= total && has(0)))) continue;
        for (const auto& [ch, note] : held) {
            LoopEvent off;
            off.frame = end - 1;
            if (note == kSustainMark) {
                off.status = static_cast<uint8_t>(0xB0 | ch);
                off.d1 = 64;
            } else {
                off.status = static_cast<uint8_t>(0x80 | ch);
                off.d1 = note;
            }
            out.push_back(off);
        }
        for (uint8_t ch : bent) {
            LoopEvent centre;
            centre.frame = end - 1;
            centre.status = static_cast<uint8_t>(0xE0 | ch);
            centre.d2 = 64;
            out.push_back(centre);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const LoopEvent& a, const LoopEvent& b) { return a.frame < b.frame; });
    return out;
}

void Looper::setMix(int layer, int volume, int pan) {
    if (layer < 0 || layer >= static_cast<int>(m_layers.size())) return;
    m_layers[layer].volume = std::clamp(volume, 0, 127);
    m_layers[layer].pan = std::clamp(pan, 0, 127);
}

int Looper::setKeysMix(int volume, int pan) {
    m_keysVolume = std::clamp(volume, 0, 127);
    m_keysPan = std::clamp(pan, 0, 127);
    if (m_recLayer < 0 || m_recLayer >= static_cast<int>(m_layers.size())) return -1;
    m_layers[m_recLayer].volume = m_keysVolume;
    m_layers[m_recLayer].pan = m_keysPan;
    return m_layers[m_recLayer].channel;
}

Looper::PadAction Looper::padPress(int slot, const Sound& keysSound) {
    if (slot < 0 || slot >= kMaxLayers) return PadAction::None;
    const int channel = slot + 1;
    const int idx = layerOnChannel(channel);
    switch (m_state) {
    case State::Empty:
        record(keysSound, channel);
        return m_state == State::Armed ? PadAction::Armed : PadAction::Recording;
    case State::Armed:
        record(keysSound, channel);   // a second press: not now
        return PadAction::Cancelled;
    case State::RecordingFirst:
        closeFirstLoop();
        return m_state == State::Playing ? PadAction::Closed : PadAction::None;
    case State::Playing:
    case State::Stopped:
        break;
    }
    if (idx >= 0 && idx == m_recLayer) {
        finishOverdub();
        return layerOnChannel(channel) >= 0 ? PadAction::Kept : PadAction::Cancelled;
    }
    if (idx >= 0) {
        m_padPending[slot] = true;   // mute, play or remove: on release
        return PadAction::None;
    }
    if (m_recLayer >= 0) finishOverdub();   // one layer recorded at a time
    record(keysSound, channel);
    return layerOnChannel(channel) >= 0 ? PadAction::Recording : PadAction::None;
}

Looper::PadAction Looper::padRelease(int slot, int heldMs) {
    if (slot < 0 || slot >= kMaxLayers || !m_padPending[slot]) return PadAction::None;
    m_padPending[slot] = false;
    const int idx = layerOnChannel(slot + 1);
    if (idx < 0 || idx == m_recLayer) return PadAction::None;
    if (heldMs >= kHoldToRemoveMs) {
        remove(idx);
        return PadAction::Removed;
    }
    if (m_state == State::Stopped) {
        setMuted(idx, false);
        play();
        return PadAction::Started;
    }
    const bool mute = !m_layers[idx].muted;
    setMuted(idx, mute);
    return mute ? PadAction::Muted : PadAction::Unmuted;
}

double Looper::lengthSeconds() const { return m_rate ? static_cast<double>(m_length) / m_rate : 0.0; }

double Looper::recordedSeconds() const {
    if (m_state != State::RecordingFirst || !m_rate) return 0.0;
    return std::max<int64_t>(0, audibleFrame() - m_firstStart) / static_cast<double>(m_rate);
}

double Looper::position() const {
    const uint32_t len = m_audioLength.load(std::memory_order_relaxed);
    if (!len || m_state != State::Playing) return 0.0;
    return static_cast<double>(m_audioPos.load(std::memory_order_relaxed) % len) / len;
}

int64_t Looper::audibleFrame() const {
    const int64_t blockNs = m_blockNs.load(std::memory_order_acquire);
    const auto blockFrame = static_cast<int64_t>(m_blockFrame.load(std::memory_order_acquire));
    int64_t elapsed = blockNs ? s_clock() - blockNs : 0;
    // A stalled or stopped output must not make the clock run away: at most a quarter of a second.
    elapsed = std::clamp<int64_t>(elapsed, 0, 250000000);
    return blockFrame + elapsed * static_cast<int64_t>(m_rate) / 1000000000 - static_cast<int64_t>(m_latency);
}

uint32_t Looper::loopOffset() const {
    const uint64_t zero = m_zeroFrame.load(std::memory_order_acquire);
    if (!m_length || zero == UINT64_MAX) return 0;   // the loop starts this very moment
    const int64_t d = audibleFrame() - static_cast<int64_t>(zero);
    const int64_t len = m_length;
    return static_cast<uint32_t>(((d % len) + len) % len);
}

int Looper::freeChannel() const {
    for (int ch = 1; ch <= kMaxLayers; ++ch) {
        bool used = false;
        for (const LoopLayer& l : m_layers) used = used || l.channel == ch;
        if (!used) return ch;
    }
    return -1;
}

void Looper::insertSorted(std::vector<LoopEvent>& v, const LoopEvent& e) {
    const auto at = std::upper_bound(v.begin(), v.end(), e.frame, [](uint32_t f, const LoopEvent& x) { return f < x.frame; });
    v.insert(at, e);
}

void Looper::publish() {
    auto* s = new Snapshot;
    s->length = m_length;
    s->layers = m_layers;
    for (size_t i = 0; i < s->layers.size(); ++i) s->layers[i].events = arranged(static_cast<int>(i));
    s->silence = m_silence;
    s->units = std::max(1, unitCount());
    m_silence = 0;
    if (m_loopHasGrid && m_length) {
        const double bf = beatFrames();
        const size_t n = static_cast<size_t>(m_loopGrid.beatsPerBar) * static_cast<size_t>(std::max(1, unitCount()));
        s->beats.reserve(n);
        for (size_t k = 0; k < n; ++k) s->beats.push_back(static_cast<uint32_t>(std::llround(k * bf)));
        s->beatsPerBar = static_cast<size_t>(m_loopGrid.beatsPerBar);
        s->barFrames = static_cast<uint32_t>(std::llround(bf * m_loopGrid.beatsPerBar));
    }
    std::lock_guard<std::mutex> lock(m_swap);
    delete m_pending;      // never seen by the audio thread
    m_pending = s;
    delete m_retired;      // given back by the audio thread: no longer used
    m_retired = nullptr;
    m_hasPending.store(true, std::memory_order_release);
}

int Looper::layerOnChannel(int channel) const {
    for (size_t i = 0; i < m_layers.size(); ++i)
        if (m_layers[i].channel == channel) return static_cast<int>(i);
    return -1;
}

int Looper::record(const Sound& keysSound, int channel) {
    if (channel > 0 && (channel > kMaxLayers || layerOnChannel(channel) >= 0)) channel = -1;   // taken: any free one
    switch (m_state) {
    case State::Empty:
        if (m_hasFollow) return startFollowing(keysSound, channel);
        if (m_grid.bars) return startGridLoop(keysSound, channel);
        m_armedSound = keysSound;
        m_armedChannel = channel;
        m_armedSustain = false;
        m_state = State::Armed;
        return -1;
    case State::Armed:
        m_state = State::Empty;
        return -1;
    case State::RecordingFirst:
        closeFirstLoop();
        return -1;
    case State::Playing:
        if (overdubbing()) {
            finishOverdub();
            return -1;
        }
        break;
    case State::Stopped:
        if (full()) return -1;
        if (m_length) {
            m_state = State::Playing;
            const bool waits = m_join;
            startCommand(m_loopHasGrid);   // a bar to get ready
            m_following = waits;
        }
        break;
    }
    if (full()) return -1;
    m_redo.clear();   // a new recording: what was undone is forgotten
    LoopLayer layer = newLayer(keysSound, channel);
    layer.units = std::max(1, unitCount());   // over the whole loop
    m_layers.push_back(layer);
    m_recLayer = static_cast<int>(m_layers.size()) - 1;
    m_held.clear();
    publish();
    return layer.channel;
}

void Looper::closeFirstLoop() {
    if (m_state != State::RecordingFirst || m_recLayer < 0) return;
    const int64_t end = audibleFrame() - m_firstStart;
    if (end < static_cast<int64_t>(kMinLoopSeconds * m_rate)) return;   // too short: a press by mistake
    m_length = static_cast<uint32_t>(end);
    m_unit = m_length;   // a free loop is arranged in lengths of its first recording
    LoopLayer& layer = m_layers[m_recLayer];
    layer.units = 1;
    layer.events.erase(std::remove_if(layer.events.begin(), layer.events.end(),
                                      [this](const LoopEvent& e) { return e.frame >= m_length; }),
                       layer.events.end());
    releaseHeld(m_length - 1);
    m_recLayer = -1;
    m_state = State::Playing;
    publish();
    m_join = false;
    startCommand(false);
}

void Looper::releaseHeld(uint32_t frame) {
    if (m_recLayer < 0) return;
    LoopLayer& layer = m_layers[m_recLayer];
    for (const auto& [channel, note] : m_held) {
        LoopEvent e;
        e.frame = frame;
        if (note == kSustainMark) {
            e.status = static_cast<uint8_t>(0xB0 | channel);
            e.d1 = 64;
            e.d2 = 0;
        } else {
            e.status = static_cast<uint8_t>(0x80 | channel);
            e.d1 = note;
            e.d2 = 0;
        }
        insertSorted(layer.events, e);
    }
    m_held.clear();
}

void Looper::finishOverdub() {
    const bool followed = std::exchange(m_following, false);
    m_autoFinish = false;
    if (m_recLayer < 0) return;
    releaseHeld(loopOffset());
    const LoopLayer& rec = m_layers[m_recLayer];
    if (!rec.hasKeys && !rec.hasDrums) m_layers.erase(m_layers.begin() + m_recLayer);   // no note played
    m_recLayer = -1;
    if (followed && m_layers.empty()) return clear();   // nothing: the other loop goes on alone
    relength();
    publish();
}

void Looper::play() {
    if (m_state == State::RecordingFirst) {
        closeFirstLoop();
        return;
    }
    if (m_state != State::Stopped || !m_length) return;
    m_state = State::Playing;
    startCommand(false);
}

void Looper::stop() {
    switch (m_state) {
    case State::Armed:
        m_state = State::Empty;
        return;
    case State::RecordingFirst:
        closeFirstLoop();
        if (m_state != State::Playing) return;   // too short to make a loop: still recording
        break;
    case State::Playing:
        break;
    default:
        return;
    }
    finishOverdub();
    m_state = State::Stopped;
    m_command.store(Stop, std::memory_order_release);
}

void Looper::togglePlay() {
    switch (m_state) {
    case State::Playing: stop(); break;
    case State::Stopped: play(); break;
    case State::RecordingFirst: closeFirstLoop(); break;
    default: break;
    }
}

bool Looper::undo() {
    switch (m_state) {
    case State::Empty:
        return false;
    case State::Armed:
    case State::RecordingFirst:
        clear();
        return true;
    default:
        break;
    }
    if (m_recLayer >= 0) {
        m_layers.erase(m_layers.begin() + m_recLayer);
        m_recLayer = -1;
        m_held.clear();
        m_autoFinish = false;
    } else if (!m_layers.empty()) {
        // A finished layer: kept to be redone (the last 16).
        RedoStep step;
        step.layer = m_layers.back();
        step.playing = m_state == State::Playing;
        if (m_layers.size() == 1) step.whole = saved();
        m_layers.pop_back();
        silenceLayer(step.layer);
        std::vector<RedoStep> redo = std::move(m_redo);
        if (redo.size() >= 16) redo.erase(redo.begin());
        redo.push_back(std::move(step));
        if (m_layers.empty()) clear();
        else {
            relength();
            publish();
        }
        m_redo = std::move(redo);
        return true;
    }
    if (m_layers.empty()) {
        clear();
        return true;
    }
    relength();
    publish();
    return true;
}

bool Looper::redo() {
    if (m_redo.empty() || m_recLayer >= 0 || m_state == State::Armed || m_state == State::RecordingFirst) return false;
    std::vector<RedoStep> redo = std::move(m_redo);
    RedoStep step = std::move(redo.back());
    redo.pop_back();
    if (m_layers.empty()) {
        // The loop was emptied: it comes back whole, playing again if it was.
        if (step.whole.layers.empty() || !restore(step.whole)) {
            m_redo = std::move(redo);
            return false;
        }
        if (step.playing) play();
    } else {
        for (const LoopLayer& l : m_layers)
            if (l.channel == step.layer.channel || full()) {   // its channel taken meanwhile: no going back
                m_redo.clear();
                return false;
            }
        m_layers.push_back(std::move(step.layer));
        relength();
        publish();
    }
    m_redo = std::move(redo);
    return true;
}

int Looper::quantizeLast() {
    if (m_layers.empty() || m_recLayer >= 0 || m_unit <= 0) return 0;
    LoopLayer& l = m_layers.back();
    if (!l.asPlayed.empty()) {   // quantized: back as played
        l.events = std::move(l.asPlayed);
        l.asPlayed.clear();
        publish();
        return -1;
    }
    const double step = m_loopHasGrid ? beatFrames() / 4.0 : m_unit / 16.0;
    const uint32_t end = std::max<uint32_t>(2, unitFrame(l.units));
    if (step < 1.0) return 0;
    std::vector<LoopEvent> ev = l.events;
    bool moved = false;
    for (size_t i = 0; i < ev.size(); ++i) {
        const LoopEvent e = ev[i];
        if ((e.status & 0xF0) != 0x90 || e.d2 == 0) continue;
        const double q = std::round(e.frame / step) * step;
        const uint32_t to = static_cast<uint32_t>(std::clamp(q, 0.0, static_cast<double>(end - 2)));
        if (to == e.frame) continue;
        const int64_t delta = static_cast<int64_t>(to) - static_cast<int64_t>(e.frame);
        ev[i].frame = to;
        moved = true;
        // Its note-off moves with it: the note keeps its length (within the block).
        for (size_t j = i + 1; j < l.events.size(); ++j) {
            const LoopEvent& o = l.events[j];
            const bool off = (o.status & 0x0F) == (e.status & 0x0F) && o.d1 == e.d1 &&
                             ((o.status & 0xF0) == 0x80 || ((o.status & 0xF0) == 0x90 && o.d2 == 0));
            if (!off) continue;
            const int64_t f = std::clamp<int64_t>(static_cast<int64_t>(o.frame) + delta, to + 1, end - 1);
            ev[j].frame = static_cast<uint32_t>(f);
            break;
        }
    }
    if (!moved) return 0;
    std::stable_sort(ev.begin(), ev.end(), [](const LoopEvent& a, const LoopEvent& b) { return a.frame < b.frame; });
    l.asPlayed = std::move(l.events);
    l.events = std::move(ev);
    publish();
    return 1;
}

void Looper::clear() {
    m_redo.clear();
    m_padPending.fill(false);
    m_layers.clear();
    m_length = 0;
    m_unit = 0;
    m_loopHasGrid = false;
    m_autoFinish = false;
    m_recLayer = -1;
    m_held.clear();
    m_state = State::Empty;
    m_command.store(Stop, std::memory_order_release);
    publish();
}

namespace {

// The 80s synths in General MIDI, for other software reading the MIDI file.
int gmProgramFor(const Sound& s) {
    // An SFZ instrument: the first General MIDI sound of its family (the 80s synths: Saw Lead).
    if (s.isSfz()) return s.category() < Sound::kSynth80Category ? s.category() * 8 : 81;
    if (s.sfont != Sound::kSynth80Bank) return s.program;
    static const struct {
        const char* name;
        int program;
    } map[] = {{"Brass Synth", 62}, {"Poly Synth", 90}, {"Juno Pad", 89},    {"String Machine", 50}, {"Sweep Pad", 95},
               {"Vox Pad", 91},     {"Warm Pad", 89},   {"Saw Lead", 81},    {"Square Lead", 80},    {"Pulse Lead", 80},
               {"Soft Lead", 80},   {"Synth Pluck", 84}, {"Analog Bass", 38}, {"Acid Bass", 38},      {"Square Bass", 39},
               {"Fat Bass", 39},    {"FM E.Piano", 5},  {"FM Bass", 39},     {"FM Bells", 14},       {"FM Mallet", 12}};
    for (const auto& m : map)
        if (s.name == m.name) return m.program;
    return 81;
}

} // namespace

MidiFileData Looper::toMidi() const {
    MidiFileData d;
    d.ppq = 480;
    double beat;   // frames per quarter note
    if (m_loopHasGrid) {
        d.bpm = m_loopGrid.bpm;
        d.beatsPerBar = m_loopGrid.beatsPerBar;
        beat = beatFrames();
    } else {
        d.bpm = 120;
        beat = m_rate * 0.5;
    }
    const auto tick = [&](uint32_t frame) { return static_cast<uint64_t>(std::llround(frame / beat * d.ppq)); };
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i) {
        const LoopLayer& l = m_layers[i];
        if (l.muted || i == m_recLayer) continue;
        MidiTrack t;
        t.name = l.sound.name;
        // A drum kit on the keys goes to the drum channel, where every program plays drums.
        const uint8_t ch = l.sound.isKit() ? static_cast<uint8_t>(kDrumChannel) : static_cast<uint8_t>(l.channel & 0x0F);
        const auto add = [&t](uint64_t at, uint8_t status, uint8_t d1, uint8_t d2) { t.messages.push_back({at, status, d1, d2}); };
        if (l.hasKeys) {
            if (!l.sound.isKit()) add(0, static_cast<uint8_t>(0xB0 | ch), 0, static_cast<uint8_t>(l.sound.sfont == 0 ? std::clamp(l.sound.bank, 0, 127) : 0));
            add(0, static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(l.sound.isKit() ? (l.sound.isSfz() ? 0 : l.sound.program) : gmProgramFor(l.sound)), 0);
            add(0, static_cast<uint8_t>(0xB0 | ch), 7, static_cast<uint8_t>(l.volume));
            add(0, static_cast<uint8_t>(0xB0 | ch), 10, static_cast<uint8_t>(l.pan));
        }
        for (const LoopEvent& e : arranged(i)) {
            uint8_t status = e.status;
            if ((status & 0x0F) != kDrumChannel) status = static_cast<uint8_t>((status & 0xF0) | ch);
            add(tick(e.frame), status, e.d1, e.d2);
        }
        if (!t.messages.empty()) d.tracks.push_back(std::move(t));
    }
    // The end of the loop: an all-notes-off on every channel used, so the file lasts the whole loop.
    if (!d.tracks.empty()) d.tracks.front().messages.push_back({tick(m_length), static_cast<uint8_t>(0xB0 | (d.tracks.front().messages.front().status & 0x0F)), 123, 0});
    return d;
}

LoopState Looper::saved() const {
    LoopState st;
    st.rate = m_rate;
    st.unit = m_unit;
    st.hasGrid = m_loopHasGrid;
    st.grid = m_loopGrid;
    if (m_state == State::Empty || m_state == State::Armed || m_state == State::RecordingFirst) return st;
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i)
        if (i != m_recLayer) st.layers.push_back(m_layers[i]);
    return st;
}

bool Looper::restore(const LoopState& st) {
    if (st.layers.empty()) {
        clear();
        return true;
    }
    if (st.rate == 0 || st.unit <= 0 || st.layers.size() > static_cast<size_t>(kMaxLayers)) return false;
    std::set<int> channels;
    for (const LoopLayer& l : st.layers) {
        if (l.channel < 1 || l.channel > kMaxLayers || !channels.insert(l.channel).second) return false;
        if (l.units < 1 || l.clips.empty()) return false;
        for (int c : l.clips)
            if (c < 0 || c + l.units > kMaxUnits) return false;
    }
    clear();
    const double ratio = static_cast<double>(m_rate) / st.rate;
    m_loopHasGrid = st.hasGrid;
    m_loopGrid = st.grid;
    m_loopGrid.bpm = std::clamp(m_loopGrid.bpm, 40, 240);
    m_loopGrid.beatsPerBar = std::clamp(m_loopGrid.beatsPerBar, 1, 12);
    // A bar from the tempo at this rate (exact); a free loop's unit converted.
    m_unit = m_loopHasGrid ? beatFrames() * m_loopGrid.beatsPerBar : st.unit * ratio;
    m_layers = st.layers;
    for (LoopLayer& l : m_layers) {
        std::sort(l.clips.begin(), l.clips.end());
        l.clips.erase(std::unique(l.clips.begin(), l.clips.end()), l.clips.end());
        // Blocks of a layer never overlap: the ones that would are left out.
        std::vector<int> kept;
        for (int c : l.clips)
            if (kept.empty() || c >= kept.back() + l.units) kept.push_back(c);
        l.clips = kept;
        const uint32_t end = std::max<uint32_t>(1, unitFrame(l.units));
        l.trimStart = static_cast<uint32_t>(std::round(l.trimStart * ratio));
        l.trimEnd = static_cast<uint32_t>(std::round(l.trimEnd * ratio));
        if (l.trimEnd >= end) l.trimEnd = 0;
        if (l.trimStart >= (l.trimEnd ? l.trimEnd : end)) l.trimStart = l.trimEnd = 0;   // nothing left: no cut
        for (LoopEvent& e : l.events) {
            const double f = ratio == 1.0 ? e.frame : std::round(e.frame * ratio);
            e.frame = static_cast<uint32_t>(std::clamp(f, 0.0, static_cast<double>(end - 1)));
        }
        std::stable_sort(l.events.begin(), l.events.end(), [](const LoopEvent& a, const LoopEvent& b) { return a.frame < b.frame; });
    }
    relength();
    m_state = State::Stopped;
    publish();
    return true;
}

void Looper::setMuted(int layer, bool muted) {
    if (layer < 0 || layer >= static_cast<int>(m_layers.size()) || m_layers[layer].muted == muted) return;
    m_layers[layer].muted = muted;
    publish();
}

bool Looper::input(uint8_t status, uint8_t d1, uint8_t d2) {
    const uint8_t type = status & 0xF0;
    const uint8_t channel = status & 0x0F;
    if (type != 0x80 && type != 0x90 && type != 0xB0 && type != 0xE0) return false;
    bool changed = false;

    if (m_state == State::Armed) {
        if (type == 0xB0 && d1 == 64) {   // the pedal pressed before the first note counts
            m_armedSustain = d2 >= 64;
            return false;
        }
        if (type != 0x90 || d2 == 0) return false;
        // The first note starts the first recording: the loop begins on it.
        m_firstStart = audibleFrame();
        const LoopLayer layer = newLayer(m_armedSound, m_armedChannel);
        m_layers.assign(1, layer);
        m_recLayer = 0;
        m_held.clear();
        m_state = State::RecordingFirst;
        changed = true;
        if (m_armedSustain) {
            LoopEvent e;
            e.status = static_cast<uint8_t>(0xB0 | layer.channel);
            e.d1 = 64;
            e.d2 = 127;
            m_layers[0].events.push_back(e);
            m_held.insert({static_cast<uint8_t>(layer.channel), kSustainMark});
        }
    }

    uint32_t frame;
    // While it waits for the other loop, what is played is only practice; just before the start, it is the first note.
    bool early = false;
    if (m_following && m_state == State::Playing && m_recLayer >= 0) {
        const uint64_t zero = m_zeroFrame.load(std::memory_order_acquire);
        const int64_t left = zero == UINT64_MAX ? m_rate : static_cast<int64_t>(zero) - audibleFrame();
        const uint8_t to = channel == kDrumChannel ? static_cast<uint8_t>(kDrumChannel) : static_cast<uint8_t>(m_layers[m_recLayer].channel);
        const bool off = type == 0x80 || (type == 0x90 && d2 == 0);
        if (off && !m_held.count({to, d1})) return changed;   // the end of a note that was not recorded
        if (left > static_cast<int64_t>(m_rate) / 7) return changed;
        early = left > 0;
    }
    if (early) frame = 0;
    else if (m_state == State::RecordingFirst) frame = static_cast<uint32_t>(std::max<int64_t>(0, audibleFrame() - m_firstStart));
    else if (m_state == State::Playing && m_recLayer >= 0) frame = loopOffset();
    else return changed;

    LoopLayer& layer = m_layers[m_recLayer];
    const bool drums = channel == kDrumChannel;
    const uint8_t target = drums ? static_cast<uint8_t>(kDrumChannel) : static_cast<uint8_t>(layer.channel);
    LoopEvent e;
    e.frame = frame;
    e.status = static_cast<uint8_t>(type | target);
    e.d1 = d1;
    e.d2 = d2;
    insertSorted(layer.events, e);
    if (type == 0x90 && d2 > 0) {
        m_held.insert({target, d1});
        (drums ? layer.hasDrums : layer.hasKeys) = true;
    } else if (type == 0x80 || type == 0x90) {
        m_held.erase({target, d1});
    } else if (type == 0xB0 && d1 == 64) {
        if (d2 >= 64) m_held.insert({target, kSustainMark});
        else m_held.erase({target, kSustainMark});
    }
    // While overdubbing, what was just played is heard from the next turn of the loop on.
    if (m_state == State::Playing) publish();
    return changed;
}

void Looper::render(MidiTarget& target, float* out, unsigned frames) {
    const int64_t ns = s_clock();

    // The version of the loop replaced last time goes back to the GUI, which frees it (never here).
    const auto giveBack = [this] {
        if (!m_oldToGive || !m_swap.try_lock()) return;
        if (!m_retired) {
            m_retired = m_oldToGive;
            m_oldToGive = nullptr;
        }
        m_swap.unlock();
    };
    giveBack();
    // A new version of the loop, if the GUI made one and is not handing it over right now.
    if (!m_oldToGive && m_hasPending.load(std::memory_order_acquire) && m_swap.try_lock()) {
        Snapshot* old = m_current;
        m_current = m_pending;
        m_pending = nullptr;
        m_hasPending.store(false, std::memory_order_relaxed);
        m_swap.unlock();
        // Layers removed or muted: their notes stop. (old stays this thread's until given back.)
        if (old && m_playing) {
            for (size_t i = 0; i < old->layers.size(); ++i) {
                const LoopLayer& l = old->layers[i];
                if (l.muted) continue;
                const bool kept = m_current && i < m_current->layers.size() && m_current->layers[i].channel == l.channel &&
                                  !m_current->layers[i].muted;
                if (kept) continue;
                target.channelOff(l.channel);
            }
        }
        // Blocks moved or removed: what they held stops.
        if (m_playing && m_current)
            for (int ch = 0; ch < 16; ++ch)
                if (m_current->silence & (1u << ch)) target.channelOff(ch);
        m_oldToGive = old;
        giveBack();
        m_seek = true;
    }

    // A command waits for the version of the loop published before it.
    const int command = m_hasPending.load(std::memory_order_acquire) ? None : m_command.exchange(None, std::memory_order_acq_rel);
    switch (command) {
    case PlayFromStart:
        m_playing = true;
        m_pos = 0;
        m_seek = true;
        m_sentAtPos = false;
        m_countLeft = 0;
        m_fresh = true;
        m_leadWait = 0;
        if (m_countInRequest.exchange(false, std::memory_order_acq_rel) && m_current && m_current->barFrames) {
            m_countLeft = m_current->barFrames;   // one bar of clicks before the loop starts
            m_countPos = 0;
            m_countBeat = 0;
        }
        if (m_leadRequest.exchange(false, std::memory_order_acq_rel)) m_leadWait = m_rate;   // see below
        else m_zeroFrame.store(m_frame + m_countLeft, std::memory_order_release);
        break;
    case Stop:
        if (m_playing && m_current)
            for (const LoopLayer& l : m_current->layers) target.channelOff(l.channel);
        m_playing = false;
        m_countLeft = m_leadWait = 0;
        break;
    default:
        break;
    }
    m_blockFrame.store(m_frame, std::memory_order_release);
    m_blockNs.store(ns, std::memory_order_release);

    const Snapshot* s = m_current;
    const uint32_t len = s ? s->length : 0;
    m_audioLength.store(len, std::memory_order_relaxed);
    const auto click = [&target](bool accent) {
        target.send(static_cast<uint8_t>(0x90 | kClickChannel), accent ? 76 : 77, accent ? 120 : 85);   // wood blocks
    };

    m_pace = {};
    unsigned done = 0;
    if (m_playing && m_leadWait > 0) {
        // The other loop gives the start; if it does not play after all, it is now.
        if (m_leadIn >= 0 || m_leadWait <= frames) {
            m_countLeft = static_cast<uint32_t>(std::max<int64_t>(0, m_leadIn));
            m_countPos = 0;
            m_countBeat = s ? s->beats.size() : 0;   // without a click
            m_leadWait = 0;
            m_zeroFrame.store(m_frame + m_countLeft, std::memory_order_release);
        } else {
            m_leadWait -= frames;
            m_countingIn.store(true, std::memory_order_relaxed);
            target.render(out, frames);
            m_frame += frames;
            return;
        }
    }
    // Count-in: a bar of clicks, the loop not started yet.
    if (m_playing && s && m_countLeft > 0) {
        const size_t bpb = std::min(s->beatsPerBar, s->beats.size());
        while (done < frames && m_countLeft > 0) {
            uint32_t step = std::min<uint32_t>(frames - done, m_countLeft);
            if (m_countBeat < bpb) step = std::min(step, s->beats[m_countBeat] - m_countPos);
            if (step > 0) {
                target.render(out + 2 * static_cast<size_t>(done), step);
                done += step;
                m_countPos += step;
                m_countLeft -= step;
            }
            if (m_countBeat < bpb && s->beats[m_countBeat] <= m_countPos) {
                click(m_countBeat == 0);
                ++m_countBeat;
            }
        }
    }
    m_countingIn.store(m_countLeft > 0, std::memory_order_relaxed);

    if (!m_playing || len == 0) {
        if (done < frames) target.render(out + 2 * static_cast<size_t>(done), frames - done);
        m_frame += frames;
        return;
    }
    if (m_countLeft > 0) {
        m_frame += frames;   // the buffer ends before the start
        m_audioPos.store(0, std::memory_order_relaxed);
        return;
    }
    if (m_fresh) m_pace.started = static_cast<int>(done);
    m_fresh = false;
    if (m_pos >= len) {
        m_pos %= len;
        m_seek = true;
        m_sentAtPos = false;
    }
    const size_t n = std::min(s->layers.size(), m_cursor.size());
    if (m_seek) {
        // From the messages at the current place, or after them when they were already sent (a new version
        // of the loop arriving in the middle of a turn).
        for (size_t i = 0; i < n; ++i) {
            const auto& ev = s->layers[i].events;
            const auto at = m_sentAtPos
                                ? std::upper_bound(ev.begin(), ev.end(), m_pos, [](uint32_t f, const LoopEvent& x) { return f < x.frame; })
                                : std::lower_bound(ev.begin(), ev.end(), m_pos, [](const LoopEvent& x, uint32_t f) { return x.frame < f; });
            m_cursor[i] = static_cast<size_t>(at - ev.begin());
        }
        const auto& b = s->beats;
        m_beatCursor = static_cast<size_t>((m_sentAtPos ? std::upper_bound(b.begin(), b.end(), m_pos)
                                                        : std::lower_bound(b.begin(), b.end(), m_pos)) -
                                           b.begin());
        m_seek = false;
    }

    // Render up to the next message (or beat), send it, and so on: every message lands on its exact frame.
    const bool metronome = m_metronome.load(std::memory_order_relaxed);
    const size_t bpb = s->beatsPerBar ? s->beatsPerBar : 4;
    while (done < frames) {
        uint32_t step = std::min<uint32_t>(frames - done, len - m_pos);
        for (size_t i = 0; i < n; ++i) {
            const auto& ev = s->layers[i].events;
            if (m_cursor[i] < ev.size()) step = std::min(step, ev[m_cursor[i]].frame - m_pos);
        }
        if (m_beatCursor < s->beats.size()) step = std::min(step, s->beats[m_beatCursor] - m_pos);
        if (step > 0) {
            target.render(out + 2 * static_cast<size_t>(done), step);
            done += step;
            m_pos += step;
        }
        for (size_t i = 0; i < n; ++i) {
            const LoopLayer& l = s->layers[i];
            size_t& c = m_cursor[i];
            while (c < l.events.size() && l.events[c].frame <= m_pos) {
                if (!l.muted) target.send(l.events[c].status, l.events[c].d1, l.events[c].d2);
                ++c;
            }
        }
        while (m_beatCursor < s->beats.size() && s->beats[m_beatCursor] <= m_pos) {
            if (metronome) click(m_beatCursor % bpb == 0);
            ++m_beatCursor;
        }
        m_sentAtPos = true;
        if (m_pos >= len) {   // round again
            m_pos = 0;
            m_cursor.fill(0);
            m_beatCursor = 0;
            m_sentAtPos = false;
        }
    }
    m_pace.playing = true;
    m_pace.at = static_cast<int64_t>(m_pos) - frames;
    m_pace.length = len;
    m_pace.units = s->units;
    m_frame += frames;
    m_audioPos.store(m_pos, std::memory_order_relaxed);
}

} // namespace rt::audio
