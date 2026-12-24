// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/AudioLoop.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rt::arrange {

namespace {
int64_t beatFrames(const AudioLoop::Grid& g) { return std::llround(60.0 * kRate / std::clamp(g.bpm, 20.0, 400.0)); }
constexpr uint64_t kNotYet = ~uint64_t(0);
int64_t wrap(int64_t t, int64_t n) { t %= n; return t < 0 ? t + n : t; }
}

AudioLoop::Sound::Sound(int64_t frames)
    : data(static_cast<float*>(std::calloc(static_cast<size_t>(2 * frames), sizeof(float))), std::free),
      peaks(new std::atomic<float>[static_cast<size_t>(frames / kPeak + 1)]()), room(data ? frames : 0) {}

AudioLoop::~AudioLoop() {
    delete m_pending.exchange(nullptr);
    for (Slots* p = m_retired.exchange(nullptr); p;) { Slots* n = p->next; delete p; p = n; }
    delete m_slots;
}

// ---------------------------------------------------------------- interface

void AudioLoop::send(Command c) {
    m_waitingCommands.push_back(std::move(c));
    flush();
}

void AudioLoop::flush() {
    size_t k = 0;
    for (uint64_t n = m_sent.load(std::memory_order_relaxed); k < m_waitingCommands.size() && n - m_done.load(std::memory_order_acquire) < kCommands; ++k) {
        m_commands[n % kCommands] = m_waitingCommands[k];
        m_sent.store(++n, std::memory_order_release);
    }
    m_waitingCommands.erase(m_waitingCommands.begin(), m_waitingCommands.begin() + static_cast<std::ptrdiff_t>(k));
}

void AudioLoop::publish() {
    for (Slots* p = m_retired.exchange(nullptr, std::memory_order_acquire); p;) { Slots* n = p->next; delete p; p = n; }
    auto* s = new Slots;
    for (const Layer& l : m_layers) s->s[s->n++] = l.sound.get();
    delete m_pending.exchange(s, std::memory_order_acq_rel);
    // Counted from here: the block under way may still use the list of before.
    for (auto& b : m_bin) if (b.first == kNotYet) b.first = m_blocks.load(std::memory_order_acquire) + 2;
}

void AudioLoop::record(Source source, const std::string& name, const Follow& follow) {
    const bool expect = std::exchange(m_expect, false);
    poll();
    const State s = state();
    if (s == State::First || s == State::Overdub) return send({Command::Close});
    if (s == State::Waiting || s == State::Counting) return clear();       // pressed again: given up
    if (m_layers.size() >= kMaxLayers) return;
    Layer l;
    l.id = m_next++;
    l.source = source;
    l.name = name;
    const bool first = m_layers.empty();
    int64_t fixed = m_grid.on ? beatFrames(m_grid) * m_grid.beats * m_grid.bars : 0;
    if (first) {
        m_follow = follow;
        m_bars = m_grid.on ? m_grid.bars : 0;
        m_beats = m_grid.on ? m_grid.beats : 0;
        if (follow.unit > 0) {
            int units = follow.units;
            while (units > 1 && units * follow.unit > kLongest) units /= 2;
            fixed = units > 0 ? std::llround(units * follow.unit) : 0;
            m_bars = follow.beats ? units : 0;          // 0: known at the end (poll)
            m_beats = follow.beats;
        }
    }
    l.sound = std::make_shared<Sound>(first ? (fixed ? std::min<int64_t>(fixed, kLongest) : kLongest) + kRate : m_length.load());
    if (!l.sound->room) return;            // no memory
    for (auto& u : m_undone) m_bin.push_back({kNotYet, u.sound});
    m_undone.clear();
    m_layers.push_back(l);
    publish();
    Command c{Command::Record, l.sound.get(), first ? std::min<int64_t>(fixed, kLongest) : m_length.load(), m_onSound && !m_grid.on, m_grid};
    if (first && follow.unit > 0) {
        c.onSound = false;
        c.follow = follow;
        c.grid.beats = std::max(1, follow.beats);
        c.grid.bpm = follow.beats ? 60.0 * kRate / (follow.unit / follow.beats) : 60;
    }
    c.expect = expect;
    send(c);
}

