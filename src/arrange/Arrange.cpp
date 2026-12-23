// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/Arrange.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "rig/Block.h"
#include "rig/Dsp.h"

namespace rt::arrange {

using rig::Biquad;
using rig::dbToGain;

struct Channel {
    Biquad f[2][3];
    rig::Envelope env;
    float gain = -1, pan = 0;
    Channel() { env.set(8, 140, kRate); }
};

struct Arrange::Plan {
    struct Lane { std::vector<Clip> clips; std::shared_ptr<Strip> strip; std::shared_ptr<Channel> channel; int64_t hushFrom = 0, hushTo = 0; };
    std::vector<Lane> lanes;
    Plan* next = nullptr;
};

namespace {

std::unique_ptr<rig::Block> block(const char* id, std::initializer_list<std::pair<const char*, float>> knobs) {
    const rig::Spec* s = rig::findSpec(id);
    auto b = s->make(*s);
    for (const auto& [k, v] : knobs) b->setValue(static_cast<size_t>(b->indexOf(k)), v);
    b->prepare(kRate);
    return b;
}

// Look-ahead limiter: the gain is lowest over the next 1.5 ms, then averaged over as long: never over the ceiling.
struct Limiter {
    static constexpr int N = 72;
    float delay[2][N]{}, need[N]{}, low[N]{};
    int i = 0;
    double sum = N;
    float held = 1;
    Limiter() { std::fill_n(need, N, 1.0f); std::fill_n(low, N, 1.0f); }
    float run(float& l, float& r, float ceiling) {
        const float peak = std::max(std::fabs(l), std::fabs(r));
        need[i] = peak > ceiling ? ceiling / peak : 1.0f;
        float m = 1;
        for (float v : need) m = std::min(m, v);
        held = std::min(m, held + (1 - held) * .00025f);   // comes back in about 80 ms
        sum += held - low[i];
        low[i] = held;
        const float g = static_cast<float>(sum / N);
        std::swap(l, delay[0][i]);
        std::swap(r, delay[1][i]);
        l *= g;
        r *= g;
        i = (i + 1) % N;
        if (i == 0) { sum = 0; for (float v : low) sum += v; }   // no drift
        return g;
    }
};

// Loudness as ITU-R BS.1770-4 measures it (K weighting at 48 kHz).
struct KWeight {
    Biquad a[2], b[2];
    KWeight() {
        for (int c = 0; c < 2; ++c) {
            a[c].b0 = 1.53512485958697; a[c].b1 = -2.69169618940638; a[c].b2 = 1.19839281085285; a[c].a1 = -1.69065929318241; a[c].a2 = 0.73248077421585;
            b[c].b0 = 1; b[c].b1 = -2; b[c].b2 = 1; b[c].a1 = -1.99004745483398; b[c].a2 = 0.99007225036621;
        }
    }
    double run(float l, float r) { const double x = b[0].run(a[0].run(l)), y = b[1].run(a[1].run(r)); return x * x + y * y; }
};
double toLufs(double power) { return power > 1e-12 ? -.691 + 10 * std::log10(power) : -120; }

} // namespace

// The desk itself: the state of its filters and effects. One plays live, others are made to write files.
class Mixdown {
public:
    Mixdown() : m_reverb(block("reverb", {{"decay", 5}, {"size", 5}, {"tone", 6.5f}, {"mix", 100}, {"predelay", 18}})), m_delay(block("delay", {{"mix", 100}, {"feedback", 34}, {"tone", 5}, {"pingpong", 60}})),
                m_glue(block("comp", {{"attack", 25}, {"release", 180}, {"ratio", 2}})) {}

