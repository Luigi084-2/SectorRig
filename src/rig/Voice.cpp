// SPDX-License-Identifier: GPL-3.0-or-later
// What only the voice or only the bass uses: microphone preamplifiers, de-esser, doubler, radio; the bass
// drive that keeps the low end, the bass preamplifier.
#include "rig/Block.h"
#include "rig/Dsp.h"

namespace rt::rig {
namespace {

template <class T> std::unique_ptr<Block> make(const Spec& s) { return std::make_unique<T>(s); }

// 0 clean, 1 tube (even harmonics), 2 console (transformers: the bass saturates first).
template <int Type> class MicPre : public Block {
public:
    using Block::Block;
    void prepare(double rate) override {
        m_rate = rate;
        m_os.reset(); m_cut.reset(); m_cut2.reset(); m_body.reset(); m_air.reset(); m_dc.reset();
        m_dc.set(10, rate * 4);
        m_low.set(180, rate * 4); m_low.reset();
        m_g = -1;
    }
    void process(const float* const* in, float* out, int n) override {
        const float gain = dbToGain(value(0)), warm = value(2) / 10, level = dbToGain(value(5));
        m_cut.highpass(value(1), .54, m_rate); m_cut2.highpass(value(1), 1.31, m_rate);   // 24 dB per octave
        m_body.peak(210, .8, value(3), m_rate);
        m_air.shelf(true, 9000, value(4), m_rate);
        if (m_g < 0) m_g = gain;
        const float drive = .4f + 3.6f * warm * warm;
        for (int i = 0; i < n; ++i) {
            m_g += .002f * (gain - m_g);
            float x = m_cut2.run(m_cut.run(.5f * (in[0][2 * i] + in[0][2 * i + 1]))) * m_g;
            if (warm > 0 || Type == 0)
                x = m_os.run(x, [&](float s) {
                    if constexpr (Type == 0) return s / std::sqrt(1 + .15f * warm * s * s);
                    else if constexpr (Type == 1) {
                        const float b = .28f * warm, y = (std::tanh(s * drive + b) - std::tanh(b)) / drive;
                        const float w = s * (1 - warm) + y * warm;
                        return w - m_dc.run(w);
                    } else {
                        const float l = m_low.run(s), h = s - l;
                        return std::tanh(l * drive * 1.6f) / (drive * 1.6f) * warm + l * (1 - warm) + h / std::sqrt(1 + warm * h * h * 2);
                    }
                });
            x = m_air.run(m_body.run(x)) * level;
            out[2 * i] = out[2 * i + 1] = x;
        }
    }
private:
    double m_rate = 48000;
    Oversampler m_os;
    Biquad m_cut, m_cut2, m_body, m_air;
    OnePole m_dc, m_low;
    float m_g = -1;
};

// Lowers the top of the voice only while an S is there.
class DeEsser : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; m_env.set(.4, 45, rate); m_env.e = 0; for (auto& s : m_split) s.reset(); m_key.reset(); m_g = 1; }
    void process(const float* const* in, float* out, int n) override {
        for (auto& s : m_split) s.set(value(0) * .7, m_rate);
        m_key.highpass(value(0), .8, m_rate);
        const float th = value(1), range = value(2);
        for (int i = 0; i < n; ++i) {
            const float e = m_env.run(m_key.run(.5f * (in[0][2 * i] + in[0][2 * i + 1])));
            if ((m_n++ & 7) == 0) m_target = dbToGain(-std::clamp((20 * std::log10(e + 1e-6f) - th) * .75f, 0.0f, range));
            m_g += .02f * (m_target - m_g);
            for (int c = 0; c < 2; ++c) {
                const float x = in[0][2 * i + c], low = m_split[c].run(x);
                out[2 * i + c] = low + (x - low) * m_g;
            }
        }
    }
private:
    double m_rate = 48000;
    Envelope m_env;
    OnePole m_split[2];
    Biquad m_key;
    float m_g = 1, m_target = 1;
    unsigned m_n = 0;
};