void AudioLoop::play() { Command c{Command::Play}; c.expect = std::exchange(m_expect, false); send(c); }
void AudioLoop::stop() { send({Command::Stop}); }
void AudioLoop::finish() { send({Command::Finish}); }

bool AudioLoop::undo() {
    poll();
    if (m_layers.empty()) return false;
    const State s = state();
    if (m_layers.size() == 1) {
        // The first one makes the loop: without it there is none. It can come back while nothing else was done.
        const bool whole = (s == State::Playing || s == State::Stopped) && !m_writing.load();
        const Layer kept = m_layers.back();
        const int64_t n = m_length.load();
        const int bars = m_bars, beats = m_beats;
        clear();
        setBars(bars, beats);                  // for redo
        if (whole) { m_undone.push_back(kept); m_undone.back().loop = n; m_bin.pop_back(); }
        return true;
    }
    send({Command::Drop, m_layers.back().sound.get()});
    if (s == State::Overdub || m_writing.load()) m_bin.push_back({kNotYet, m_layers.back().sound});
    else m_undone.push_back(m_layers.back());
    m_layers.pop_back();
    publish();
    return true;
}

bool AudioLoop::redo() {
    poll();
    if (!canRedo()) return false;
    Layer l = m_undone.back();
    m_undone.pop_back();
    if (l.loop > 0) {                      // the one that made the loop
        const int64_t n = l.loop;
        l.loop = 0;
        restore(n, {l}, m_bars, m_beats);
        play();
        return true;
    }
    m_layers.push_back(l);
    publish();
    return true;
}

void AudioLoop::clear() {
    send({Command::Clear});
    for (auto* list : {&m_undone, &m_layers}) {
        for (auto& l : *list) m_bin.push_back({kNotYet, l.sound});
        list->clear();
    }
    publish();
}

void AudioLoop::remove(int id) {
    for (size_t i = 0; i < m_layers.size(); ++i) if (m_layers[i].id == id) {
        if (m_layers.size() == 1 || i + 1 == m_layers.size()) { undo(); return; }
        send({Command::Drop, m_layers[i].sound.get()});   // its end may still be being written
        m_bin.push_back({kNotYet, m_layers[i].sound});
        m_layers.erase(m_layers.begin() + static_cast<std::ptrdiff_t>(i));
        return publish();
    }
}

void AudioLoop::setVolume(int id, float v) { for (Layer& l : m_layers) if (l.id == id) l.sound->volume.store(std::clamp(v, 0.0f, 2.0f)); }
void AudioLoop::setMute(int id, bool on) { for (Layer& l : m_layers) if (l.id == id) l.sound->mute.store(on); }

void AudioLoop::setFile(int id, const std::string& path, float scale) { for (Layer& l : m_layers) if (l.id == id) { l.file = path; l.scale = scale; } }

bool AudioLoop::poll() {
    flush();
    const uint64_t now = m_blocks.load(std::memory_order_acquire);
    const bool heard = m_waitingCommands.empty() && m_done.load(std::memory_order_acquire) == m_sent.load(std::memory_order_relaxed);
    std::erase_if(m_bin, [&](const auto& b) { return heard && b.first != kNotYet && now > b.first; });
    const State s = state();
    if (heard && s == State::Empty && !m_layers.empty()) {   // given up, or too short to be a loop
        for (auto& l : m_layers) m_bin.push_back({kNotYet, l.sound});
        m_layers.clear();
        publish();
        m_seen = State::Overdub;           // told below
    }
    if (m_bars == 0 && m_follow.unit > 0 && m_follow.beats && m_length.load() > 0) m_bars = std::max(1, static_cast<int>(std::lround(static_cast<double>(m_length.load()) / m_follow.unit)));
    const bool busy1 = m_writing.load();
    const bool changed = s != m_seen || busy1 != m_sawBusy;
    m_seen = s;
    m_sawBusy = busy1;
    return changed;
}

