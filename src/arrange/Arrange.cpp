// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/Arrange.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "arrange/Loudness.h"
#include "rig/Block.h"
#include "rig/Dsp.h"
#include "rig/Eq.h"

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
    // What the tracks of a group give, and what they send to the reverb and the echo.
    struct Sum { float x[2 * rig::kMaxFrames], reverb[2 * rig::kMaxFrames], delay[2 * rig::kMaxFrames]; };
    struct Lane { std::vector<Clip> clips; std::shared_ptr<Strip> strip; std::shared_ptr<Channel> channel; int64_t hushFrom = 0, hushTo = 0;
        int id = 0;
        std::vector<Fx> fx;
        std::vector<Curve> curves;
        std::unique_ptr<Sum> sum;          // a group
        int into = -1;                     // the lane of its group
        int64_t ahead = 0;                 // read that much earlier: its effects (and its group's) hold the sound back
    };
    std::vector<Lane> lanes;               // the groups last
    Plan* next = nullptr;
};

namespace {

constexpr int64_t kStopped = INT64_MIN;

std::unique_ptr<rig::Block> block(const char* id, std::initializer_list<std::pair<const char*, float>> knobs) {
    const rig::Spec* s = rig::findSpec(id);
    auto b = s->make(*s);
    for (const auto& [k, v] : knobs) b->setValue(static_cast<size_t>(b->indexOf(k)), v);
    b->prepare(kRate);
    return b;
}

} // namespace

// The desk itself: the state of its filters and effects. One plays live, others are made to write files.
class Mixdown {
public:
    Mixdown() : m_reverb(block("reverb", {{"decay", 5}, {"size", 5}, {"tone", 6.5f}, {"mix", 100}, {"predelay", 18}})), m_delay(block("delay", {{"mix", 100}, {"feedback", 34}, {"tone", 5}, {"pingpong", 60}})),
                m_glue(block("comp", {{"attack", 25}, {"release", 180}, {"ratio", 2}})) {}