// Two more voices, late and slightly out of tune, one on each side.
class Doubler : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; m_d.prepare(static_cast<size_t>(rate * .12)); m_p[0] = 0; m_p[1] = .37; }
    void process(const float* const* in, float* out, int n) override {
        const float mix = value(0) / 100, late = value(1) / 1000, wander = value(2) * .00022f, width = value(3) / 100;
        for (int i = 0; i < n; ++i) {
            const float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            m_d.write(x);
            float w[2];
            for (int k = 0; k < 2; ++k) {
                m_p[k] += (k ? .83 : .61) / m_rate;
                if (m_p[k] >= 1) m_p[k] -= 1;
                const float s = static_cast<float>(std::sin(2 * kPi * m_p[k]));
                w[k] = m_d.read((late * (k ? 1.37f : 1.0f) + wander * (1 + s)) * static_cast<float>(m_rate) + 1);
            }
            const float mid = .5f * (w[0] + w[1]);
            out[2 * i] = in[0][2 * i] + mix * (mid + (w[0] - mid) * width);
            out[2 * i + 1] = in[0][2 * i + 1] + mix * (mid + (w[1] - mid) * width);
        }
    }
private:
    double m_rate = 48000, m_p[2]{};
    DelayLine m_d;
};

class Radio : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; m_os.reset(); for (auto& f : m_f) f.reset(); }
    void process(const float* const* in, float* out, int n) override {
        m_f[0].highpass(value(0), .8, m_rate); m_f[1].highpass(value(0), .8, m_rate);
        m_f[2].lowpass(value(1), .9, m_rate); m_f[3].lowpass(value(1), .8, m_rate);
        const float g = 1 + value(2) * value(2) * .35f, mix = value(3) / 100;
        for (int i = 0; i < n; ++i) {
            const float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            float y = m_os.run(m_f[1].run(m_f[0].run(x)), [g](float s) { return std::tanh(s * g) / std::sqrt(g); });
            y = m_f[3].run(m_f[2].run(y)) * .6f;
            for (int c = 0; c < 2; ++c) out[2 * i + c] = in[0][2 * i + c] * (1 - mix) + y * mix;
        }
    }
private:
    double m_rate = 48000;
    Oversampler m_os;
    Biquad m_f[4];
};

// The low end goes round the distortion: a saturated bass that keeps its weight.
class BassDrive : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; m_os.reset(); m_tone.reset(); m_mid.reset(); m_split[0].reset(); m_split[1].reset(); m_dc.set(15, rate * 4); m_dc.reset(); }
    void process(const float* const* in, float* out, int n) override {
        const float g = 2 * std::pow(60.0f, value(0) / 10), blend = value(2) / 100, level = value(4) * value(4) / 25;
        m_tone.lowpass(700 * std::pow(9.0, value(1) / 10.0), .65, m_rate);
        m_mid.peak(800, .7, 4, m_rate);
        for (auto& s : m_split) s.set(value(3), m_rate);
        for (int i = 0; i < n; ++i) {
            const float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]), low = m_split[1].run(m_split[0].run(x));
            float y = m_os.run(m_mid.run(x - low), [&](float s) { s = std::tanh(s * g + .15f) ; return s - m_dc.run(s); });
            y = m_tone.run(y) * .3f;
            out[2 * i] = out[2 * i + 1] = ((low * 1.2f + y) * blend + x * (1 - blend)) * level;
        }
    }
private:
    double m_rate = 48000;
    Oversampler m_os;
    Biquad m_tone, m_mid;
    OnePole m_split[2], m_dc;
};

class BassPre : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; for (auto& f : m_f) f.reset(); m_env.set(6, 90, rate); m_env.e = 0; }
    void process(const float* const* in, float* out, int n) override {
        m_f[0].shelf(false, 80, value(0), m_rate);
        m_f[1].peak(value(2), .9, value(1), m_rate);
        m_f[2].peak(1600, .8, value(3), m_rate);
        m_f[3].shelf(true, 3800, value(4), m_rate);
        const float punch = value(5) / 10, level = dbToGain(value(6));
        for (int i = 0; i < n; ++i) {
            float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            const float e = m_env.run(x);
            x *= (1 + 1.4f * punch) / (1 + punch * 7 * e);   // evens out the notes, the attack goes through
            for (auto& f : m_f) x = f.run(x);
            out[2 * i] = out[2 * i + 1] = x * level;
        }
    }