std::vector<float> AudioLoop::render(const Layer& l, int turns) const {
    const int64_t n = m_length.load();
    std::vector<float> out;
    if (n <= 0 || l.sound->room < n) return out;
    out.reserve(static_cast<size_t>(2 * n * turns));
    for (int t = 0; t < turns; ++t) out.insert(out.end(), l.sound->data.get(), l.sound->data.get() + 2 * n);
    return out;
}

void AudioLoop::restore(int64_t length, std::vector<Layer> layers, int bars, int beats) {
    clear();
    setBars(bars, beats);
    m_follow = {};
    if (length <= 0 || layers.empty()) return;
    if (layers.size() > kMaxLayers) layers.resize(kMaxLayers);
    m_layers = std::move(layers);
    for (Layer& l : m_layers) l.id = m_next++;
    m_length.store(length);
    publish();
    send({Command::Load, nullptr, length});
}

// ---------------------------------------------------------------- audio thread

// The place of the next frame, at a place of the other loop (or 0).
void AudioLoop::align(int64_t at) {
    m_rest = 0;
    turn();
    m_pos = m_num > 0 ? static_cast<int64_t>(std::fmod(static_cast<double>(wrap(at, std::max<int64_t>(1, m_pace.length))), static_cast<double>(m_num) / static_cast<double>(m_den))) : 0;
    if (m_pos >= m_turn) m_pos = 0;
}
// The length of the turn that begins.
void AudioLoop::turn() {
    m_turn = m_len;
    if (m_num <= 0) return;
    m_turn = m_num / m_den;
    m_rest += m_num % m_den;
    if (m_rest >= m_den) { m_rest -= m_den; ++m_turn; }
}
// Are they made of the same units? Then a turn is so many of the other's, exactly.
void AudioLoop::keepStep() {
    int64_t num = 0, den = 1;
    if (m_pace.on && m_pace.playing && m_pace.length > 0 && m_pace.units > 0 && m_len > 0) {
        const double unit = static_cast<double>(m_pace.length) / m_pace.units, k = std::round(static_cast<double>(m_len) / unit);
        if (k >= 1 && std::fabs(k * unit - static_cast<double>(m_len)) <= 2) { num = m_pace.length * static_cast<int64_t>(k); den = m_pace.units; }
    }
    if (num == m_num && den == m_den) return;
    m_num = num;
    m_den = den;
    m_rest = 0;
    if (m_len > 0 && m_turn != m_len) m_turn = std::max(m_len, m_pos + 1);
}

int64_t AudioLoop::framesTo(double length) const {
    if (!m_playing || m_len <= 0) return -1;
    const double turn = static_cast<double>(m_turn), q = std::round(turn / std::max(1.0, length));
    const double step = q >= 2 && std::fabs(turn - q * length) <= 2 + q ? turn / q : turn;    // it fits several times: no need to wait for the end
    double to = std::ceil(static_cast<double>(m_pos) / step) * step - static_cast<double>(m_pos);
    if (to < kRate * .3) to += step;                    // time to get ready
    return std::llround(to);
}

