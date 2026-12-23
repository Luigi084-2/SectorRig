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

// Three bands, each with its compressor (24 dB per octave crossovers of Linkwitz and Riley: added up again, they give
// the sound back, only its phase turned).
class Bands : public Block {
public:
    enum { LowSplit, HighSplit, Threshold, Ratio, Gain, Mix = 11, Count };   // threshold, ratio, gain: three times
    explicit Bands(const Spec& s) : Block(s) {}
    void prepare(double rate) override {
        m_rate = rate;
        for (Side& s : m_side) s = Side();
        const double up[3] = {30, 14, 5}, down[3] = {220, 130, 80};
        for (int b = 0; b < 3; ++b) { m_env[b] = Envelope(); m_env[b].set(up[b], down[b], rate); m_gain[b] = 1; }
        m_low = m_high = 0;
    }
    void process(const float* const* in, float* out, int frames) override {
        if (value(LowSplit) != m_low || value(HighSplit) != m_high) {
            m_low = value(LowSplit);
            m_high = value(HighSplit);
            constexpr double q = .70710678;
            for (Side& s : m_side) {
                for (int i = 0; i < 2; ++i) { s.lp1[i].lowpass(m_low, q, m_rate); s.hp1[i].highpass(m_low, q, m_rate); s.lp2[i].lowpass(m_high, q, m_rate); s.hp2[i].highpass(m_high, q, m_rate); }
                s.turn.allpass(m_high, q, m_rate);
            }
        }
        float threshold[3], slope[3], make[3];
        for (size_t b = 0; b < 3; ++b) {
            threshold[b] = value(Threshold + 3 * b);
            slope[b] = 1 - 1 / value(Ratio + 3 * b);
            make[b] = value(Gain + 3 * b);
        }
        const float mix = value(Mix) / 100;
        for (int i = 0; i < frames; ++i) {
            float x[3][2], dry[2];
            for (size_t c = 0; c < 2; ++c) {
                Side& s = m_side[c];
                const float v = in[0][2 * i + static_cast<int>(c)], rest = s.hp1[1].run(s.hp1[0].run(v));
                x[0][c] = s.turn.run(s.lp1[1].run(s.lp1[0].run(v)));
                x[1][c] = s.lp2[1].run(s.lp2[0].run(rest));
                x[2][c] = s.hp2[1].run(s.hp2[0].run(rest));
                dry[c] = x[0][c] + x[1][c] + x[2][c];
            }
            float sum[2] = {0, 0};
            for (size_t b = 0; b < 3; ++b) {
                const float over = 20 * std::log10(m_env[b].run(std::max(std::fabs(x[b][0]), std::fabs(x[b][1]))) + 1e-7f) - threshold[b];
                // A knee of 8 dB.
                const float less = over <= -4 ? 0 : over >= 4 ? over * slope[b] : slope[b] * (over + 4) * (over + 4) / 16;
                m_gain[b] += .02f * (dbToGain(make[b] - less) - m_gain[b]);
                sum[0] += x[b][0] * m_gain[b];
                sum[1] += x[b][1] * m_gain[b];
            }
            out[2 * i] = dry[0] + (sum[0] - dry[0]) * mix;
            out[2 * i + 1] = dry[1] + (sum[1] - dry[1]) * mix;
        }
    }

private:
    struct Side { Biquad lp1[2], hp1[2], lp2[2], hp2[2], turn; } m_side[2];
    Envelope m_env[3];
    float m_gain[3] = {1, 1, 1}, m_low = 0, m_high = 0;
    double m_rate = 48000;
};

// The width: what differs between left and right, more or less of it, and none in the bass.
class Width : public Block {
public:
    explicit Width(const Spec& s) : Block(s) {}
    void prepare(double rate) override { m_rate = rate; m_cut = 0; for (Biquad& f : m_f) f = Biquad(); m_width = value(0) / 100; m_level = dbToGain(value(2)); }
    void process(const float* const* in, float* out, int frames) override {
        if (value(1) != m_cut) {
            m_cut = value(1);
            if (m_cut > 20.5f) { m_f[0].highpass(m_cut, .5411961, m_rate); m_f[1].highpass(m_cut, 1.3065630, m_rate); }
            else for (Biquad& f : m_f) f.set(1, 0, 0, 1, 0, 0);
        }
        const float width = value(0) / 100, level = dbToGain(value(2));
        for (int i = 0; i < frames; ++i) {
            m_width += .002f * (width - m_width);
            m_level += .002f * (level - m_level);
            const float m = (in[0][2 * i] + in[0][2 * i + 1]) * .5f, s = m_f[1].run(m_f[0].run((in[0][2 * i] - in[0][2 * i + 1]) * .5f)) * m_width;
            out[2 * i] = (m + s) * m_level;
            out[2 * i + 1] = (m - s) * m_level;
        }
    }

private:
    Biquad m_f[2];
    float m_cut = 0, m_width = 1, m_level = 1;
    double m_rate = 48000;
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
    out.push_back({"studio.bands", "Three-band compressor", "The low, the middle and the high, each with its compressor", Kind::Dynamics, 0x5a4a86, 1,
                   {{"lowsplit", "Low split", 40, 500, 140, "Hz"}, {"highsplit", "High split", 1200, 12000, 4500, "Hz"},
                    {"lowthreshold", "Low thr.", -48, 0, -24, "dB"}, {"lowratio", "Low ratio", 1, 6, 1, ""}, {"lowgain", "Low gain", -9, 9, 0, "dB"},
                    {"midthreshold", "Mid thr.", -48, 0, -24, "dB"}, {"midratio", "Mid ratio", 1, 6, 1, ""}, {"midgain", "Mid gain", -9, 9, 0, "dB"},
                    {"highthreshold", "High thr.", -48, 0, -30, "dB"}, {"highratio", "High ratio", 1, 6, 1, ""}, {"highgain", "High gain", -9, 9, 0, "dB"},
                    {"mix", "Mix", 0, 100, 100, "%"}},
                   [](const Spec& s) -> std::unique_ptr<Block> { return std::make_unique<Bands>(s); }});
    out.push_back({"studio.width", "Stereo width", "Wider or narrower, the bass kept in the middle", Kind::Tool, 0x3f6b4a, 1,
                   {{"width", "Width", 0, 200, 100, "%"}, {"mono", "Mono under", 20, 400, 20, "Hz"}, {"level", "Level", -18, 18, 0, "dB"}},
                   [](const Spec& s) -> std::unique_ptr<Block> { return std::make_unique<Width>(s); }});
}

} // namespace rt::rig