    // AT: the place on the timeline, or -1 when stopped (the echoes die away).
    void run(const Arrange::Plan& plan, const Master& master, int64_t at, const float* gate, float* out, int n) {
        float reverb[2 * rig::kMaxFrames]{}, delay[2 * rig::kMaxFrames]{}, bus[2 * rig::kMaxFrames]{}, x[2 * rig::kMaxFrames], y[2 * rig::kMaxFrames];
        bool solo = false;
        for (const auto& l : plan.lanes) solo = solo || l.strip->solo.load(std::memory_order_relaxed);
        for (const auto& l : plan.lanes) {
            std::fill_n(x, 2 * n, 0.0f);
            if (at >= 0)
                for (const Clip& c : l.clips) {
                    if (c.start >= at + n || c.end() <= at) continue;
                    const float g = dbToGain(c.gainDb);
                    for (int i = static_cast<int>(std::max<int64_t>(0, c.start - at)), e = static_cast<int>(std::min<int64_t>(n, c.end() - at)); i < e; ++i) {
                        const int64_t t = at + i - c.start, w = c.from + t, left = c.length - 1 - t;
                        if (w < 0 || w >= c.wave->frames) continue;
                        // A few samples of slope at both ends, at least: no click where a clip is cut.
                        float f = g * std::min(1.0f, std::min(static_cast<float>(t + 1) / static_cast<float>(std::max<int64_t>(96, c.fadeIn)), static_cast<float>(left + 1) / static_cast<float>(std::max<int64_t>(96, c.fadeOut)))) * gate[i];
                        // Recorded again: it goes quiet within a hundred samples.
                        if (const int64_t h = at + i; h >= l.hushFrom && h < l.hushTo) f *= std::max({0.0f, 1 - static_cast<float>(h - l.hushFrom) / 96, 1 - static_cast<float>(l.hushTo - h) / 96});
                        x[2 * i] += c.wave->at(w, 0) * f;
                        x[2 * i + 1] += c.wave->at(w, 1) * f;
                    }
                }
            channel(l, solo, x, y, bus, reverb, delay, n);
        }
        const float* in[1] = {reverb};
        m_reverb->process(in, y, n);
        for (int i = 0; i < 2 * n; ++i) bus[i] += y[i] - reverb[i];   // the blocks give the dry sound too: taken off
        m_delay->setValue(0, master.knob[Master::DelayTime].load());
        in[0] = delay;
        m_delay->process(in, y, n);
        for (int i = 0; i < 2 * n; ++i) bus[i] += y[i] - delay[i];
        // Master.
        for (int c = 0; c < 2; ++c) {
            m_low[c].shelf(false, 110, master.knob[Master::Low].load(), kRate);
            m_high[c].shelf(true, 7000, master.knob[Master::High].load(), kRate);
        }
        const float glue = master.knob[Master::Glue].load();
        m_glue->setValue(0, -8 - 1.6f * glue);
        m_glue->setValue(1, 1 + .22f * glue);
        m_glue->setValue(5, .28f * glue);
        for (int i = 0; i < 2 * n; ++i) bus[i] = m_high[i & 1].run(m_low[i & 1].run(bus[i]));
        in[0] = bus;
        m_glue->process(in, out, n);
        const float drive = dbToGain(master.knob[Master::Loudness].load()), volume = dbToGain(master.knob[Master::Volume].load());
        reduction = 1;
        for (int i = 0; i < n; ++i) {
            m_drive += .002f * (drive - m_drive);
            m_volume += .002f * (volume - m_volume);
            out[2 * i] *= m_drive * m_volume;
            out[2 * i + 1] *= m_drive * m_volume;
            reduction = std::min(reduction, m_limiter.run(out[2 * i], out[2 * i + 1], .891f));   // -1 dB
        }
    }
    float reduction = 1;

    // Short-term loudness (3 s), for the meter.
    double shortTerm(const float* x, int n) {
        for (int i = 0; i < n; ++i) {
            m_sum += m_k.run(x[2 * i], x[2 * i + 1]);
            if (++m_count == kRate / 10) { m_tenths[m_tenth++ % 30] = m_sum / m_count; m_sum = 0; m_count = 0; }
        }
        double s = 0;
        for (double t : m_tenths) s += t;
        return toLufs(s / 30);
    }

private:
    KWeight m_k;
    double m_tenths[30]{}, m_sum = 0;
    unsigned m_tenth = 0;
    int m_count = 0;

