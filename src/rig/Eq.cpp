// SPDX-License-Identifier: GPL-3.0-or-later
#include "rig/Eq.h"

#include <cmath>
#include <complex>

namespace rt::rig {

using K = EqKnobs;

static void flat(Biquad& f) { f.set(1, 0, 0, 1, 0, 0); }

void eqFilters(const float* k, double rate, std::array<Biquad, kEqFilters>& f) {
    // Fourth-order Butterworth: two sections.
    if (k[K::LowCut] > K::kNoLowCut + .5f) { f[0].highpass(k[K::LowCut], .5411961, rate); f[1].highpass(k[K::LowCut], 1.3065630, rate); }
    else { flat(f[0]); flat(f[1]); }
    f[2].shelf(false, k[K::LowFreq], k[K::LowGain], rate);
    f[3].peak(k[K::Freq1], k[K::Q1], k[K::Gain1], rate);
    f[4].peak(k[K::Freq2], k[K::Q2], k[K::Gain2], rate);
    f[5].peak(k[K::Freq3], k[K::Q3], k[K::Gain3], rate);
    f[6].shelf(true, k[K::HighFreq], k[K::HighGain], rate);
    if (k[K::HighCut] < K::kNoHighCut - 50) { f[7].lowpass(k[K::HighCut], .5411961, rate); f[8].lowpass(k[K::HighCut], 1.3065630, rate); }
    else { flat(f[7]); flat(f[8]); }
}

double eqResponse(const float* k, double freq, double rate) {
    std::array<Biquad, kEqFilters> f;
    eqFilters(k, rate, f);
    const std::complex<double> z = std::polar(1.0, -2 * kPi * freq / rate);
    double db = k[K::Level];
    for (const Biquad& b : f) db += 20 * std::log10(std::abs((b.b0 + z * (b.b1 + z * b.b2)) / (1.0 + z * (b.a1 + z * b.a2))) + 1e-12);
    return db;
}

namespace {

class StudioEq : public Block {
public:
    explicit StudioEq(const Spec& s) : Block(s) {}
    void prepare(double rate) override {
        m_rate = rate;
        for (auto& c : m_f) for (Biquad& b : c) b.reset();
        for (int i = 0; i < K::Count; ++i) m_now[i] = value(static_cast<size_t>(i));
        eqFilters(m_now, rate, m_f[0]);
        m_f[1] = m_f[0];
        m_gain = dbToGain(m_now[K::Level]);
    }
    void process(const float* const* in, float* out, int frames) override {
        // The knobs are followed within a few hundredths of a second; frequencies on the scale the ear has.
        bool moved = false;
        const float a = 1 - std::exp(-static_cast<float>(frames) / static_cast<float>(.02 * m_rate));
        for (int i = 0; i < K::Count; ++i) {
            const float to = value(static_cast<size_t>(i));
            if (m_now[i] == to) continue;
            const bool freq = i == K::LowCut || i == K::LowFreq || i == K::Freq1 || i == K::Freq2 || i == K::Freq3 || i == K::HighFreq || i == K::HighCut;
            m_now[i] = freq ? m_now[i] * std::pow(to / m_now[i], a) : m_now[i] + a * (to - m_now[i]);
            if (std::fabs(m_now[i] - to) < 1e-4f * std::max(1.0f, std::fabs(to))) m_now[i] = to;
            moved = true;
        }
        if (moved) for (auto& c : m_f) eqFilters(m_now, m_rate, c);
        const float gain = dbToGain(m_now[K::Level]), step = (gain - m_gain) / static_cast<float>(frames);
        for (int i = 0; i < frames; ++i) {
            m_gain += step;
            for (size_t c = 0; c < 2; ++c) {
                float x = in[0][2 * i + static_cast<int>(c)];
                for (Biquad& b : m_f[c]) x = b.run(x);
                out[2 * i + static_cast<int>(c)] = x * m_gain;
            }
        }
    }

private:
    double m_rate = 48000;
    float m_now[K::Count]{}, m_gain = 1;
    std::array<Biquad, kEqFilters> m_f[2];
};

} // namespace

std::shared_ptr<Block> sameBlock(const Block& b, double rate) {
    std::shared_ptr<Block> n = b.spec().make(b.spec());
    for (size_t i = 0; i < b.spec().params.size(); ++i) n->setValue(i, b.value(i));
    n->bypass.store(b.bypass.load());
    std::string error;
    if (!b.file().empty()) n->load(b.file(), error);
    n->prepare(rate);
    return n;
}

void addStudio(std::vector<Spec>& out) {
    out.push_back({"studio.eq", "Precise EQ", "Cuts, shelves and three bells, set on the curve", Kind::Filter, 0x3b6f73, 1,
                   {{"lowcut", "Low cut", 20, 1000, 20, "Hz"}, {"lowfreq", "Low freq", 30, 500, 110, "Hz"}, {"low", "Low", -18, 18, 0, "dB"},
                    {"freq1", "Freq 1", 30, 18000, 300, "Hz"}, {"gain1", "Gain 1", -18, 18, 0, "dB"}, {"q1", "Q 1", .2f, 12, 1, ""},
                    {"freq2", "Freq 2", 30, 18000, 1200, "Hz"}, {"gain2", "Gain 2", -18, 18, 0, "dB"}, {"q2", "Q 2", .2f, 12, 1, ""},
                    {"freq3", "Freq 3", 30, 18000, 4000, "Hz"}, {"gain3", "Gain 3", -18, 18, 0, "dB"}, {"q3", "Q 3", .2f, 12, 1, ""},
                    {"highfreq", "High freq", 1000, 18000, 8000, "Hz"}, {"high", "High", -18, 18, 0, "dB"}, {"highcut", "High cut", 1000, 20000, 20000, "Hz"},
                    {"level", "Level", -18, 18, 0, "dB"}},
                   [](const Spec& s) -> std::unique_ptr<Block> { return std::make_unique<StudioEq>(s); }});
}

} // namespace rt::rig