void AudioLoop::run(const Command& c) {
    switch (c.kind) {
    case Command::Record:
        if (m_len > 0) {                                // over the loop
            m_tail = m_take;                            // the one just closed still has its end to write
            if (!m_playing) { m_playing = true; align(m_pace.on && m_pace.playing ? m_pace.at : 0); }
            m_take = {c.sound, m_pos, m_pos, -1, false};
            m_writing.store(true);
            setState(State::Overdub);
            break;
        }
        m_wanted = c;
        m_onSoundNow = c.onSound;
        m_stopThen = false;
        if (c.follow.unit > 0) {
            m_leadWait = true;                          // see process()
            m_patience = 0;
            m_beatsLeft.store(0);
            setState(State::Counting);
        } else if (c.length > 0) {
            m_count = beatFrames(c.grid) * c.grid.beats;
            m_clock = 0;
            setState(State::Counting);
        } else if (c.onSound) {
            m_waiting = true;
            setState(State::Waiting);
        } else {
            m_take = {c.sound, 0, 0, -1, true};
            m_writing.store(true);
            setState(State::First);
        }
        break;
    case Command::Close:
    case Command::Finish:
        if (c.kind == Command::Finish && (m_waiting || m_leadWait || m_count > 0)) { m_waiting = m_leadWait = false; m_count = 0; m_beatsLeft.store(0); setState(State::Empty); break; }
        close();
        break;
    case Command::Play:
        if (m_take.sound && m_take.end < 0) { close(); break; }
        if (m_len <= 0) break;
        m_playing = !m_playing;
        if (m_playing) { align(m_pace.on && m_pace.playing ? m_pace.at : 0); m_gate = 0; m_clock = 0; }
        setState(m_playing ? State::Playing : State::Stopped);
        break;
    case Command::Stop:
        if (m_waiting || m_leadWait || m_count > 0) { m_waiting = m_leadWait = false; m_count = 0; m_beatsLeft.store(0); setState(State::Empty); break; }
        if (m_take.sound && m_take.end < 0) { close(); m_stopThen = m_take.sound && m_take.end < 0; }
        if (m_len > 0) { m_playing = false; setState(State::Stopped); }
        break;
    case Command::Drop:
        if (m_tail.sound == c.sound) m_tail.sound = nullptr;
        if (m_take.sound == c.sound) {
            m_take.sound = nullptr;
            if (m_len > 0) setState(m_playing ? State::Playing : State::Stopped);
        }
        m_writing.store(m_take.sound || m_tail.sound);
        break;
    case Command::Clear:
        m_take.sound = m_tail.sound = nullptr;
        m_wanted = {};
        m_waiting = m_playing = m_leadWait = m_stopThen = false;
        m_len = m_pos = m_count = m_turn = m_num = m_rest = 0;
        m_den = 1;
        m_length.store(0);
        m_beatsLeft.store(0);
        m_writing.store(false);
        setState(State::Empty);
        break;
    case Command::Load:
        m_len = m_turn = c.length;
        m_num = m_rest = 0;
        m_length.store(c.length);
        m_pos = 0;
        m_playing = false;
        setState(State::Stopped);
        break;
    }
}

// The end of a recording: it goes on for the delay of the card and the crossfade, then it is over.
void AudioLoop::close() {
    Take& t = m_take;
    if (!t.sound || t.end >= 0) return;
    if (t.first && m_wanted.length <= 0 && m_wanted.follow.unit > 0) {
        // In step: up to the nearest end of a unit, which may be still to come.
        const double unit = m_wanted.follow.unit;
        const double units = std::clamp(std::round(static_cast<double>(t.at) / unit), 1.0, std::max(1.0, std::floor(kLongest / unit)));
        m_wanted.length = std::llround(units * unit);
        if (t.at < m_wanted.length) return;
    }
    if (t.first) {
        // T.AT frames have come in since the button (or the first note).
        const int64_t n = std::min<int64_t>(m_wanted.length > 0 ? m_wanted.length : t.at - t.lead, t.sound->room - kRate / 2);
        if (n < kRate * 3 / 10) {                       // pressed twice by mistake
            t.sound = nullptr;
            m_writing.store(false);
            setState(State::Empty);
            m_length.store(0);          // the interface takes the layer away (poll)
            return;
        }
        m_len = n;
        m_length.store(n);
        m_num = m_rest = 0;
        m_turn = n;
        keepStep();
        turn();
        t.end = n;
        // What came in past the end already goes to the crossfade at the beginning.
        float* d = t.sound->data.get();
        for (int64_t j = n; j < t.at - m_late; ++j) {
            const auto k = static_cast<size_t>(j - n);
            const float g = k < kFade ? 1 - static_cast<float>(k + 1) / kFade : 0;
            for (size_t c = 0; c < 2; ++c) d[2 * k + c] += g * d[2 * (static_cast<size_t>(n) + k) + c];
        }
        m_playing = true;
        m_pos = t.at % n;                               // the button may come after the end
        m_gate = t.lead > 0 ? 0 : 1;                    // it goes on from what was just played; begun on a note, it comes in in its middle
        m_clock = 0;
    } else t.end = t.at;
    if (m_stopThen) m_playing = m_stopThen = false;
    setState(m_playing ? State::Playing : State::Stopped);
}