    void channel(const Arrange::Plan::Lane& l, bool solo, const float* x, float* y, float* bus, float* reverb, float* delay, int n) {
        Channel& ch = *l.channel;
        Strip& s = *l.strip;
        float k[Strip::KnobCount];
        for (int i = 0; i < Strip::KnobCount; ++i) k[i] = s.knob[i].load(std::memory_order_relaxed);
        for (auto& f : ch.f) {
            f[0].shelf(false, 140, k[Strip::Low], kRate);
            f[1].peak(900, .75, k[Strip::Mid], kRate);
            f[2].shelf(true, 5200, k[Strip::High], kRate);
        }
        const bool heard = !s.mute.load(std::memory_order_relaxed) && (!solo || s.solo.load(std::memory_order_relaxed));
        const float gain = heard && k[Strip::Volume] > Strip::kMin[Strip::Volume] ? dbToGain(k[Strip::Volume]) : 0.0f;
        const float threshold = -10 - 2.4f * k[Strip::Comp], slope = k[Strip::Comp] > 0 ? 1 - 1 / (1.5f + .45f * k[Strip::Comp]) : 0, make = dbToGain(k[Strip::Comp] * .9f);
        if (ch.gain < 0) { ch.gain = gain; ch.pan = k[Strip::Pan]; }
        const float rv = k[Strip::Reverb] * k[Strip::Reverb] / 10000, dl = k[Strip::Delay] * k[Strip::Delay] / 10000;
        float pl = 0, pr = 0;
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < 2; ++c) { float v = x[2 * i + c]; for (auto& f : ch.f[c]) v = f.run(v); y[2 * i + c] = v; }
            const float e = ch.env.run(std::max(std::fabs(y[2 * i]), std::fabs(y[2 * i + 1])));
            const float over = 20 * std::log10(e + 1e-6f) - threshold;
            const float g = (slope > 0 && over > 0 ? dbToGain(-over * slope) : 1.0f) * make;
            ch.gain += .003f * (gain - ch.gain);
            ch.pan += .003f * (k[Strip::Pan] - ch.pan);
            const float a = (ch.pan / 100 + 1) * static_cast<float>(rig::kPi) / 4, w = g * ch.gain * 1.41421356f;
            const float L = y[2 * i] * w * std::cos(a), R = y[2 * i + 1] * w * std::sin(a);
            pl = std::max(pl, std::fabs(L));
            pr = std::max(pr, std::fabs(R));
            bus[2 * i] += L; bus[2 * i + 1] += R;
            reverb[2 * i] += L * rv; reverb[2 * i + 1] += R * rv;
            delay[2 * i] += L * dl; delay[2 * i + 1] += R * dl;
        }
        if (pl > s.peakL.load(std::memory_order_relaxed)) s.peakL.store(pl, std::memory_order_relaxed);
        if (pr > s.peakR.load(std::memory_order_relaxed)) s.peakR.store(pr, std::memory_order_relaxed);
    }
    std::unique_ptr<rig::Block> m_reverb, m_delay, m_glue;
    Biquad m_low[2], m_high[2];
    Limiter m_limiter;
    float m_drive = 1, m_volume = 1;
};

Arrange::Arrange() : m_live(std::make_unique<Mixdown>()) { publish(); }

Arrange::~Arrange() {
    delete m_pending.exchange(nullptr);
    for (Plan* p = m_retired.exchange(nullptr); p;) { Plan* n = p->next; delete p; p = n; }
    delete m_plan;
}

static void inOrder(Track& t);

Track* Arrange::find(int id) {
    for (Track& t : m_tracks) if (t.id == id) return &t;
    return nullptr;
}