    // AT: the place on the timeline, or kStopped (the echoes die away). UPTO: how much of the master.
    void run(const Arrange::Plan& plan, const Master& master, int64_t at, const float* gate, float* out, int n, Arrange::Upto upto = Arrange::Upto::All) {
        float reverb[2 * rig::kMaxFrames]{}, delay[2 * rig::kMaxFrames]{}, bus[2 * rig::kMaxFrames]{}, x[2 * rig::kMaxFrames], y[2 * rig::kMaxFrames];
        bool solo = false;
        for (const auto& l : plan.lanes) solo = solo || l.strip->solo.load(std::memory_order_relaxed);
        const auto alone = [](const Arrange::Plan::Lane& l) { return l.strip->solo.load(std::memory_order_relaxed); };
        for (const auto& l : plan.lanes) if (l.sum) std::memset(static_cast<void*>(l.sum.get()), 0, sizeof *l.sum);
        for (size_t k = 0; k < plan.lanes.size(); ++k) {
            const auto& l = plan.lanes[k];
            // Alone: itself, through its group; a group with all its tracks.
            bool heard = !l.strip->mute.load(std::memory_order_relaxed);
            if (solo && !alone(l)) {
                bool family = l.into >= 0 && alone(plan.lanes[static_cast<size_t>(l.into)]);
                if (l.sum) for (const auto& o : plan.lanes) family = family || (o.into == static_cast<int>(k) && alone(o));
                heard = heard && family;
            }
            if (at != kStopped)
                for (const Curve& c : l.curves) {
                    const float v = c.value(std::max<int64_t>(0, at));
                    const uint64_t bit = uint64_t{1} << c.param;
                    if (c.fx == 0) { if (!(l.strip->held.load(std::memory_order_relaxed) & bit)) l.strip->knob[c.param].store(v, std::memory_order_relaxed); }
                    else for (const Fx& f : l.fx) if (f.id == c.fx && !(f.live->held.load(std::memory_order_relaxed) & bit)) f.block->setValue(static_cast<size_t>(c.param), v);
                }
            if (l.sum) std::copy_n(l.sum->x, 2 * n, x);
            else std::fill_n(x, 2 * n, 0.0f);
            if (const int64_t from = at + l.ahead; at != kStopped)
                for (const Clip& c : l.clips) {
                    if (c.start >= from + n || c.end() <= from) continue;
                    const float g = dbToGain(c.gainDb);
                    for (int i = static_cast<int>(std::max<int64_t>(0, c.start - from)), e = static_cast<int>(std::min<int64_t>(n, c.end() - from)); i < e; ++i) {
                        const int64_t t = from + i - c.start, w = c.from + t, left = c.length - 1 - t;
                        if (w < 0 || w >= c.wave->frames) continue;
                        // A few samples of slope at both ends, at least: no click where a clip is cut.
                        float f = g * std::min(1.0f, std::min(static_cast<float>(t + 1) / static_cast<float>(std::max<int64_t>(96, c.fadeIn)), static_cast<float>(left + 1) / static_cast<float>(std::max<int64_t>(96, c.fadeOut)))) * gate[i];
                        // Recorded again: it goes quiet within a hundred samples.
                        if (const int64_t h = from + i; h >= l.hushFrom && h < l.hushTo) f *= std::max({0.0f, 1 - static_cast<float>(h - l.hushFrom) / 96, 1 - static_cast<float>(l.hushTo - h) / 96});
                        x[2 * i] += c.wave->at(w, 0) * f;
                        x[2 * i + 1] += c.wave->at(w, 1) * f;
                    }
                }
            // Its effects, one after the other. One that is off runs all the same: it comes back up to date.
            for (const Fx& f : l.fx) {
                const float* in[1] = {x};
                const float target = f.block->bypass.load(std::memory_order_relaxed) || l.strip->bare.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
                f.block->process(in, y, n);
                float& wet = f.live->wet;
                for (int i = 0; i < n; ++i) {
                    if (wet != target) wet += std::clamp(target - wet, -.004f, .004f);
                    for (int c = 0; c < 2; ++c) { const float v = x[2 * i + c] + (y[2 * i + c] - x[2 * i + c]) * wet; x[2 * i + c] = std::isfinite(v) ? v : 0.0f; }
                }
            }
            if (l.strip->watched.load(std::memory_order_relaxed)) {
                unsigned p = l.strip->scopeAt.load(std::memory_order_relaxed);
                for (int i = 0; i < n; ++i) l.strip->scope[p++ % Strip::kScope].store((x[2 * i] + x[2 * i + 1]) * .5f, std::memory_order_relaxed);
                l.strip->scopeAt.store(p, std::memory_order_release);
            }
            Arrange::Plan::Sum* into = l.into >= 0 ? plan.lanes[static_cast<size_t>(l.into)].sum.get() : nullptr;
            channel(l, heard, x, y, into ? into->x : bus, into ? into->reverb : reverb, into ? into->delay : delay, n);
        }
        const float* in[1] = {reverb};
        m_reverb->process(in, y, n);
        for (int i = 0; i < 2 * n; ++i) bus[i] += y[i] - reverb[i];   // the blocks give the dry sound too: taken off
        m_delay->setValue(0, master.knob[Master::DelayTime].load());
        in[0] = delay;
        m_delay->process(in, y, n);
        for (int i = 0; i < 2 * n; ++i) bus[i] += y[i] - delay[i];
        if (upto == Arrange::Upto::Tracks) { std::copy_n(bus, 2 * n, out); return; }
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
        const bool limit = upto == Arrange::Upto::All;
        const float ceiling = dbToGain(master.ceiling.load(std::memory_order_relaxed));
        const float drive = limit ? dbToGain(master.knob[Master::Loudness].load()) : 1.0f, volume = dbToGain(master.knob[Master::Volume].load());
        reduction = 1;
        for (int i = 0; i < n; ++i) {
            m_drive += .002f * (drive - m_drive);
            m_volume += .002f * (volume - m_volume);
            out[2 * i] *= m_drive * m_volume;
            out[2 * i + 1] *= m_drive * m_volume;
            if (limit) reduction = std::min(reduction, m_limiter.run(out[2 * i], out[2 * i + 1], ceiling));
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

    void channel(const Arrange::Plan::Lane& l, bool heard, const float* x, float* y, float* bus, float* reverb, float* delay, int n) {
        Channel& ch = *l.channel;
        Strip& s = *l.strip;
        float k[Strip::KnobCount];
        for (int i = 0; i < Strip::KnobCount; ++i) k[i] = s.knob[i].load(std::memory_order_relaxed);
        for (auto& f : ch.f) {
            f[0].shelf(false, 140, k[Strip::Low], kRate);
            f[1].peak(900, .75, k[Strip::Mid], kRate);
            f[2].shelf(true, 5200, k[Strip::High], kRate);
        }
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
            if (l.sum) {   // the reverb and the echo of its tracks go up and down with the group
                for (int c = 0; c < 2; ++c) { reverb[2 * i + c] += l.sum->reverb[2 * i + c] * ch.gain; delay[2 * i + c] += l.sum->delay[2 * i + c] * ch.gain; }
            }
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
    std::map<int, int> groups;
    const auto late = [](const Track& t) { int64_t n = 0; for (const Fx& f : t.fx) n += f.block->latency(); return n; };
    int plain = 0;
    for (const Track& t : m_tracks) plain += t.source != Source::Group;
    for (const Track& t : m_tracks) if (t.source == Source::Group) groups.emplace(t.id, plain + static_cast<int>(groups.size()));
    for (const bool group : {false, true})
        for (const Track& t : m_tracks) {
            if ((t.source == Source::Group) != group) continue;
            Plan::Lane l;
            l.id = t.id;
            l.clips = smooth(t.clips);
            l.strip = t.strip;
            l.channel = t.live;
            l.fx = t.fx;
            l.curves = t.curves;
            l.ahead = late(t);
            if (group) l.sum = std::make_unique<Plan::Sum>();
            else if (const auto g = groups.find(t.into); g != groups.end()) {
                l.into = g->second;
                for (const Track& o : m_tracks) if (o.id == t.into) l.ahead += late(o);
            }
            if (m_hushTrack && t.id == m_hushTrack) { l.hushFrom = m_hushFrom; l.hushTo = m_hushTo; }
            p->lanes.push_back(std::move(l));
        }
    return p;
}

std::unique_ptr<Arrange::Plan> Arrange::ownPlan(int only) const {
    auto p = makePlan();
    for (auto& l : p->lanes) {
        auto strip = std::make_shared<Strip>();
        for (int i = 0; i < Strip::KnobCount; ++i) strip->knob[i].store(l.strip->knob[i].load());
        strip->mute.store(l.strip->mute.load());
        strip->solo.store(only ? l.id == only : l.strip->solo.load());
        l.strip = std::move(strip);
        l.channel = std::make_shared<Channel>();
        for (Fx& f : l.fx) {
            f.block = rig::sameBlock(*f.block, kRate);
            f.live = std::make_shared<FxLive>();
            f.live->wet = f.block->bypass.load() ? 0.0f : 1.0f;
        }
    }
    return p;
}

float Curve::value(int64_t at) const {
    if (points.empty()) return 0;
    if (at <= points.front().at) return points.front().value;
    if (at >= points.back().at) return points.back().value;
    const auto b = std::upper_bound(points.begin(), points.end(), at, [](int64_t t, const Point& p) { return t < p.at; }), a = b - 1;
    return a->value + (b->value - a->value) * static_cast<float>(static_cast<double>(at - a->at) / static_cast<double>(b->at - a->at));
}

// ---------------------------------------------------------------- effects, groups, automation

int Arrange::addFx(int track, const std::string& id, int index) {
    Track* t = find(track);
    const rig::Spec* s = rig::findSpec(id);
    if (!t || !s || s->inputs != 1) return 0;
    Fx f;
    f.id = m_next++;
    f.block = s->make(*s);
    f.block->prepare(kRate);
    f.live = std::make_shared<FxLive>();
    t->fx.insert(index < 0 || index > static_cast<int>(t->fx.size()) ? t->fx.end() : t->fx.begin() + index, f);
    publish();
    return f.id;
}
void Arrange::removeFx(int track, int fx) {
    Track* t = find(track);
    if (!t) return;
    std::erase_if(t->fx, [fx](const Fx& f) { return f.id == fx; });
    std::erase_if(t->curves, [fx](const Curve& c) { return c.fx == fx; });
    publish();
}
void Arrange::moveFx(int track, int fx, int delta) {
    Track* t = find(track);
    if (!t) return;
    for (int i = 0; i < static_cast<int>(t->fx.size()); ++i) if (t->fx[static_cast<size_t>(i)].id == fx) {
        const int j = std::clamp(i + delta, 0, static_cast<int>(t->fx.size()) - 1);
        std::swap(t->fx[static_cast<size_t>(i)], t->fx[static_cast<size_t>(j)]);
        break;
    }
    publish();
}
bool Arrange::loadFx(int track, int fx, const std::string& path, std::string& error) {
    if (Track* t = find(track)) for (Fx& f : t->fx) if (f.id == fx) {
        // Another block in its place: this one may be playing.
        auto n = rig::sameBlock(*f.block, kRate);
        if (!n->load(path, error)) return false;
        n->prepare(kRate);
        f.block = std::move(n);
        publish();
        return true;
    }
    error = "no such effect";
    return false;
}
bool Arrange::setGroup(int track, int group) {
    Track *t = find(track), *g = group ? find(group) : nullptr;
    if (!t || t->source == Source::Group || (group && (!g || g->source != Source::Group))) return false;
    t->into = group;
    publish();
    return true;
}

bool Arrange::range(int track, int fx, int param, float& min, float& max) const {
    const Track* t = seen(track);
    if (!t || param < 0) return false;
    if (fx == 0) {
        if (param >= Strip::KnobCount) return false;
        min = Strip::kMin[param];
        max = Strip::kMax[param];
        return true;
    }
    for (const Fx& f : t->fx) if (f.id == fx && param < static_cast<int>(f.block->spec().params.size())) {
        min = f.block->spec().params[static_cast<size_t>(param)].min;
        max = f.block->spec().params[static_cast<size_t>(param)].max;
        return true;
    }
    return false;
}
float Arrange::knob(int track, int fx, int param) const {
    float a, b;
    if (!range(track, fx, param, a, b)) return 0;
    const Track* t = seen(track);
    if (fx == 0) return t->strip->knob[param].load();
    for (const Fx& f : t->fx) if (f.id == fx) return f.block->value(static_cast<size_t>(param));
    return 0;
}
void Arrange::setKnob(int track, int fx, int param, float v) {
    float a, b;
    if (!range(track, fx, param, a, b)) return;
    const Track* t = seen(track);
    if (fx == 0) t->strip->knob[param].store(std::clamp(v, a, b));
    else for (const Fx& f : t->fx) if (f.id == fx) f.block->setValue(static_cast<size_t>(param), v);
}
void Arrange::setCurve(int track, Curve c) {
    Track* t = find(track);
    float a, b;
    if (!t || !range(track, c.fx, c.param, a, b)) return;
    std::erase_if(t->curves, [&c](const Curve& o) { return o.fx == c.fx && o.param == c.param; });
    if (!c.points.empty()) {
        for (Point& p : c.points) { p.at = std::max<int64_t>(0, p.at); p.value = std::clamp(p.value, a, b); }
        std::stable_sort(c.points.begin(), c.points.end(), [](const Point& p, const Point& q) { return p.at < q.at; });
        if (!m_wanted.load()) setKnob(track, c.fx, c.param, c.value(position()));   // stopped: seen at the playhead
        t->curves.push_back(std::move(c));
    }
    publish();
}

void Arrange::moveCurves(int track, const std::vector<Curve>& before, int64_t from, int64_t to, int64_t by, bool copy) {
    Track* t = find(track);
    if (!t) return;
    const auto put = [](std::vector<Point>& p, int64_t at, float v) {
        p.insert(std::upper_bound(p.begin(), p.end(), at, [](int64_t f, const Point& q) { return f < q.at; }), Point{at, v});
    };
    for (const Curve& c : before) {
        const auto inside = [&](const Point& p) { return p.at >= from && p.at < to; };
        if (std::none_of(c.points.begin(), c.points.end(), inside)) continue;
        // Takes the points of [A, B) out; the rest of the curve does not move.
        const auto cut = [&put](Curve o, int64_t a, int64_t b) {
            const float left = o.value(a - 1), right = o.value(b);
            std::erase_if(o.points, [&](const Point& p) { return p.at >= a && p.at < b; });
            if (o.points.empty()) return o;
            if (o.points.front().at < a && std::fabs(o.value(a - 1) - left) > 1e-4f) put(o.points, a - 1, left);
            if (o.points.back().at >= b && std::fabs(o.value(b) - right) > 1e-4f) put(o.points, b, right);
            return o;
        };
        Curve piece;                                 // what goes with the clip, its ends included
        piece.points.push_back({from, c.value(from)});
        for (const Point& p : c.points) if (p.at > from && p.at < to) piece.points.push_back(p);
        piece.points.push_back({to - 1, c.value(to - 1)});
        Curve n = c;
        if (by != 0) {
            if (!copy) n = cut(n, from, to);
            const int64_t a = std::max<int64_t>(0, from + by), b = to + by;
            const bool had = !n.points.empty();
            const float left = had ? n.value(a - 1) : 0, right = had ? n.value(b) : 0;
            n = cut(n, a, b);
            // Whole on each side, then the piece.
            if (had && a > 0) { std::erase_if(n.points, [&](const Point& p) { return p.at == a - 1; }); put(n.points, a - 1, left); }
            if (had) { std::erase_if(n.points, [&](const Point& p) { return p.at == b; }); put(n.points, b, right); }
            for (const Point& p : piece.points) if (p.at + by >= 0) put(n.points, p.at + by, p.value);
            // Points that say nothing: on the line between their neighbours.
            for (size_t i = 1; i + 1 < n.points.size();) {
                const Point &p = n.points[i - 1], &q = n.points[i], &r = n.points[i + 1];
                const double w = r.at > p.at ? static_cast<double>(q.at - p.at) / static_cast<double>(r.at - p.at) : 0;
                const bool added = q.at == a - 1 || q.at == b || q.at == a || q.at == b - 1 || q.at == from - 1 || q.at == to;
                if (added && r.at > p.at && std::fabs(p.value + (r.value - p.value) * w - q.value) < 1e-3) n.points.erase(n.points.begin() + static_cast<std::ptrdiff_t>(i)); else ++i;
            }
            while (n.points.size() > 1 && n.points.front().value == n.points[1].value && (n.points.front().at == a || n.points.front().at == a - 1)) n.points.erase(n.points.begin());
            while (n.points.size() > 1 && n.points.back().value == n.points[n.points.size() - 2].value && (n.points.back().at == b || n.points.back().at == b - 1)) n.points.pop_back();
        }
        for (Curve& k : t->curves) if (k.fx == c.fx && k.param == c.param) k.points = n.points;
        if (!m_wanted.load()) setKnob(track, c.fx, c.param, n.value(position()));
    }
    publish();
}

void Arrange::setHeld(const Hand& h, bool on) {
    const Track* t = seen(h.track);
    if (!t) return;
    const uint64_t bit = uint64_t{1} << h.param;
    std::atomic<uint64_t>* held = h.fx == 0 ? &t->strip->held : nullptr;
    for (const Fx& f : t->fx) if (f.id == h.fx) held = &f.live->held;
    if (!held) return;
    if (on) held->fetch_or(bit); else held->fetch_and(~bit);
}
bool Arrange::holding(int track, int fx, int param) const {
    return std::any_of(m_hands.begin(), m_hands.end(), [&](const Hand& h) { return h.track == track && h.fx == fx && h.param == param; });
}
void Arrange::hold(int track, int fx, int param, bool write) {
    float a, b;
    if (holding(track, fx, param) || !range(track, fx, param, a, b)) return;
    Hand h;
    h.track = track;
    h.fx = fx;
    h.param = param;
    h.before = knob(track, fx, param);
    h.write = write;
    h.from = h.last = position();
    m_hands.push_back(h);
    setHeld(h, true);
}
void Arrange::follow() {
    if (m_hands.empty() || !playing()) return;
    const int64_t at = position();
    if (at < m_hands.front().last) {                 // gone round, or moved: what was written so far is kept
        const std::vector<Hand> all = m_hands;
        for (Hand& h : m_hands) h.last = INT64_MAX;  // nothing more after the jump
        release();
        for (const Hand& h : all) hold(h.track, h.fx, h.param, h.write);
        return;
    }
    for (Hand& h : m_hands) {
        const bool stale = h.last == INT64_MAX;
        if (stale) continue;
        h.last = at;
        if (h.write && (h.points.empty() || at > h.points.back().at)) h.points.push_back({at, knob(h.track, h.fx, h.param)});
    }
}

// The points a line through the others passes near enough of are taken out (Douglas and Peucker).
static void thin(const std::vector<Point>& in, size_t a, size_t b, float close, std::vector<char>& keep) {
    size_t worst = a;
    float most = close;
    for (size_t i = a + 1; i < b; ++i) {
        const float line = in[a].value + (in[b].value - in[a].value) * static_cast<float>(static_cast<double>(in[i].at - in[a].at) / static_cast<double>(in[b].at - in[a].at));
        if (std::fabs(in[i].value - line) > most) { most = std::fabs(in[i].value - line); worst = i; }
    }
    if (worst == a) return;
    keep[worst] = 1;
    thin(in, a, worst, close, keep);
    thin(in, worst, b, close, keep);
}

void Arrange::release() {
    if (m_hands.empty()) return;
    if (m_hands.front().last != INT64_MAX && position() >= m_hands.front().last) follow();
    const std::vector<Hand> hands = std::move(m_hands);
    m_hands.clear();
    bool noted = false;
    for (const Hand& h : hands) {
        float min = 0, max = 0;
        const Track* t = seen(h.track);
        if (t && h.write && !h.points.empty() && range(h.track, h.fx, h.param, min, max)) {
            std::vector<char> keep(h.points.size(), 0);
            keep.front() = keep.back() = 1;
            if (h.points.size() > 2) thin(h.points, 0, h.points.size() - 1, (max - min) / 400, keep);
            if (!noted) remember();                  // one step back for the whole gesture
            noted = true;
            Curve c;
            c.fx = h.fx;
            c.param = h.param;
            const Curve* old = t->curve(h.fx, h.param);
            const int64_t back = h.points.back().at + kRate / 20;   // then back to what was there
            if (old) {
                for (const Point& p : old->points) if (p.at < h.from || p.at > back) c.points.push_back(p);
                if (h.from > 0) c.points.push_back({h.from - 1, old->value(h.from - 1)});
                c.points.push_back({back, old->value(back)});
            } else c.points.push_back({std::max<int64_t>(0, h.from - 1), h.before});
            for (size_t i = 0; i < keep.size(); ++i) if (keep[i]) c.points.push_back(h.points[i]);
            setCurve(h.track, std::move(c));
        }
        setHeld(h, false);                           // its automation takes it back only now, with the new curve
    }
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
    for (Track& t : m_tracks) if (t.into == id) t.into = 0;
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
    if (!t || t->source == Source::Group || !wave || wave->frames < 1) return 0;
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
    if (!a || !b || a == b || b->source == Source::Group) return false;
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
    m_hands.clear();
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
void Arrange::seek(int64_t f) { f = std::max<int64_t>(0, f); m_countTo.store(INT64_MIN); m_seek.store(f); m_shown.store(f); }
void Arrange::seekBefore(int64_t from, int64_t count, int64_t to) { m_countTo.store(to); m_seek.store(from - count); m_shown.store(from - count); }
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
            const int64_t s = m_seek.exchange(kNoSeek);
            if (s != kNoSeek) m_at = s;
        }
        const bool jumping = m_seek.load(std::memory_order_relaxed) != kNoSeek;
        if (wanted && !jumping && m_cycle.load(std::memory_order_relaxed) && !m_recording.load(std::memory_order_relaxed) && m_at + 240 >= m_cycleTo.load() && m_at < m_cycleTo.load() + n) {
            int64_t none = kNoSeek;
            m_seek.compare_exchange_strong(none, m_cycleFrom.load());
        }
        for (int i = 0; i < n; ++i) { m_gate = std::clamp(m_gate + (wanted && !jumping ? .005f : -.005f), 0.0f, 1.0f); gate[i] = m_gate; }
        const bool running = wanted || gate[0] > 0 || m_gate > 0;
        m_tail = running ? kRate * 8 : std::max(0, m_tail - n);
        float* o = out + 2 * done;
        if ((!running && m_tail == 0) || m_plan->lanes.empty()) std::fill_n(o, 2 * n, 0.0f);
        else {
            m_live->run(*m_plan, m_master, running ? m_at : kStopped, gate, o, n);
            m_master.loudness.store(static_cast<float>(m_live->shortTerm(o, n)), std::memory_order_relaxed);
            m_master.reduction.store(20 * std::log10(m_live->reduction + 1e-6f), std::memory_order_relaxed);
        }
        float pl = 0, pr = 0;
        for (int i = 0; i < n; ++i) { pl = std::max(pl, std::fabs(o[2 * i])); pr = std::max(pr, std::fabs(o[2 * i + 1])); }
        if (pl > m_master.peakL.load(std::memory_order_relaxed)) m_master.peakL.store(pl, std::memory_order_relaxed);
        if (pr > m_master.peakR.load(std::memory_order_relaxed)) m_master.peakR.store(pr, std::memory_order_relaxed);
        if (running) {
            const bool click = m_clickOn.load(std::memory_order_relaxed);
            const int64_t counted = m_countTo.load(std::memory_order_relaxed);
            if ((click || m_at < counted) && wanted) {
                const double beat = kRate * 60.0 / m_bpm.load(std::memory_order_relaxed);
                for (int i = 0; i < n; ++i) {
                    const int64_t t = m_at + i;
                    if (!click && t >= counted) break;
                    const auto b = static_cast<int64_t>(std::floor(static_cast<double>(t) / beat + 1e-9));
                    const double in = static_cast<double>(t) - static_cast<double>(b) * beat;
                    if (in > 2400) continue;
                    const bool first = b % m_beats.load(std::memory_order_relaxed) == 0;     // below 0 too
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
    LoudnessMeter m;
    m.push(x.data(), x.size() / 2);
    return m.integrated();
}

// Everything, from the beginning to the end of the echoes.
std::vector<float> Arrange::run(Plan& plan, const Master& m, Upto upto, std::atomic<double>* progress, double from, double part, const std::atomic<bool>* cancel) const {
    Mixdown desk;
    const int64_t end = length(), most = end + kRate * 10;
    int64_t early = 0;                               // effects that hold the sound back are fed that much before
    for (const auto& l : plan.lanes) early = std::max(early, l.ahead);
    early = (early + rig::kMaxFrames - 1) / rig::kMaxFrames * rig::kMaxFrames;
    float gate[rig::kMaxFrames], o[2 * rig::kMaxFrames];
    std::fill_n(gate, rig::kMaxFrames, 1.0f);
    std::vector<float> out;
    int quiet = 0;
    size_t late = upto == Upto::All ? Limiter::kLatency : 0;   // of the limiter: taken off, so that the first beat is where it should
    for (int64_t at = -early; at < most; at += rig::kMaxFrames) {
        if (cancel && cancel->load()) return {};
        desk.run(plan, m, at < end ? at : kStopped, gate, o, rig::kMaxFrames, upto);
        if (at < 0) continue;
        const size_t skip = std::min<size_t>(late, rig::kMaxFrames);
        late -= skip;
        out.insert(out.end(), o + 2 * skip, o + 2 * rig::kMaxFrames);
        if (progress && (at & 0xFFFF) == 0) progress->store(from + part * static_cast<double>(at) / static_cast<double>(most));
        float p = 0;
        for (float v : o) p = std::max(p, std::fabs(v));
        quiet = at >= end && p < .0001f ? quiet + 1 : 0;   // the echoes have died away
        if (quiet > 40) break;
    }
    return out;
}

std::vector<float> Arrange::stem(int track, std::atomic<double>* progress, const std::atomic<bool>* cancel) const {
    const auto plan = ownPlan(track);
    Master m;
    m.knob[Master::DelayTime].store(m_master.knob[Master::DelayTime].load());
    auto x = run(*plan, m, Upto::Tracks, progress, 0, 1, cancel);
    if (progress) progress->store(1);
    return x;
}

std::vector<float> Arrange::premaster(std::atomic<double>* progress, const std::atomic<bool>* cancel) const {
    Master m;
    for (int i = 0; i < Master::KnobCount; ++i) m.knob[i].store(m_master.knob[i].load());
    const auto plan = ownPlan();
    auto x = run(*plan, m, Upto::Mix, progress, 0, 1, cancel);
    if (progress) progress->store(1);
    return x;
}

std::vector<float> Arrange::mixdown(double lufs, double& measured, std::atomic<double>* progress, const std::atomic<bool>* cancel) const {
    Master m;
    for (int i = 0; i < Master::KnobCount; ++i) m.knob[i].store(m_master.knob[i].load());
    std::vector<float> out;
    const int passes = lufs != 0 ? 4 : 1;
    if (lufs != 0) m.knob[Master::Volume].store(0);   // the loudness asked for decides
    for (int pass = 0; pass < passes; ++pass) {
        const auto plan = ownPlan();                 // new each time: nothing left from the pass before
        out = run(*plan, m, Upto::All, progress, static_cast<double>(pass) / passes, 1.0 / passes, cancel);
        if (cancel && cancel->load()) return {};
        measured = loudness(out);
        if (lufs == 0 || std::fabs(measured - lufs) < .2 || measured < -69) break;
        m.knob[Master::Loudness].store(static_cast<float>(std::clamp(m.knob[Master::Loudness].load() + (lufs - measured) * 1.1, -30.0, 30.0)));
    }
    if (progress) progress->store(1);
    return out;
}

} // namespace rt::arrange