// One frame that comes in, LATE after what it was played with (already taken off T.AT).
void AudioLoop::write(Take& t, const float* wet) {
    const int64_t at = t.at++;
    if (at < t.begin) return;
    float g = std::min(1.0f, static_cast<float>(at - t.begin + 1) / kFade);
    if (t.end >= 0) {
        if (at >= t.end + kFade) { t.sound = nullptr; return; }
        if (at >= t.end) g = std::min(g, 1 - static_cast<float>(at - t.end + 1) / kFade);
    }
    const int64_t n = m_len > 0 ? m_len : t.sound->room;
    if (m_len <= 0 && at >= n) return;
    const int64_t i = wrap(at, n);
    float* d = t.sound->data.get() + 2 * i;
    d[0] += g * wet[0];
    d[1] += g * wet[1];
    auto& p = t.sound->peaks[static_cast<size_t>(i / kPeak)];
    const float v = std::max(std::fabs(d[0]), std::fabs(d[1]));
    if (v > p.load(std::memory_order_relaxed)) p.store(v, std::memory_order_relaxed);
}

void AudioLoop::process(const float* wet, const float* dry, float* out, unsigned frames, int64_t late, const Pace& pace) {
    m_pace = pace;
    keepStep();
    late = std::max<int64_t>(1, late);      // a layer is never heard while it is being written
    m_late = late;
    if (Slots* s = m_pending.exchange(nullptr, std::memory_order_acq_rel)) {
        if (m_slots) {
            // The gains follow their layers, whatever was taken away before them.
            float gains[kMaxLayers]{};
            for (int i = 0; i < s->n; ++i) for (int k = 0; k < m_slots->n; ++k) if (s->s[i] == m_slots->s[k]) gains[i] = m_gain[k];
            std::copy_n(gains, kMaxLayers, m_gain);
            Slots* head = m_retired.load(std::memory_order_relaxed);
            do m_slots->next = head;
            while (!m_retired.compare_exchange_weak(head, m_slots, std::memory_order_release, std::memory_order_relaxed));
        }
        m_slots = s;
    }
    for (uint64_t d = m_done.load(std::memory_order_relaxed); d < m_sent.load(std::memory_order_acquire); m_done.store(++d, std::memory_order_release)) {
        const Command& c = m_commands[d % kCommands];
        // The other loop is about to start, in this buffer or the next: it gives the beginning.
        if (c.expect && m_len > 0 && !m_playing && pace.on && !pace.playing && (m_patience += static_cast<int>(frames)) < kRate) break;
        m_patience = 0;
        run(c);
    }
    if (m_leadWait) {
        if (pace.playing && pace.length > 0) {
            // The next turn of the other loop, or the next place in it where this one falls right.
            const double whole = static_cast<double>(pace.length), n = static_cast<double>(m_wanted.length), q = n > 0 ? std::round(whole / n) : 1;
            const double step = q >= 2 && std::fabs(whole - q * n) <= 2 + q ? whole / q : whole;
            const auto at = static_cast<double>(wrap(pace.at, pace.length));
            double to = std::ceil(at / step) * step - at;
            if (to < kRate * .3) to += step;            // time to get ready
            m_count = std::llround(to) + 1;             // the recording begins on the frame that brings it to 0
            m_leadWait = false;
        } else if ((m_patience += static_cast<int>(frames)) >= kRate) { m_leadWait = false; m_count = 1; }
    }
    // Both from the start.
    const bool together = pace.on && pace.started >= 0 && m_len > 0;
    float volume[kMaxLayers]{};
    const int layers = m_slots ? m_slots->n : 0;
    for (int i = 0; i < layers; ++i) volume[i] = m_slots->s[i]->mute.load(std::memory_order_relaxed) ? 0 : m_slots->s[i]->volume.load(std::memory_order_relaxed);
    static constexpr float kNone[2] = {0, 0};
    const bool click = m_click.load(std::memory_order_relaxed);
    for (unsigned f = 0; f < frames; ++f) {
        const float* in = wet ? wet + 2 * f : kNone;
        float* o = out + 2 * f;
        if (together && static_cast<int>(f) == pace.started && !(m_playing && (m_take.sound || std::min(m_pos, m_turn - m_pos) <= 2))) {
            if (!m_playing) m_gate = 0;
            m_playing = true;
            m_rest = 0;
            turn();
            m_pos = 0;
            m_clock = 0;
            if (state() == State::Stopped) setState(State::Playing);
        }
        // The count-in, then the recording by itself.
        if (m_count > 0) {
            const int64_t beat = std::max<int64_t>(1, beatFrames(m_wanted.grid));
            m_beatsLeft.store(static_cast<int>((m_count + beat - 1) / beat), std::memory_order_relaxed);
            if (m_count-- == 1) {
                m_beatsLeft.store(0);
                m_take = {m_wanted.sound, 0, 0, -1, true};
                m_writing.store(true);
                setState(State::First);
            }
        }
        if (m_waiting && dry) {
            if (std::fabs(dry[f]) > .02f) {             // about -34 dB: a note, not the hum of the pickups
                m_waiting = false;
                m_take = {m_wanted.sound, 0, 0, -1, true};
                m_writing.store(true);
                setState(State::First);
                // What came just before, so that the attack is whole. The place of the first frame allows for the delay
                // that write() is about to take off.
                m_take.at = late;
                m_take.lead = late / 2 + kBefore;
                for (int k = 0; k < kBefore; ++k) { const int q = (m_beforeAt + k) % kBefore; Take t = m_take; t.at -= late; write(t, m_before + 2 * q); m_take.at++; }
            }
        }
        m_before[2 * m_beforeAt] = in[0];
        m_before[2 * m_beforeAt + 1] = in[1];
        m_beforeAt = (m_beforeAt + 1) % kBefore;
        if (m_tail.sound) {
            Take t = m_tail;
            t.at -= late;
            write(t, in);
            m_tail.at++;
            if (!t.sound) { m_tail.sound = nullptr; if (!m_take.sound) m_writing.store(false); }
        }
        if (m_take.sound) {
            Take t = m_take;
            t.at -= late;                               // where it was heard
            write(t, in);
            m_take.at++;
            if (!t.sound) { m_take.sound = nullptr; if (!m_tail.sound) m_writing.store(false); }
            else if (m_take.first && m_take.end < 0) {
                m_shown.store(m_take.at, std::memory_order_relaxed);
                if ((m_wanted.length > 0 && m_take.at >= m_wanted.length) || m_take.at >= kLongest) {
                    close();
                    if (m_len > 0 && m_playing) m_pos = m_pos > 0 ? m_pos - 1 : m_turn - 1;   // this very frame is still the last one
                }
            }
        }
        // The metronome: while counting, recording the first layer, and playing if it is wished.
        if (m_wanted.length > 0 && click && !(pace.on && pace.playing) && (m_count > 0 || (m_take.sound && m_take.first && m_take.end < 0) || (m_playing && m_len > 0))) {
            const int64_t beat = beatFrames(m_wanted.grid), t = m_clock % (beat * m_wanted.grid.beats), i = t % beat;
            if (i < 2400) {
                const float v = .28f * std::exp(-static_cast<float>(i) / 420) * std::sin(2 * 3.14159265f * (t < beat ? 1760.0f : 1175.0f) * static_cast<float>(i) / kRate);
                o[0] += v;
                o[1] += v;
            }
            ++m_clock;
        }
        m_gate = std::clamp(m_gate + (m_playing ? .004f : -.004f), 0.0f, 1.0f);
        for (int i = 0; i < layers; ++i) m_gain[i] += .004f * (volume[i] - m_gain[i]);
        if (m_len > 0 && (m_playing || m_gate > 0)) {
            for (int i = 0; i < layers; ++i) {
                const Sound& s = *m_slots->s[i];
                if (m_len > s.room) continue;
                const float g = m_gain[i] * m_gate;
                const auto at = static_cast<size_t>(std::min(m_pos, m_len - 1));      // a turn may last a frame more
                o[0] += g * s.data[2 * at];
                o[1] += g * s.data[2 * at + 1];
            }
            if (++m_pos >= m_turn) { m_pos = 0; turn(); }
        }
    }
    if (m_len > 0) m_shown.store(m_pos, std::memory_order_relaxed);
    m_blocks.fetch_add(1, std::memory_order_release);
}

} // namespace rt::arrange