// B begins where A ends, in the same sound: heard as if it had not been cut.
static bool follows(const Clip& a, const Clip& b) {
    return a.wave == b.wave && a.end() == b.start && a.from + a.length == b.from && a.gainDb == b.gainDb && !a.fadeOut && !b.fadeIn;
}

// Clips that touch: joined again when they are one sound cut in two, else a crossfade of 10 ms over the join, with what
// each has on the other side of it. From one take to another there is neither a click nor a hole.
static std::vector<Clip> smooth(const std::vector<Clip>& in) {
    std::vector<Clip> out;
    for (const Clip& c : in) {
        if (!out.empty() && follows(out.back(), c)) { out.back().length += c.length; out.back().fadeOut = c.fadeOut; }
        else out.push_back(c);
    }
    constexpr int64_t kHalf = 240;
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        Clip &a = out[i], &b = out[i + 1];
        if (a.end() != b.start || a.fadeOut || b.fadeIn || a.length < 4 * kHalf || b.length < 4 * kHalf) continue;
        const int64_t after = std::clamp<int64_t>(a.wave->frames - a.from - a.length, 0, kHalf), before = std::clamp<int64_t>(b.from, 0, kHalf);
        a.length += after;
        b.start -= before;
        b.from -= before;
        b.length += before;
        a.fadeOut = b.fadeIn = after + before;
    }
    return out;
}

std::unique_ptr<Arrange::Plan> Arrange::makePlan() const {
    auto p = std::make_unique<Plan>();
    for (const Track& t : m_tracks) {
        const bool hush = m_hushTrack && t.id == m_hushTrack;
        p->lanes.push_back({smooth(t.clips), t.strip, t.live, hush ? m_hushFrom : 0, hush ? m_hushTo : 0});
    }
    return p;
}

void Arrange::beginRecording(int track, int64_t from, int64_t to) {
    m_hushTrack = track;
    m_hushFrom = from;
    m_hushTo = to;
    m_recording.store(true);
    publish();
}
void Arrange::endRecording() {
    m_hushTrack = 0;
    m_recording.store(false);
    publish();
}

const Take* Arrange::take(int id) const {
    for (const Take& t : m_takes) if (t.id == id) return &t;
    return nullptr;
}
const Take* Arrange::takeOf(const Clip& c) const {
    for (const Take& t : m_takes) if (t.file == c.wave->path) return &t;
    return nullptr;
}

int Arrange::addTake(Take t, std::shared_ptr<const Wave> wave) {
    t.id = m_next++;
    if (t.number < 1) {
        t.number = 1;
        for (const Take& o : m_takes) if (o.source == t.source) t.number = std::max(t.number, o.number + 1);
    }
    if (wave) {
        t.frames = wave->frames;
        t.peaks = std::make_shared<const std::vector<float>>(wave->peaks);
        t.wave = wave;
    }
    m_takes.push_back(std::move(t));
    return m_takes.back().id;
}
void Arrange::changeTake(const Take& n) { for (Take& t : m_takes) if (t.id == n.id) t = n; }
void Arrange::removeTake(int id) { std::erase_if(m_takes, [id](const Take& t) { return t.id == id; }); }

std::shared_ptr<const Wave> Arrange::waveOf(int id, std::string& error) {
    for (Take& t : m_takes) if (t.id == id) {
        auto w = t.wave.lock();
        if (!w) for (const Track& k : m_tracks) for (const Clip& c : k.clips) if (c.wave->path == t.file) w = c.wave;
        if (!w) w = Wave::load(t.file, error);
        if (!w) return nullptr;
        t.wave = w;
        t.frames = w->frames;
        if (!t.peaks) t.peaks = std::make_shared<const std::vector<float>>(w->peaks);
        return w;
    }
    error = "no such take";
    return nullptr;
}