private:
    double m_rate = 48000;
    Biquad m_f[4];
    Envelope m_env;
};

} // namespace

void addVoice(std::vector<Spec>& out) {
    const auto pre = [&](const char* id, const char* name, const char* info, unsigned color, std::unique_ptr<Block> (*f)(const Spec&), float warm, float air) {
        out.push_back({id, name, info, Kind::Amp, color, 1,
                       {{"gain", "Gain", -12, 40, 6, "dB"}, {"lowcut", "Low cut", 20, 300, 80, "Hz"}, {"warmth", "Warmth", 0, 10, warm, ""}, {"body", "Body", -10, 10, 0, "dB"},
                        {"air", "Air", -6, 12, air, "dB"}, {"level", "Level", -30, 12, 0, "dB"}}, f});
    };
    pre("voice.clean", "Clean mic preamp", "The voice as it is", 0x4d6a80, &make<MicPre<0>>, 1, 2);
    pre("voice.tube", "Tube mic preamp", "Warm and close, a little silk", 0x8a4b38, &make<MicPre<1>>, 4, 3);
    pre("voice.console", "Console preamp", "The transformers of an old mixing desk: dense and forward", 0x3c5a4c, &make<MicPre<2>>, 5, 2);
    out.push_back({"voice.deesser", "De-esser", "Softens the S sounds", Kind::Dynamics, 0x7d8fb3, 1,
                   {{"freq", "Frequency", 3000, 10000, 5500, "Hz"}, {"threshold", "Threshold", -60, 0, -34, "dB"}, {"range", "Range", 0, 20, 8, "dB"}}, &make<DeEsser>});
    out.push_back({"voice.double", "Doubler", "As if sung twice, one on each side", Kind::Modulation, 0xb0628c, 1,
                   {{"mix", "Mix", 0, 100, 45, "%"}, {"time", "Time", 8, 60, 22, "ms"}, {"detune", "Detune", 0, 10, 4, ""}, {"width", "Width", 0, 100, 90, "%"}}, &make<Doubler>});
    out.push_back({"voice.radio", "Radio", "Telephone, megaphone, old wireless", Kind::Drive, 0x9b8a4a, 1,
                   {{"low", "Low cut", 100, 1000, 380, "Hz"}, {"high", "High cut", 1200, 9000, 3200, "Hz"}, {"grit", "Grit", 0, 10, 4, ""}, {"mix", "Mix", 0, 100, 100, "%"}}, &make<Radio>});
    out.push_back({"bass.drive", "Bass drive", "Saturates the top, keeps the low end", Kind::Drive, 0x35506e, 1,
                   {{"drive", "Drive", 0, 10, 5, ""}, {"tone", "Tone", 0, 10, 5, ""}, {"blend", "Blend", 0, 100, 65, "%"}, {"keep", "Keep under", 60, 400, 160, "Hz"},
                    {"level", "Level", 0, 10, 5, ""}}, &make<BassDrive>});
    out.push_back({"bass.pre", "Bass preamp", "Four bands and punch, straight into the desk", Kind::Filter, 0x5b4a7a, 1,
                   {{"bass", "Bass", -15, 15, 2, "dB"}, {"mid", "Low mids", -15, 15, -2, "dB"}, {"midfreq", "Low mid freq", 150, 900, 400, "Hz"}, {"high", "High mids", -15, 15, 1, "dB"},
                    {"treble", "Treble", -15, 15, 1, "dB"}, {"punch", "Punch", 0, 10, 4, ""}, {"level", "Level", -20, 12, 0, "dB"}}, &make<BassPre>});
}

} // namespace rt::rig
