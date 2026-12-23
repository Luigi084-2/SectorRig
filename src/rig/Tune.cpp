// SPDX-License-Identifier: GPL-3.0-or-later
#include "rig/Tune.h"

#include <algorithm>
#include <cmath>

#include "rig/Block.h"

namespace rt::rig {

namespace {
constexpr double kLowest[] = {160, 100, 65};
constexpr int kStep = 32;               // frames treated at once
const unsigned kScales[PitchCorrector::kScaleCount] = {   // bit n: n semitones above the key
    0xFFF,                                                 // chromatic
    1 | 1 << 2 | 1 << 4 | 1 << 5 | 1 << 7 | 1 << 9 | 1 << 11,   // major
    1 | 1 << 2 | 1 << 3 | 1 << 5 | 1 << 7 | 1 << 8 | 1 << 10,   // minor
    1 | 1 << 2 | 1 << 3 | 1 << 5 | 1 << 7 | 1 << 8 | 1 << 11,   // harmonic minor
    1 | 1 << 2 | 1 << 4 | 1 << 7 | 1 << 9,                      // major pentatonic
    1 | 1 << 3 | 1 << 5 | 1 << 7 | 1 << 10,                     // minor pentatonic
};
int longest(double rate, int range) { return static_cast<int>(std::ceil(rate / kLowest[std::clamp(range, 0, 2)])); }
} // namespace

bool PitchCorrector::inScale(int scale, int degree) { return kScales[std::clamp(scale, 0, kScaleCount - 1)] >> (((degree % 12) + 12) % 12) & 1; }

// A grain needs the period after its mark, itself found once 1.15 periods have come, and half a period of choice.
int PitchCorrector::latencyFor(double rate, int range) { return static_cast<int>(2.3 * longest(rate, range)) + kStep; }

void PitchCorrector::prepare(double rate, int range) {
    m_rate = rate;
    m_s.range = std::clamp(range, 0, 2);
    m_longest = longest(rate, range);
    m_delay = latencyFor(rate, range);
    for (int c = 0; c < 2; ++c) { m_in[c].assign(kRing, 0); m_acc[c].assign(kRing, 0); m_lp[c].reset(); }
    m_mid.assign(kRing, 0);
    m_sum.assign(kRing, 0);
    m_low.assign(kRing / kDecimate, 0);
    m_d.assign(static_cast<size_t>(longest(rate, 2) / kDecimate + 8), 1);
    m_lp[0].lowpass(2200, .54, rate);
    m_lp[1].lowpass(2200, 1.31, rate);
    m_n = m_lowN = 0;
    m_estN = 0;
    m_last = 0;
    m_first = 0;
    m_count = 0;
    const double p = 240;
    for (double at : {-2 * p, -p}) m_marks[m_count++] = {at, p, 1, false};
    m_ts = -p;
    m_done = 0;
    m_note = -1;
    m_corr = m_heard = m_target = 0;
}

void PitchCorrector::set(const Settings& s) {
    if (s.range != m_s.range) {   // another delay: everything again (the buffers keep their size: nothing is allocated)
        prepare(m_rate, s.range);
    }
    m_s = s;
}

void PitchCorrector::estimate() {
    const int lagMax = m_longest / kDecimate + 2, lagMin = static_cast<int>(m_rate / 1100 / kDecimate);
    const int window = lagMax + lagMax / 3;
    const long long end = m_lowN;
    Estimate e;
    e.at = m_n - static_cast<long long>((window + lagMax / 2) / 2) * kDecimate;
    const auto low = [this](long long t) { return m_low[static_cast<size_t>(t) & (m_low.size() - 1)]; };
    double energy = 0;
    for (int i = 0; i < window; ++i) { const float v = low(end - 1 - i); energy += v * v; }
    if (end > window + lagMax && energy / window > 1.5e-6) {
        double sum = 0;
        int found = 0;
        for (int lag = 1; lag <= lagMax; ++lag) {
            float s = 0;
            for (int i = 0; i < window; ++i) { const float d = low(end - 1 - i) - low(end - 1 - i - lag); s += d * d; }
            sum += s;
            m_d[static_cast<size_t>(lag)] = sum > 0 ? s * lag / sum : 1;
        }
        // The first clear dip; near the last pitch found, a less clear one is enough.
        for (int lag = std::max(2, lagMin); lag < lagMax && !found; ++lag) {
            const auto l = static_cast<size_t>(lag);
            const bool near1 = m_last > 0 && std::fabs(lag * kDecimate - m_last) < .15 * m_last + kDecimate;
            if (m_d[l] < (near1 ? .28 : .14) && m_d[l] <= m_d[l + 1] && (lag == 1 || m_d[l] <= m_d[l - 1])) found = lag;
        }
        // A strong second harmonic (a vowel on its formant) looks like half the period: the whole one is much clearer.
        if (found && 2 * found + 1 < lagMax) {
            size_t t = static_cast<size_t>(2 * found - 1);
            for (int k = 2 * found; k <= 2 * found + 1; ++k) if (m_d[static_cast<size_t>(k)] < m_d[t]) t = static_cast<size_t>(k);
            if (m_d[static_cast<size_t>(found)] > .02 && m_d[t] < .4 * m_d[static_cast<size_t>(found)]) found = static_cast<int>(t);
        }
        if (found) {   // again at the full rate, around it
            const int from = std::max(8, found * kDecimate - 6), to = found * kDecimate + 6, w = std::max(2 * found * kDecimate, 400);
            const long long at = std::min(m_n, e.at + w / 2 + to);
            double v[16]{}, best = 1e30;
            int b = -1;
            for (int lag = from; lag <= to; ++lag) {
                double s = 0;
                for (int i = 0; i < w; ++i) { const double d = mid(at - 1 - i) - mid(at - 1 - i - lag); s += d * d; }
                v[lag - from] = s;
                if (s < best) { best = s; b = lag - from; }
            }
            double p = from + b;
            if (b > 0 && b < to - from) {
                const double c = v[b - 1] - 2 * v[b] + v[b + 1];
                if (c > 0) p += .5 * (v[b - 1] - v[b + 1]) / c;
            }
            if (p <= m_longest) e.period = p;
        }
    }
    m_last = e.period;
    m_est[m_estN++ % kEstimates] = e;
}

// How far (as a ratio of pitches) the voice is moved, now that it has this period.
double PitchCorrector::wanted(double period) {
    const double midi = 69 + 12 * std::log2(m_rate / period / 440);
    if (m_note < 0 || !inScale(m_s.scale, static_cast<int>(m_note) - m_s.key)) m_note = -1;
    int nearest = static_cast<int>(std::lround(midi));
    double best = 99;
    for (int n = nearest - 3; n <= nearest + 3; ++n)
        if (inScale(m_s.scale, n - m_s.key) && std::fabs(midi - n) < best) { best = std::fabs(midi - n); nearest = n; }
    // The note held is kept past the middle: no trembling between two notes, nor when a vibrato comes near the next
    // one. It is left at once when the voice is clearly elsewhere, else when its mean of the last moments is.
    if (m_note < 0) { m_note = nearest; m_mean = midi; }
    m_mean += (midi - m_mean) * (1 - std::exp(-period / m_rate / .06));
    if (std::fabs(midi - m_note) > best + .6) m_mean = midi;
    if (std::fabs(m_mean - m_note) > .5 && std::fabs(m_mean - m_note) > std::fabs(m_mean - nearest) + .1) m_note = nearest;
    const double tau = m_s.speed >= 9.9f ? 0 : .4 * std::exp(-.55 * m_s.speed);
    const double to = m_note - midi;
    m_corr += (to - m_corr) * (tau > 0 ? 1 - std::exp(-period / m_rate / tau) : 1);
    m_heard = midi;
    m_target = m_note;
    return std::pow(2.0, (m_corr * m_s.amount / 100 + m_s.shift) / 12);
}

void PitchCorrector::nextMark() {
    const Mark last = mark(m_count - 1);
    // The measure made nearest to this place.
    const Estimate* e = nullptr;
    for (int i = std::max(0, m_estN - kEstimates); i < m_estN; ++i)
        if (!e || std::llabs(m_est[i % kEstimates].at - static_cast<long long>(last.at)) < std::llabs(e->at - static_cast<long long>(last.at))) e = &m_est[i % kEstimates];
    Mark m;
    if (!e || e->period <= 0) {
        m.period = 240;
        m.at = std::floor(last.at) + 240;
        if (last.voiced) { m_note = -1; m_corr = 0; m_heard = 0; }
    } else {
        const double T = e->period;
        m.voiced = true;
        m.period = T;
        if (!last.voiced) {   // begins: on the loudest point of the period
            const auto from = static_cast<long long>(last.at + T * .5);
            float top = -1;
            for (long long t = from; t < from + static_cast<long long>(T); ++t)
                if (const float v = std::fabs(mid(t)); v > top && t + 2 < m_n) { top = v; m.at = static_cast<double>(t); }
        } else {              // goes on: where the wave looks most like the period before
            const int w = static_cast<int>(T), reach = std::max(2, static_cast<int>(T * .12)), mid0 = static_cast<int>(std::lround(T));
            const auto base = static_cast<long long>(std::lround(last.at));
            const double off = last.at - static_cast<double>(base);
            const auto alike = [&](int lag) {
                double xy = 0, yy = 1e-12;
                for (int i = -w + 1; i <= 0; ++i) { const double x = mid(base + i), y = mid(base + lag + i); xy += x * y; yy += y * y; }
                return xy / std::sqrt(yy);
            };
            const int step = std::max(1, reach / 8);
            int best = mid0;
            double top = -1e30;
            for (int lag = mid0 - reach; lag <= mid0 + reach; lag += step) if (const double v = alike(lag); v > top) { top = v; best = lag; }
            for (int lag = best - step + 1, end = best + step; lag < end; ++lag) if (const double v = alike(lag); v > top) { top = v; best = lag; }
            const double a = alike(best - 1), c = alike(best + 1), k = a - 2 * top + c;
            m.at = static_cast<double>(base + best) + off + (k < 0 ? std::clamp(.5 * (a - c) / k, -.5, .5) : 0);
        }
        m.ratio = wanted(T);
    }
    m_marks[static_cast<size_t>(m_count++) % kMarks] = m;
    if (m_count - m_first > kMarks) m_first = m_count - kMarks;
}

void PitchCorrector::addMarks() {
    for (;;) {
        const Mark& last = mark(m_count - 1);
        double reach = 240;
        // With no measure yet for this place the longest period is assumed, so that the choice is not made too early.
        if (m_last > 0 || last.voiced) reach = std::max(m_last, last.voiced ? last.period : 0) * (last.voiced ? 1.15 : 1.5) + 4;
        if (last.at + reach > static_cast<double>(m_n)) return;
        nextMark();
    }
}

void PitchCorrector::grain(const Mark& a, double left, double right) {
    const double f = m_s.timbre == 0 ? 1 : std::pow(2.0, m_s.timbre / 12);
    left /= std::max(1.0, f);
    right /= std::max(1.0, f);
    const auto from = static_cast<long long>(std::ceil(m_ts - left)), to = static_cast<long long>(std::floor(m_ts + right));
    const double shift = a.at - m_ts;
    const bool whole = f == 1 && std::fabs(shift - std::round(shift)) < 1e-6;
    for (long long t = std::max(from, m_done); t <= to; ++t) {   // never where the sound has gone out already
        const double u = static_cast<double>(t) - m_ts;
        const float w = .5f + .5f * static_cast<float>(std::cos(kPi * u / (u < 0 ? left : right)));
        const auto o = static_cast<size_t>(t) & (kRing - 1);
        m_sum[o] += w;
        if (whole) {
            const long long s = t + std::llround(shift);
            for (int c = 0; c < 2; ++c) m_acc[c][o] += w * in(s, c);
            continue;
        }
        const double at = a.at + u * f, fl = std::floor(at);
        const auto s = static_cast<long long>(fl);
        // Six points (Lagrange): the top of the voice stays.
        const double x = at - fl;
        float h[6];
        for (int j = 0; j < 6; ++j) {
            double v = 1;
            for (int k = 0; k < 6; ++k) if (k != j) v *= (x - (k - 2)) / (j - k);
            h[j] = static_cast<float>(v);
        }
        for (int c = 0; c < 2; ++c) {
            float y = 0;
            for (int j = 0; j < 6; ++j) y += h[j] * in(s + j - 2, c);
            m_acc[c][o] += w * y;
        }
    }
}

// Lays the grains whose sound begins before UNTIL.
void PitchCorrector::lay(long long until) {
    for (;;) {
        // The mark nearest to the place, among those whose next one is known.
        long long i = m_count - 2;
        while (i > m_first + 1 && std::fabs(mark(i - 1).at - m_ts) <= std::fabs(mark(i).at - m_ts)) --i;
        const Mark &a = mark(i), &before = mark(i - 1), &after = mark(i + 1);
        const double left = a.at - before.at, right = after.at - a.at;
        if (m_ts - left > static_cast<double>(until)) return;
        grain(a, left, right);
        const bool still = std::fabs(a.ratio - 1) < 1e-4;
        if (a.voiced && !still) m_ts += right / a.ratio;
        else if (std::fabs(a.at - m_ts) < 1e-6) m_ts = after.at;   // untouched: from mark to mark, the very same samples
        else {                                                     // back on the marks, without a hole nor a crowd
            long long j = i;
            while (j < m_count - 1 && mark(j).at < m_ts + .5 * right) ++j;
            m_ts = std::max(mark(j).at, m_ts + .5 * right);
        }
    }
}

void PitchCorrector::process(const float* x, float* out, int frames) {
    for (int done = 0; done < frames;) {
        // In steps that end at the same places whatever the size of the buffers.
        const int n = std::min(frames - done, kStep - static_cast<int>(m_n % kStep));
        for (int i = 0; i < n; ++i, ++m_n) {
            const float l = x[2 * (done + i)], r = x[2 * (done + i) + 1], m = .5f * (l + r);
            const auto at = static_cast<size_t>(m_n) & (kRing - 1);
            m_in[0][at] = l;
            m_in[1][at] = r;
            m_mid[at] = m;
            const float low = m_lp[1].run(m_lp[0].run(m));
            if (m_n % kDecimate == 0) m_low[static_cast<size_t>(m_lowN++) & (m_low.size() - 1)] = low;
        }
        if (m_n % kHop == 0) estimate();
        if (m_n % kStep == 0) { addMarks(); lay(m_n - m_delay + kStep); }
        for (int i = 0; i < n; ++i) {
            const long long t = m_n - n + i - m_delay;
            float* o = out + 2 * (done + i);
            if (t < 0) { o[0] = o[1] = 0; continue; }
            const auto at = static_cast<size_t>(t) & (kRing - 1);
            const float g = m_sum[at] > 1 ? 1 / m_sum[at] : 1;
            o[0] = m_acc[0][at] * g;
            o[1] = m_acc[1][at] * g;
            m_acc[0][at] = m_acc[1][at] = m_sum[at] = 0;
        }
        m_done = std::max<long long>(0, m_n - m_delay);
        done += n;
    }
}

namespace {

class Tune : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; m_c.prepare(rate, range()); }
    void process(const float* const* in, float* out, int n) override {
        m_c.set({static_cast<int>(std::lround(value(0))), static_cast<int>(std::lround(value(1))), value(2), value(3), std::round(value(4)), value(5), range()});
        m_c.process(in[0], out, n);
    }
    int latency() const override { return PitchCorrector::latencyFor(m_rate, range()); }
private:
    int range() const { return static_cast<int>(std::lround(value(6))); }
    double m_rate = 48000;
    PitchCorrector m_c;
};

const char* const kKeys[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* const kScaleNames[] = {"Chromatic", "Major", "Minor", "Harm. minor", "Pent. major", "Pent. minor"};
const char* const kRanges[] = {"High voice", "Medium voice", "Low voice"};

} // namespace

void addTune(std::vector<Spec>& out) {
    out.push_back({"voice.tune", "Pitch correction", "Autotune: from discreet help to the robot voice", Kind::Dynamics, 0x5a3fa8, 1,
                   {{"key", "Key", 0, 11, 0, "", kKeys}, {"scale", "Scale", 0, 5, 0, "", kScaleNames}, {"speed", "Speed", 0, 10, 5, ""}, {"amount", "Amount", 0, 100, 100, "%"},
                    {"shift", "Transpose", -12, 12, 0, "st"}, {"timbre", "Timbre", -5, 5, 0, ""}, {"range", "Voice", 0, 2, 1, "", kRanges}},
                   [](const Spec& s) -> std::unique_ptr<Block> { return std::make_unique<Tune>(s); }});
}

} // namespace rt::rig