void Arrange::carve(int track, int64_t from, int64_t to) {
    Track* t = find(track);
    if (!t || to <= from) return;
    std::vector<Clip> kept;
    for (const Clip& c : t->clips) {
        if (c.end() <= from || c.start >= to) { kept.push_back(c); continue; }
        if (c.start < from) {
            Clip a = c;
            a.length = from - c.start;
            a.fadeOut = 0;
            a.fadeIn = std::min(a.fadeIn, a.length);
            kept.push_back(a);
        }
        if (c.end() > to) {
            Clip b = c;
            if (c.start < from) b.id = m_next++;
            b.from += to - c.start;
            b.length = c.end() - to;
            b.start = to;
            b.fadeIn = 0;
            b.fadeOut = std::min(b.fadeOut, b.length);
            kept.push_back(b);
        }
    }
    t->clips = std::move(kept);
    publish();
}

bool Arrange::useTake(int track, int id, int64_t from, int64_t to, std::string& error, int64_t shift) {
    const Take* k = take(id);
    if (!k || k->at == Take::kNowhere || !find(track)) { error = "no such take"; return false; }
    const int64_t at = k->at + shift;
    from = std::max<int64_t>({0, from, at});
    if (to <= from || at + k->frames <= from) { error = "the take has nothing there"; return false; }
    const auto wave = waveOf(id, error);
    if (!wave) return false;
    to = std::min(to, at + wave->frames);
    if (to <= from) { error = "the take has nothing there"; return false; }
    carve(track, from, to);
    Track* t = find(track);
    Clip c;
    c.id = m_next++;
    c.wave = wave;
    c.start = from;
    c.from = from - at;
    c.length = to - from;
    t->clips.push_back(c);
    inOrder(*t);
    // Next to the same take: one clip again.
    for (size_t i = 0; i + 1 < t->clips.size();) {
        Clip &a = t->clips[i], &b = t->clips[i + 1];
        if (follows(a, b) && (a.id == c.id || b.id == c.id)) {
            if (b.id == c.id) c.id = a.id;
            a.length += b.length;
            a.fadeOut = b.fadeOut;
            t->clips.erase(t->clips.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        } else ++i;
    }
    publish();
    return true;
}

void Arrange::publish() {
    for (Plan* p = m_retired.exchange(nullptr, std::memory_order_acquire); p;) { Plan* n = p->next; delete p; p = n; }
    delete m_pending.exchange(makePlan().release(), std::memory_order_acq_rel);
}

int Arrange::addTrack(const std::string& name, Source source) {
    Track t;
    t.id = m_next++;
    t.name = name;
    t.source = source;
    t.strip = std::make_shared<Strip>();
    t.live = std::make_shared<Channel>();
    m_tracks.push_back(std::move(t));
    publish();
    return m_tracks.back().id;
}

void Arrange::removeTrack(int id) {
    std::erase_if(m_tracks, [id](const Track& t) { return t.id == id; });
    publish();
}
void Arrange::renameTrack(int id, const std::string& name) { if (Track* t = find(id)) t->name = name; }
void Arrange::moveTrack(int id, int delta) {
    for (size_t i = 0; i < m_tracks.size(); ++i) if (m_tracks[i].id == id) {
        const auto j = static_cast<size_t>(std::clamp<int>(static_cast<int>(i) + delta, 0, static_cast<int>(m_tracks.size()) - 1));
        std::swap(m_tracks[i], m_tracks[j]);
        break;
    }
    publish();
}

static void inOrder(Track& t) { std::stable_sort(t.clips.begin(), t.clips.end(), [](const Clip& a, const Clip& b) { return a.start < b.start; }); }

int Arrange::addClip(int track, std::shared_ptr<const Wave> wave, int64_t start) {
    Track* t = find(track);
    if (!t || !wave || wave->frames < 1) return 0;
    Clip c;
    c.id = m_next++;
    c.length = wave->frames;
    c.wave = std::move(wave);
    c.start = start;
    if (start < 0) { c.from = std::min(-start, c.length - 1); c.length -= c.from; c.start = 0; }   // recorded a little before zero
    t->clips.push_back(c);
    inOrder(*t);
    publish();
    return c.id;
}

int Arrange::trackFor(Source source, const std::string& name, int64_t start, int64_t length) {
    for (const Track& t : m_tracks)
        if (t.source == source && std::none_of(t.clips.begin(), t.clips.end(), [&](const Clip& c) { return c.start < start + length && c.end() > start; })) return t.id;
    int same = 0;
    for (const Track& t : m_tracks) same += t.source == source;
    return addTrack(same ? name + " " + std::to_string(same + 1) : name, source);
}

void Arrange::setClip(int track, const Clip& n) {
    Track* t = find(track);
    if (!t) return;
    for (Clip& c : t->clips) if (c.id == n.id) {
        c = n;
        c.from = std::clamp<int64_t>(c.from, 0, c.wave->frames - 1);
        c.length = std::clamp<int64_t>(c.length, 1, c.wave->frames - c.from);
        c.start = std::max<int64_t>(0, c.start);
        c.fadeIn = std::clamp<int64_t>(c.fadeIn, 0, c.length);
        c.fadeOut = std::clamp<int64_t>(c.fadeOut, 0, c.length - c.fadeIn);
        break;
    }
    inOrder(*t);
    publish();
}

int Arrange::splitClip(int track, int clip, int64_t at) {
    Track* t = find(track);
    if (!t) return 0;
    for (Clip& c : t->clips) if (c.id == clip && at > c.start && at < c.end()) {
        Clip b = c;
        b.id = m_next++;
        b.from += at - c.start;
        b.length = c.end() - at;
        b.start = at;
        b.fadeIn = 0;
        b.fadeOut = std::min(c.fadeOut, b.length);
        c.length = at - c.start;
        c.fadeOut = 0;
        c.fadeIn = std::min(c.fadeIn, c.length);
        t->clips.push_back(b);
        inOrder(*t);
        publish();
        return b.id;
    }
    return 0;
}

void Arrange::removeClip(int track, int clip) {
    if (Track* t = find(track)) std::erase_if(t->clips, [clip](const Clip& c) { return c.id == clip; });
    publish();
}

int Arrange::duplicateClip(int track, int clip) {
    Track* t = find(track);
    if (!t) return 0;
    for (const Clip& c : t->clips) if (c.id == clip) {
        Clip b = c;
        b.id = m_next++;
        b.start = c.end();
        t->clips.push_back(b);
        inOrder(*t);
        publish();
        return b.id;
    }
    return 0;
}

bool Arrange::moveClipTo(int fromTrack, int clip, int toTrack) {
    Track *a = find(fromTrack), *b = find(toTrack);
    if (!a || !b || a == b) return false;
    for (size_t i = 0; i < a->clips.size(); ++i) if (a->clips[i].id == clip) {
        b->clips.push_back(a->clips[i]);
        a->clips.erase(a->clips.begin() + static_cast<std::ptrdiff_t>(i));
        inOrder(*b);
        publish();
        return true;
    }
    return false;
}

void Arrange::clear() {
    stop();
    m_tracks.clear();
    m_takes.clear();
    m_partFrom = m_partTo = 0;
    m_undo.clear();
    m_redo.clear();
    for (int i = 0; i < Master::KnobCount; ++i) m_master.knob[i].store(Master::kDefault[i]);
    seek(0);
    publish();
}

int64_t Arrange::length() const {
    int64_t n = 0;
    for (const Track& t : m_tracks) for (const Clip& c : t.clips) n = std::max(n, c.end());
    return n;
}

void Arrange::remember() {
    m_undo.push_back(m_tracks);
    if (m_undo.size() > 100) m_undo.erase(m_undo.begin());
    m_redo.clear();
}
bool Arrange::undo() {
    if (m_undo.empty()) return false;
    m_redo.push_back(std::move(m_tracks));
    m_tracks = std::move(m_undo.back());
    m_undo.pop_back();
    publish();
    return true;
}
bool Arrange::redo() {
    if (m_redo.empty()) return false;
    m_undo.push_back(std::move(m_tracks));
    m_tracks = std::move(m_redo.back());
    m_redo.pop_back();
    publish();
    return true;
}

void Arrange::play() { m_wanted.store(true); }
void Arrange::stop() { m_wanted.store(false); }
void Arrange::seek(int64_t f) { f = std::max<int64_t>(0, f); m_seek.store(f); m_shown.store(f); }
void Arrange::setCycle(bool on, int64_t from, int64_t to) { m_cycleFrom.store(from); m_cycleTo.store(to); m_cycle.store(on && to > from + kRate / 10); }
void Arrange::setClick(bool on, double bpm, int beats) { m_bpm.store(std::clamp(bpm, 20.0, 400.0)); m_beats.store(std::max(1, beats)); m_clickOn.store(on); }

void Arrange::render(float* out, unsigned frames) {
    if (Plan* p = m_pending.exchange(nullptr, std::memory_order_acq_rel)) {
        if (m_plan) {
            Plan* head = m_retired.load(std::memory_order_relaxed);
            do m_plan->next = head;
            while (!m_retired.compare_exchange_weak(head, m_plan, std::memory_order_release, std::memory_order_relaxed));
        }
        m_plan = p;
    }
    float gate[rig::kMaxFrames];
    for (unsigned done = 0; done < frames;) {
        const int n = static_cast<int>(std::min<unsigned>(rig::kMaxFrames, frames - done));
        const bool wanted = m_wanted.load(std::memory_order_relaxed);
        // A jump waits for the sound to have faded; the end of the cycle is a jump.
        if (m_gate <= 0) {
            const int64_t s = m_seek.exchange(-1);
            if (s >= 0) m_at = s;
        }
        const bool jumping = m_seek.load(std::memory_order_relaxed) >= 0;
        if (wanted && !jumping && m_cycle.load(std::memory_order_relaxed) && !m_recording.load(std::memory_order_relaxed) && m_at + 240 >= m_cycleTo.load() && m_at < m_cycleTo.load() + n) {
            int64_t none = -1;
            m_seek.compare_exchange_strong(none, m_cycleFrom.load());
        }
        for (int i = 0; i < n; ++i) { m_gate = std::clamp(m_gate + (wanted && !jumping ? .005f : -.005f), 0.0f, 1.0f); gate[i] = m_gate; }
        const bool running = wanted || gate[0] > 0 || m_gate > 0;
        m_tail = running ? kRate * 8 : std::max(0, m_tail - n);
        float* o = out + 2 * done;
        if ((!running && m_tail == 0) || m_plan->lanes.empty()) std::fill_n(o, 2 * n, 0.0f);
        else {
            m_live->run(*m_plan, m_master, running ? m_at : -1, gate, o, n);
            m_master.loudness.store(static_cast<float>(m_live->shortTerm(o, n)), std::memory_order_relaxed);
            m_master.reduction.store(20 * std::log10(m_live->reduction + 1e-6f), std::memory_order_relaxed);
        }
        float pl = 0, pr = 0;
        for (int i = 0; i < n; ++i) { pl = std::max(pl, std::fabs(o[2 * i])); pr = std::max(pr, std::fabs(o[2 * i + 1])); }
        if (pl > m_master.peakL.load(std::memory_order_relaxed)) m_master.peakL.store(pl, std::memory_order_relaxed);
        if (pr > m_master.peakR.load(std::memory_order_relaxed)) m_master.peakR.store(pr, std::memory_order_relaxed);
        if (running) {
            if (m_clickOn.load(std::memory_order_relaxed) && wanted) {
                const double beat = kRate * 60.0 / m_bpm.load(std::memory_order_relaxed);
                for (int i = 0; i < n; ++i) {
                    const int64_t t = m_at + i;
                    const auto b = static_cast<int64_t>(static_cast<double>(t) / beat);
                    const double in = static_cast<double>(t) - static_cast<double>(b) * beat;
                    if (in > 2400) continue;
                    const bool first = b % m_beats.load(std::memory_order_relaxed) == 0;
                    const float v = gate[i] * .28f * static_cast<float>(std::exp(-in / 420) * std::sin(2 * rig::kPi * (first ? 1760 : 1175) * in / kRate));
                    o[2 * i] += v;
                    o[2 * i + 1] += v;
                }
            }
            m_at += n;
            if (!jumping) m_shown.store(m_at, std::memory_order_relaxed);
        }
        done += static_cast<unsigned>(n);
    }
}

double Arrange::loudness(const std::vector<float>& x) {
    KWeight k;
    std::vector<double> tenth;   // power of each 100 ms
    double sum = 0;
    size_t i = 0;
    for (; i + 1 < x.size(); i += 2) {
        sum += k.run(x[i], x[i + 1]);
        if ((i / 2 + 1) % (kRate / 10) == 0) { tenth.push_back(sum / (kRate / 10)); sum = 0; }
    }
    std::vector<double> blocks;
    for (size_t b = 0; b + 4 <= tenth.size(); ++b) blocks.push_back((tenth[b] + tenth[b + 1] + tenth[b + 2] + tenth[b + 3]) / 4);
    const auto mean = [&](double gate) { double s = 0; int n = 0; for (double b : blocks) if (toLufs(b) > gate) { s += b; ++n; } return n ? s / n : 0.0; };
    const double first = mean(-70);
    return first > 0 ? toLufs(mean(toLufs(first) - 10)) : -120;
}

std::vector<float> Arrange::mixdown(double lufs, double& measured, std::atomic<double>* progress, const std::atomic<bool>* cancel) const {
    const auto plan = makePlan();
    Master m;
    for (int i = 0; i < Master::KnobCount; ++i) m.knob[i].store(m_master.knob[i].load());
    const int64_t end = length();
    std::vector<float> out;
    float gate[rig::kMaxFrames];
    std::fill_n(gate, rig::kMaxFrames, 1.0f);
    const int passes = lufs != 0 ? 4 : 1;
    if (lufs != 0) m.knob[Master::Volume].store(0);   // the loudness asked for decides
    for (int pass = 0; pass < passes; ++pass) {
        Mixdown desk;
        for (auto& l : plan->lanes) l.channel = std::make_shared<Channel>();   // not those being played
        out.clear();
        float o[2 * rig::kMaxFrames];
        const int64_t most = end + kRate * 10;
        int quiet = 0;
        for (int64_t at = 0; at < most; at += rig::kMaxFrames) {
            if (cancel && cancel->load()) return {};
            desk.run(*plan, m, at < end ? at : -1, gate, o, rig::kMaxFrames);
            out.insert(out.end(), o, o + 2 * rig::kMaxFrames);
            if (progress && (at & 0xFFFF) == 0) progress->store((pass + static_cast<double>(at) / static_cast<double>(most)) / passes);
            float p = 0;
            for (float v : o) p = std::max(p, std::fabs(v));
            quiet = at >= end && p < .0001f ? quiet + 1 : 0;   // the echoes have died away
            if (quiet > 40) break;
        }
        measured = loudness(out);
        if (lufs == 0 || std::fabs(measured - lufs) < .2 || measured < -69) break;
        m.knob[Master::Loudness].store(static_cast<float>(std::clamp(m.knob[Master::Loudness].load() + (lufs - measured) * 1.1, -30.0, 30.0)));
    }
    if (progress) progress->store(1);
    return out;
}

} // namespace rt::arrange
