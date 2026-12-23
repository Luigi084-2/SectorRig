// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/Album.h"

#include <algorithm>
#include <cmath>
#include <complex>

#include "arrange/Loudness.h"
#include "rig/Eq.h"

namespace rt::arrange {

using rig::dbToGain;

Album::Album() {
    m_track = m_desk.addTrack("album", Source::File);
    for (const char* fx : {"studio.eq", "studio.bands", "studio.width"}) m_desk.addFx(m_track, fx);
    m_desk.master().knob[Master::Glue].store(0);
    m_desk.master().ceiling.store(static_cast<float>(m_ceiling));
}

const Song* Album::song(int id) const {
    for (const Song& s : m_songs) if (s.id == id) return &s;
    return nullptr;
}
int Album::add(Song s, int index) {
    if (!s.wave || s.wave->frames < 1) return 0;
    s.id = m_next++;
    s.measured = false;
    const int id = s.id;
    m_songs.insert(index < 0 || index > static_cast<int>(m_songs.size()) ? m_songs.end() : m_songs.begin() + index, std::move(s));
    reached();
    return id;
}
void Album::remove(int id) { std::erase_if(m_songs, [id](const Song& s) { return s.id == id; }); reached(); }
void Album::move(int id, int delta) {
    for (int i = 0; i < static_cast<int>(m_songs.size()); ++i) if (m_songs[static_cast<size_t>(i)].id == id) {
        const int to = std::clamp(i + delta, 0, static_cast<int>(m_songs.size()) - 1);
        const auto b = m_songs.begin();
        if (to > i) std::rotate(b + i, b + i + 1, b + to + 1); else std::rotate(b + to, b + i, b + i + 1);
        break;
    }
    lay();                                     // the order changes no measure
}
void Album::change(const Song& n) {
    for (Song& s : m_songs) if (s.id == n.id) {
        const bool sound = s.wave != n.wave || s.offset != n.offset || s.lufs != n.lufs || s.fadeIn != n.fadeIn || s.fadeOut != n.fadeOut;
        s = n;
        if (sound) { s.measured = false; reached(); } else lay();
        return;
    }
}
void Album::clear() {
    m_desk.stop();
    m_songs.clear();
    title = artist = year = genre = cover = {};
    m_bare = false;
    changed();
}
void Album::setLevels(double target, double keep, double ceiling) {
    m_target = std::clamp(target, -30.0, -5.0);
    m_keep = std::clamp(keep, 0.0, 1.0);
    m_ceiling = std::clamp(ceiling, -6.0, 0.0);
    m_desk.master().ceiling.store(static_cast<float>(m_ceiling));
    changed();
}

double Album::wanted(int i) const {
    double loudest = -120;
    for (const Song& s : m_songs) loudest = std::max(loudest, s.lufs);
    const Song& s = m_songs[static_cast<size_t>(i)];
    return m_target - m_keep * std::min(12.0, loudest - s.lufs) + s.offset;
}
double Album::gain(int i) const {
    const Song& s = m_songs[static_cast<size_t>(i)];
    return s.known ? s.gain + wanted(i) - s.aim : wanted(i) - kInto;
}
int64_t Album::end(int i) const { return start(i) + m_songs[static_cast<size_t>(i)].wave->frames; }
int Album::at(int64_t frame) const {
    for (int i = static_cast<int>(m_songs.size()) - 1; i >= 0; --i) if (frame >= start(i)) return frame < end(i) || i + 1 == static_cast<int>(m_songs.size()) ? i : i + 1;
    return m_songs.empty() ? -1 : 0;
}
void Album::setBare(bool on) {
    m_bare = on;
    m_desk.tracks().front().strip->bare.store(on);
    lay();
}
void Album::changed() {
    ++m_state;
    for (Song& s : m_songs) s.measured = false;
    lay();
}

void Album::reached() {
    ++m_state;
    for (size_t i = 0; i < m_songs.size(); ++i) if (std::fabs(wanted(static_cast<int>(i)) - m_songs[i].aim) > .01) m_songs[i].measured = false;
    lay();
}

// The songs on the timeline of the desk. Not measured yet: about right.
void Album::lay() {
    m_starts.clear();
    int64_t at = 0;
    for (size_t i = 0; i < m_songs.size(); ++i) {
        if (i) at = std::max<int64_t>(m_starts.back() + kSector, at + std::llround(m_songs[i].gap * kRate));
        at = (at + kSector - 1) / kSector * kSector;
        m_starts.push_back(at);
        at += m_songs[i].wave->frames;
    }
    std::vector<int> old;
    for (const Clip& c : m_desk.tracks().front().clips) old.push_back(c.id);
    Curve gain;
    gain.param = Strip::Volume;
    for (size_t i = 0; i < m_songs.size(); ++i) {
        const Song& s = m_songs[i];
        const int id = m_desk.addClip(m_track, s.wave, m_starts[i]);
        for (Clip c : m_desk.tracks().front().clips) if (c.id == id) {
            c.fadeIn = s.fadeIn;
            c.fadeOut = s.fadeOut;
            c.gainDb = static_cast<float>(kInto - s.lufs);
            m_desk.setClip(m_track, c);
            break;
        }
        const double g = m_bare ? wanted(static_cast<int>(i)) - kInto : this->gain(static_cast<int>(i));
        int64_t from = m_starts[i], to = m_starts[i] + s.wave->frames;
        if (i && m_starts[i] <= m_starts[i - 1] + m_songs[i - 1].wave->frames) from = m_starts[i - 1] + m_songs[i - 1].wave->frames + 1;     // over the end of the one before: from one gain to the other
        if (i + 1 < m_songs.size()) to = std::min(to, m_starts[i + 1]);
        if (from > to) from = to;
        gain.points.push_back({from, static_cast<float>(g)});
        gain.points.push_back({to, static_cast<float>(g)});
    }
    for (int id : old) m_desk.removeClip(m_track, id);
    m_desk.setCurve(m_track, gain);
}

// ---------------------------------------------------------------- the same, to files

Mastered::Mastered(const Album& a) : m_length(a.length()), m_ceiling(a.ceiling()) {
    for (int i = 0; i < static_cast<int>(a.songs().size()); ++i) {
        const Song& s = a.songs()[static_cast<size_t>(i)];
        Piece p;
        p.wave = s.wave;
        p.start = a.start(i);
        p.fadeIn = s.fadeIn;
        p.fadeOut = s.fadeOut;
        p.into = dbToGain(static_cast<float>(Album::kInto - s.lufs));
        p.wanted = a.wanted(i);
        p.gain = a.gain(i);
        m_songs.push_back(std::move(p));
    }
    for (const Fx& f : a.desk().tracks().front().fx) if (!f.block->bypass.load()) m_chain.push_back(rig::sameBlock(*f.block, kRate));
}

Mastered::Chain Mastered::chain() const {
    Chain c;
    for (const auto& b : m_chain) c.push_back(rig::sameBlock(*b, kRate));
    return c;
}

// The song from FROM (of the album) on, added.
void Mastered::read(const Piece& p, int64_t from, float* add, int n) {
    for (int i = static_cast<int>(std::max<int64_t>(0, p.start - from)), e = static_cast<int>(std::clamp<int64_t>(p.start + p.wave->frames - from, 0, n)); i < e; ++i) {
        const int64_t t = from + i - p.start, left = p.wave->frames - 1 - t;
        const float f = p.into * std::min(1.0f, std::min(static_cast<float>(t + 1) / static_cast<float>(std::max<int64_t>(96, p.fadeIn)), static_cast<float>(left + 1) / static_cast<float>(std::max<int64_t>(96, p.fadeOut))));
        add[2 * i] += p.wave->at(t, 0) * f;
        add[2 * i + 1] += p.wave->at(t, 1) * f;
    }
}

static int heldBack(const std::vector<std::shared_ptr<rig::Block>>& chain) {
    int n = 0;
    for (const auto& b : chain) n += b->latency();
    return n;
}
static void through(const std::vector<std::shared_ptr<rig::Block>>& chain, float* x, int n) {
    float y[2 * rig::kMaxFrames];
    for (const auto& b : chain) {
        const float* in[1] = {x};
        b->process(in, y, n);
        for (int i = 0; i < 2 * n; ++i) x[i] = std::isfinite(y[i]) ? y[i] : 0.0f;
    }
}

Mastered::Measure Mastered::measure(int index, const std::atomic<bool>* cancel) const {
    const Piece& p = m_songs[static_cast<size_t>(index)];
    const Chain fx = chain();
    const int late = heldBack(fx);
    std::vector<float> x(static_cast<size_t>(2 * (p.wave->frames + late + rig::kMaxFrames)));
    LoudnessMeter meter;
    for (int64_t at = 0; at < p.wave->frames + late; at += rig::kMaxFrames) {
        if (cancel && cancel->load()) return {};
        float* b = &x[static_cast<size_t>(2 * at)];
        read(p, p.start + at, b, rig::kMaxFrames);
        through(fx, b, rig::kMaxFrames);
        meter.push(b, rig::kMaxFrames);
    }
    Measure m;
    m.ok = true;
    m.aim = p.wanted;
    const double before = meter.integrated();
    if (before < -69) return m;                      // silence
    m.gain = std::clamp(p.wanted - before, -40.0, 12.0);
    const float ceiling = dbToGain(static_cast<float>(m_ceiling));
    double lastGain = 0, lastLufs = 0;
    // The peaks once and for all, for a gain of 1.
    std::vector<float> peaks(x.size() / 2);
    {
        PeakBetween left, right;
        for (size_t i = 0; i < peaks.size(); ++i) {
            if ((i & 0xFFFFF) == 0 && cancel && cancel->load()) return {};
            peaks[i] = std::max(left.run(x[2 * i]), right.run(x[2 * i + 1]));
        }
    }
    bool last = false;
    for (int pass = 0;; ++pass) {
        Limiter limiter;
        LoudnessMeter loud;
        PeakBetween left, right;                     // at the end only
        const float g = dbToGain(static_cast<float>(m.gain));
        float most = 1, peak = 0, o[256];
        for (size_t i = 0; i + 256 <= x.size(); i += 256) {
            if (cancel && (i & 0xFFFF) == 0 && cancel->load()) return {};
            for (size_t k = 0; k < 256; k += 2) {
                o[k] = x[i + k] * g;
                o[k + 1] = x[i + k + 1] * g;
                most = std::min(most, limiter.run(o[k], o[k + 1], ceiling, peaks[(i + k) / 2] * g));
                if (last) peak = std::max({peak, left.run(o[k]), right.run(o[k + 1])});
            }
            loud.push(o, 128);
        }
        if (last) { m.peak = 20 * std::log10(peak + 1e-9); break; }
        m.lufs = loud.integrated();
        m.limited = -20 * std::log10(most + 1e-9);
        const double off = p.wanted - m.lufs;
        if (std::fabs(off) < .06 || (off > 0 && m.gain >= 12) || pass == 5) { last = true; continue; }
        // How much a dB more gives, once the limiter works: from the two last tries.
        const double slope = pass && std::fabs(m.gain - lastGain) > .02 ? std::clamp((m.lufs - lastLufs) / (m.gain - lastGain), .2, 1.2) : 1;
        lastGain = m.gain;
        lastLufs = m.lufs;
        m.gain = std::clamp(m.gain + off / slope, -40.0, 12.0);
    }
    return m;
}

bool Mastered::run(const std::function<bool(const float*, int, int64_t)>& sink, std::atomic<double>* progress, const std::atomic<bool>* cancel) const {
    const Chain fx = chain();
    const int64_t late = heldBack(fx) + Limiter::kLatency;
    Limiter limiter;
    const float ceiling = dbToGain(static_cast<float>(m_ceiling));
    // The same gains as on the desk: held through each song, a straight line between them.
    Curve gain;
    for (size_t i = 0; i < m_songs.size(); ++i) {
        const Piece& p = m_songs[i];
        int64_t from = p.start, to = p.start + p.wave->frames;
        if (i && p.start <= m_songs[i - 1].start + m_songs[i - 1].wave->frames) from = m_songs[i - 1].start + m_songs[i - 1].wave->frames + 1;
        if (i + 1 < m_songs.size()) to = std::min(to, m_songs[i + 1].start);
        if (from > to) from = to;
        gain.points.push_back({from, static_cast<float>(p.gain)});
        gain.points.push_back({to, static_cast<float>(p.gain)});
    }
    const int64_t held = heldBack(fx);
    float g = dbToGain(gain.value(0));
    std::vector<float> wait;                         // what comes out LATE frames after it went in
    for (int64_t at = 0; at < m_length + late; at += rig::kMaxFrames) {
        if (cancel && cancel->load()) return false;
        float x[2 * rig::kMaxFrames]{};
        for (const Piece& p : m_songs) if (p.start < at + rig::kMaxFrames && p.start + p.wave->frames > at) read(p, at, x, rig::kMaxFrames);
        through(fx, x, rig::kMaxFrames);
        const float to = dbToGain(gain.value(at - held));
        for (int i = 0; i < rig::kMaxFrames; ++i) {
            g += .003f * (to - g);
            x[2 * i] *= g;
            x[2 * i + 1] *= g;
            limiter.run(x[2 * i], x[2 * i + 1], ceiling);
        }
        const int64_t from = std::max(at, late), end = std::min<int64_t>(at + rig::kMaxFrames, m_length + late);
        if (end > from && !sink(x + 2 * (from - at), static_cast<int>(end - from), from - late)) return false;
        if (progress && (at & 0x3FFFF) == 0) progress->store(static_cast<double>(at) / static_cast<double>(m_length + late));
    }
    return true;
}

double loudnessOf(const Wave& w) {
    LoudnessMeter m;
    float b[2 * 1024];
    for (int64_t at = 0; at < w.frames; at += 1024) {
        const int n = static_cast<int>(std::min<int64_t>(1024, w.frames - at));
        for (int i = 0; i < n; ++i) { b[2 * i] = w.at(at + i, 0); b[2 * i + 1] = w.at(at + i, 1); }
        m.push(b, static_cast<size_t>(n));
    }
    return m.integrated();
}

std::vector<float> spectrum(const Wave& w, double lufs) {
    constexpr int N = 8192;
    std::vector<double> power(kSpectrum, 0.0);
    std::vector<std::complex<double>> a(N);
    const int64_t pieces = std::clamp<int64_t>(w.frames / N, 1, 160), step = std::max<int64_t>(1, (w.frames - N) / pieces);
    for (int64_t k = 0; k < pieces; ++k) {
        for (int i = 0; i < N; ++i) {
            const int64_t f = k * step + i;
            a[static_cast<size_t>(i)] = f < w.frames ? (w.at(f, 0) + w.at(f, 1)) * .5 * (.5 - .5 * std::cos(2 * rig::kPi * i / N)) : 0.0;
        }
        for (unsigned i = 1, j = 0; i < N; ++i) { unsigned bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(a[i], a[j]); }
        for (unsigned len = 2; len <= N; len <<= 1) {
            const std::complex<double> r = std::polar(1.0, -2 * rig::kPi / len);
            for (unsigned i = 0; i < N; i += len) {
                std::complex<double> t(1, 0);
                for (unsigned q = 0; q < len / 2; ++q, t *= r) { const auto u = a[i + q], v = a[i + q + len / 2] * t; a[i + q] = u + v; a[i + q + len / 2] = u - v; }
            }
        }
        for (int b = 0; b < kSpectrum; ++b) {
            const double lo = 20 * std::pow(2, b / 3.0), hi = 20 * std::pow(2, (b + 1) / 3.0);
            const int i0 = std::max(1, static_cast<int>(std::floor(lo * N / kRate))), i1 = std::max(i0 + 1, std::min(N / 2, static_cast<int>(std::floor(hi * N / kRate))));
            for (int i = i0; i < i1 && i < N / 2; ++i) power[static_cast<size_t>(b)] += std::norm(a[static_cast<size_t>(i)]) * ((hi - lo) * N / kRate) / (i1 - i0);
        }
    }
    std::vector<float> out;
    for (double p : power) out.push_back(static_cast<float>(10 * std::log10(p / static_cast<double>(pieces) * 16 / (double(N) * N) / 1.5 + 1e-14) + Album::kInto - lufs));
    return out;
}

} // namespace rt::arrange
