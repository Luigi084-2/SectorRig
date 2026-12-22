// SPDX-License-Identifier: GPL-3.0-or-later
// The pedals. Knobs go from 0 to 10 unless they have a unit.
#include "rig/Block.h"
#include "rig/Dsp.h"

namespace rt::rig {
namespace {

template <class T> std::unique_ptr<Block> make(const Spec& s) { return std::make_unique<T>(s); }

struct Lfo {
    double phase = 0;
    float run(float hz, double rate) {
        phase += hz / rate;
        if (phase >= 1) phase -= 1;
        return static_cast<float>(std::sin(2 * kPi * phase));
    }
};

class Pedal : public Block {
public:
    using Block::Block;
    void prepare(double rate) override { m_rate = rate; clear(); }
    virtual void clear() = 0;
protected:
    double m_rate = 48000;
};

// --- Drives: a filter, four times oversampled clipping, a tone knob. The five characters share the circuit.
template <int Type> class Drive : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override {
        m_os.reset(); m_pre.reset(); m_mid.reset(); m_post.reset(); m_dc.reset(); m_env = Envelope(); m_g = -1;
        const double os = m_rate * 4;
        m_env.set(2, 80, os);
        m_dc.set(15, os);
        static const double hp[] = {60, 480, 110, 180, 30, 40};
        m_pre.highpass(hp[Type], .6, m_rate);
        if (Type == 1) m_mid.peak(720, .7, 3, m_rate);
        if (Type == 3) m_mid.peak(650, .8, 5, m_rate);
        if (Type == 4) m_mid.peak(500, .7, -3, m_rate);
        if (Type == 0 || Type == 2 || Type == 5) m_mid.peak(900, .7, 1.5, m_rate);
    }
    void process(const float* const* in, float* out, int n) override {
        static const float lo[] = {1, 2, 5, 12, 25, 18}, hi[] = {24, 90, 220, 700, 900, 500};
        const float d = value(0) / 10, gain = lo[Type] * std::pow(hi[Type] / lo[Type], d), level = value(2) * value(2) / 25;
        m_post.lowpass(900 * std::pow(9.0, value(1) / 10.0), .65, m_rate);
        if (m_g < 0) m_g = gain;
        for (int i = 0; i < n; ++i) {
            m_g += .003f * (gain - m_g);
            const float dry = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            const float x = m_mid.run(m_pre.run(dry));
            float y = m_os.run(x, [&](float s) {
                s *= m_g;
                if constexpr (Type == 0) s = s > 0 ? std::tanh(s) : 1.3f * std::tanh(s / 1.3f);           // transparent: soft, uneven
                else if constexpr (Type == 1) s = s / std::sqrt(1 + s * s);                                // diodes in the loop: soft knee
                else if constexpr (Type == 2) s = s / std::pow(1 + std::fabs(s * s * s), 1.0f / 3);         // diodes to ground: harder
                else if constexpr (Type == 3) s = std::tanh(3 * std::tanh(s));                             // two stages
                else if constexpr (Type == 4) {                                                            // fuzz: the bias follows the playing
                    const float b = .25f - .35f * std::min(1.0f, m_env.run(s) * .25f);
                    s = std::clamp(s + b, -.55f, 1.0f);
                    s = std::tanh(1.8f * s);
                } else {                                                                                   // octave up: both halves folded
                    s = std::tanh(s);
                    s = 1.6f * std::fabs(s) - .5f;
                }
                return s - m_dc.run(s);
            });
            y = m_post.run(y) * .35f;
            if constexpr (Type == 1) y += dry * .5f;                                                       // the clean part of that circuit
            out[2 * i] = out[2 * i + 1] = y * level;
        }
    }
private:
    Oversampler m_os;
    Biquad m_pre, m_mid, m_post;
    OnePole m_dc;
    Envelope m_env;
    float m_g = -1;
};

class Boost : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { for (auto& f : m_f) f.reset(); }
    void process(const float* const* in, float* out, int n) override {
        const float g = dbToGain(value(0));
        for (auto& f : m_f) f.highpass(20 * std::pow(60.0, value(1) / 10.0), .5, m_rate);
        for (int i = 0; i < 2 * n; ++i) out[i] = m_f[i & 1].run(in[0][i]) * g;
    }
private:
    Biquad m_f[2];
};

class Gate : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { m_env.set(.5, 15, m_rate); m_g = 0; m_open = false; }
    void process(const float* const* in, float* out, int n) override {
        const float open = dbToGain(value(0)), close = open * .5f;   // 6 dB apart: no chattering
        const float up = static_cast<float>(1 - std::exp(-1 / (.001 * m_rate))), down = static_cast<float>(1 - std::exp(-1000 / (value(1) * m_rate)));
        for (int i = 0; i < n; ++i) {
            const float e = m_env.run(std::max(std::fabs(in[0][2 * i]), std::fabs(in[0][2 * i + 1])));
            m_open = m_open ? e > close : e > open;
            m_g += (m_open ? up : down) * ((m_open ? 1.0f : 0.0f) - m_g);
            out[2 * i] = in[0][2 * i] * m_g;
            out[2 * i + 1] = in[0][2 * i + 1] * m_g;
        }
    }
private:
    Envelope m_env;
    float m_g = 0;
    bool m_open = false;
};

class Compressor : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { m_env = Envelope(); }
    void process(const float* const* in, float* out, int n) override {
        const float th = value(0), ratio = value(1), mix = value(4) / 100, make = dbToGain(value(5));
        m_env.set(value(2), value(3), m_rate);
        for (int i = 0; i < n; ++i) {
            const float e = m_env.run(std::max(std::fabs(in[0][2 * i]), std::fabs(in[0][2 * i + 1])));
            const float over = 20 * std::log10(e + 1e-6f) - th;
            const float knee = over <= -3 ? 0 : over >= 3 ? over : (over + 3) * (over + 3) / 12;
            const float g = dbToGain(-knee * (1 - 1 / ratio)) * make;
            for (int c = 0; c < 2; ++c) out[2 * i + c] = in[0][2 * i + c] * (1 - mix + mix * g);
        }
    }
private:
    Envelope m_env;
};

class GraphicEq : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { for (auto& c : m_f) for (auto& f : c) f.reset(); }
    void process(const float* const* in, float* out, int n) override {
        static const double hz[7] = {100, 200, 400, 800, 1600, 3200, 6400};
        for (int b = 0; b < 7; ++b) for (auto& c : m_f) c[b].peak(hz[b], 1.1, value(b), m_rate);
        const float g = dbToGain(value(7));
        for (int i = 0; i < 2 * n; ++i) {
            float x = in[0][i];
            for (auto& f : m_f[i & 1]) x = f.run(x);
            out[i] = x * g;
        }
    }
private:
    Biquad m_f[2][7];
};

// Wah: a resonant filter moved by hand, by a wave or by the strength of the picking.
class Wah : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { m_f.reset(); m_env.set(8, 150, m_rate); m_lfo = Lfo(); }
    void process(const float* const* in, float* out, int n) override {
        const float q = 1.5f + value(4) * .6f;
        for (int i = 0; i < n; ++i) {
            const float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            const float e = m_env.run(x), w = m_lfo.run(value(3), m_rate);
            if ((m_n++ & 15) == 0) {
                const float at = std::clamp(value(0) / 10 + e * value(1) * .5f + w * value(2) / 20, 0.0f, 1.0f);
                m_f.bandpass(380 * std::pow(6.0, at), q, m_rate);
            }
            out[2 * i] = out[2 * i + 1] = m_f.run(x) * 2.2f;
        }
    }
private:
    Biquad m_f;
    Envelope m_env;
    Lfo m_lfo;
    unsigned m_n = 0;
};

// Chorus, flanger, vibrato: a short delay that moves, a little apart on each side.
template <int Type> class Swirl : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { for (auto& d : m_d) d.prepare(static_cast<size_t>(m_rate * .05)); m_fb[0] = m_fb[1] = 0; m_phase = 0; }
    void process(const float* const* in, float* out, int n) override {
        const float depth = value(1) / 10, mix = Type == 2 ? 1.0f : value(2) / 100, fb = Type == 1 ? value(3) / 100 : 0;
        const float base = (Type == 0 ? 11.0f : Type == 1 ? .6f : 4.0f) / 1000, sweep = (Type == 0 ? 4.0f : Type == 1 ? 4.5f : 2.0f) / 1000;
        for (int i = 0; i < n; ++i) {
            m_phase += value(0) / m_rate;
            if (m_phase >= 1) m_phase -= 1;
            for (int c = 0; c < 2; ++c) {
                const float x = in[0][2 * i + c];
                m_d[c].write(x + m_fb[c] * fb);
                const float s = .5f + .5f * static_cast<float>(std::sin(2 * kPi * (m_phase + (Type == 2 ? 0 : c * .25))));
                const float w = m_d[c].read((base + sweep * depth * s) * static_cast<float>(m_rate) + 1);
                m_fb[c] = w;
                out[2 * i + c] = x * (1 - mix) + w * mix;
            }
        }
    }
private:
    DelayLine m_d[2];
    float m_fb[2]{};
    double m_phase = 0;
};

class Phaser : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { for (auto& c : m_z) for (float& z : c) z = 0; m_fb[0] = m_fb[1] = 0; }
    void process(const float* const* in, float* out, int n) override {
        const float depth = value(1) / 10, fb = value(2) / 100, mix = value(3) / 100;
        for (int i = 0; i < n; ++i) {
            const float s = .5f + .5f * m_lfo.run(value(0), m_rate);
            const float f = 220 * std::exp(depth * s * 2.4f), t = static_cast<float>(kPi) * f / static_cast<float>(m_rate), a = (t - 1) / (t + 1);
            for (int c = 0; c < 2; ++c) {
                const float x = in[0][2 * i + c];
                float y = x + m_fb[c] * fb;
                for (float& z : m_z[c]) { const float o = a * y + z; z = y - a * o; y = o; }
                m_fb[c] = y;
                out[2 * i + c] = x * (1 - mix) + y * mix;
            }
        }
    }
private:
    float m_z[2][6]{}, m_fb[2]{};
    Lfo m_lfo;
};

class Tremolo : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override {}
    void process(const float* const* in, float* out, int n) override {
        const float depth = value(1) / 10, hard = 1 + value(2), pan = value(3) / 100;
        for (int i = 0; i < n; ++i) {
            const float s = m_lfo.run(value(0), m_rate), w = std::tanh(s * hard) / std::tanh(hard);
            out[2 * i] = in[0][2 * i] * (1 - depth * (.5f + .5f * w));
            out[2 * i + 1] = in[0][2 * i + 1] * (1 - depth * (.5f + .5f * w * (1 - 2 * pan)));
        }
    }
private:
    Lfo m_lfo;
};

// Octave down: the wave turned over one time out of two, as the old boxes do. One note at a time.
class Octaver : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override { m_lp.reset(); m_lp2.reset(); m_out.reset(); m_env.set(3, 60, m_rate); m_flip = 1; m_flip2 = 1; m_high = false; }
    void process(const float* const* in, float* out, int n) override {
        m_lp.lowpass(330, .7, m_rate); m_lp2.lowpass(330, .7, m_rate);
        m_out.lowpass(200 + value(3) * 120, .7, m_rate);
        for (int i = 0; i < n; ++i) {
            const float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]), l = m_lp2.run(m_lp.run(x)), e = m_env.run(l);
            if (!m_high && l > e * .25f && l > 1e-4f) { m_high = true; m_flip = -m_flip; if (m_flip > 0) m_flip2 = -m_flip2; }
            else if (m_high && l < -e * .25f) m_high = false;
            const float y = m_out.run(l * m_flip * value(1) / 5 + std::fabs(l) * m_flip2 * m_flip * value(2) / 5);
            out[2 * i] = in[0][2 * i] * value(0) / 10 + y;
            out[2 * i + 1] = in[0][2 * i + 1] * value(0) / 10 + y;
        }
    }
private:
    Biquad m_lp, m_lp2, m_out;
    Envelope m_env;
    float m_flip = 1, m_flip2 = 1;
    bool m_high = false;
};

// Digital or tape echo (the tape loses treble, saturates and drifts).
template <bool Tape> class Echo : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override {
        for (int c = 0; c < 2; ++c) { m_d[c].prepare(static_cast<size_t>(m_rate * 2.1)); m_lp[c].reset(); m_hp[c].reset(); }
        m_time = -1;
    }
    void process(const float* const* in, float* out, int n) override {
        const float target = value(0) / 1000 * static_cast<float>(m_rate), fb = value(1) / 100, mix = value(2) / 100, side = value(4) / 100;
        for (int c = 0; c < 2; ++c) { m_lp[c].set(Tape ? 900 + value(3) * 450 : 1500 + value(3) * 1600, m_rate); m_hp[c].set(Tape ? 120 : 30, m_rate); }
        if (m_time < 0) m_time = target;
        for (int i = 0; i < n; ++i) {
            m_time += .0002f * (target - m_time);
            const float drift = Tape ? 1 + .0012f * m_lfo.run(.9f, m_rate) + .0003f * m_lfo2.run(6.3f, m_rate) : 1;
            const float w[2] = {m_d[0].read(m_time * drift), m_d[1].read(m_time * drift)};
            const float mono = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            for (int c = 0; c < 2; ++c) {
                // Ping-pong: the echo goes in on the left and crosses at each turn.
                float x = (in[0][2 * i + c] * (1 - side) + (c == 0 ? mono * 1.4f * side : 0)) + fb * (w[c] * (1 - side) + w[1 - c] * side);
                x = m_lp[c].run(x);
                x -= m_hp[c].run(x);
                if (Tape) x = std::tanh(x * 1.2f) / 1.2f;
                m_d[c].write(x);
                out[2 * i + c] = in[0][2 * i + c] + w[c] * mix * 1.2f;
            }
        }
    }
private:
    DelayLine m_d[2];
    OnePole m_lp[2], m_hp[2];
    Lfo m_lfo, m_lfo2;
    float m_time = -1;
};

// Reverberation: eight delay lines mixed by a Householder matrix, after four diffusers. The spring version is
// shorter, narrower in frequency and chirps.
template <bool Spring> class Reverb : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override {
        static const double ms[8] = {29.7, 37.1, 41.1, 43.7, 53.3, 59.9, 67.1, 73.3};
        for (int i = 0; i < 8; ++i) { m_len[i] = static_cast<float>(ms[i] * (Spring ? .62 : 1) / 1000 * m_rate); m_d[i].prepare(static_cast<size_t>(m_len[i] * 1.6f + 40)); m_lp[i].reset(); }
        static const double ap[4] = {4.7, 3.6, 12.7, 9.3};
        for (int i = 0; i < 4; ++i) { m_apLen[i] = static_cast<float>(ap[i] / 1000 * m_rate); m_ap[i].prepare(static_cast<size_t>(m_apLen[i]) + 8); }
        for (float& z : m_chirp) z = 0;
        m_pre.prepare(static_cast<size_t>(m_rate * .16));
        m_hp.reset(); m_top.reset();
        m_hp.highpass(Spring ? 160 : 90, .7, m_rate);
        m_top.lowpass(Spring ? 4200 : 12000, .7, m_rate);
    }
    void process(const float* const* in, float* out, int n) override {
        const float t60 = (Spring ? .5f : .3f) + value(0) * value(0) * (Spring ? .035f : .09f), mix = value(3) / 100;
        const float size = Spring ? 1 : .6f + value(2) / 10 * .9f;
        const float drip = value(2) * .075f;
        float g[8];
        for (int i = 0; i < 8; ++i) {
            g[i] = std::pow(10.0f, -3 * m_len[i] * size / (t60 * static_cast<float>(m_rate)));
            m_lp[i].set(1200 * std::pow(11.0, value(1) / 10.0), m_rate);
        }
        const float pre = Spring ? 1 : 1 + value(4) / 1000 * static_cast<float>(m_rate);
        for (int i = 0; i < n; ++i) {
            m_pre.write(.5f * (in[0][2 * i] + in[0][2 * i + 1]));
            float x = m_top.run(m_hp.run(m_pre.read(pre)));
            if (Spring) for (float& z : m_chirp) { const float o = -drip * x + z; z = x + drip * o; x = o; }   // low notes arrive later
            for (int a = 0; a < 4; ++a) {
                const float d = m_ap[a].read(m_apLen[a]), v = x + .6f * d;
                m_ap[a].write(v);
                x = d - .6f * v;
            }
            float w[8], sum = 0;
            for (int l = 0; l < 8; ++l) {
                const float mod = l < 2 ? 3 * m_lfo[l].run(.31f + .17f * l, m_rate) : 0;
                sum += w[l] = m_lp[l].run(m_d[l].read(m_len[l] * size + 4 + mod)) * g[l];
            }
            for (int l = 0; l < 8; ++l) m_d[l].write(x + w[l] - .25f * sum);
            const float left = w[0] - w[2] + w[4] - w[6], right = w[1] - w[3] + w[5] - w[7];
            out[2 * i] = in[0][2 * i] + left * mix * .8f;
            out[2 * i + 1] = in[0][2 * i + 1] + right * mix * .8f;
        }
    }
private:
    DelayLine m_d[8], m_ap[4], m_pre;
    OnePole m_lp[8];
    Biquad m_hp, m_top;
    Lfo m_lfo[2];
    float m_len[8]{}, m_apLen[4]{}, m_chirp[24]{};
};

class Mixer : public Pedal {
public:
    using Pedal::Pedal;
    void clear() override {}
    void process(const float* const* in, float* out, int n) override {
        float g[2][2];
        for (int k = 0; k < 2; ++k) {
            const float v = dbToGain(value(2 * k)), a = (value(2 * k + 1) / 100 + 1) * static_cast<float>(kPi) / 4;
            g[k][0] = v * std::cos(a) * 1.4142f;
            g[k][1] = v * std::sin(a) * 1.4142f;
        }
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c) out[2 * i + c] = in[0][2 * i + c] * g[0][c] + in[1][2 * i + c] * g[1][c];
    }
};

} // namespace

void addPedals(std::vector<Spec>& out) {
    const auto drive = [&](const char* id, const char* name, const char* info, unsigned color, std::unique_ptr<Block> (*f)(const Spec&), float g) {
        out.push_back({id, name, info, Kind::Drive, color, 1, {{"drive", "Drive", 0, 10, g, ""}, {"tone", "Tone", 0, 10, 5.5f, ""}, {"level", "Level", 0, 10, 5, ""}}, f});
    };
    out.push_back({"gate", "Noise gate", "Silence between the notes", Kind::Dynamics, 0x4b5563, 1,
                   {{"threshold", "Threshold", -80, -10, -55, "dB"}, {"release", "Release", 5, 500, 80, "ms"}}, &make<Gate>});
    out.push_back({"comp", "Compressor", "Evens out the playing, longer notes", Kind::Dynamics, 0x2f6fb0, 1,
                   {{"threshold", "Threshold", -60, 0, -28, "dB"}, {"ratio", "Ratio", 1, 20, 4, ""}, {"attack", "Attack", .1f, 100, 8, "ms"},
                    {"release", "Release", 10, 1000, 150, "ms"}, {"mix", "Mix", 0, 100, 100, "%"}, {"gain", "Gain", 0, 24, 5, "dB"}}, &make<Compressor>});
    out.push_back({"boost", "Boost", "Pushes the amplifier; tightens the bass on demand", Kind::Drive, 0xc9ccd1, 1,
                   {{"gain", "Gain", -12, 30, 8, "dB"}, {"tight", "Tight", 0, 10, 0, ""}}, &make<Boost>});
    drive("drive.soft", "Soft drive", "Transparent, close to the guitar", 0xd9b24c, &make<Drive<0>>, 4);
    drive("drive.mid", "Mid drive", "Mids forward, tightens a pushed amplifier", 0x3e9b5f, &make<Drive<1>>, 4);
    drive("drive.dist", "Distortion", "The hard-edged rock distortion", 0xe07a2c, &make<Drive<2>>, 5);
    drive("drive.metal", "Metal distortion", "Two stages, very saturated", 0x2a2a30, &make<Drive<3>>, 5);
    drive("drive.fuzz", "Fuzz", "Woolly and unruly, cleans up with the guitar's volume", 0xb23a48, &make<Drive<4>>, 6);
    drive("drive.octave", "Octave fuzz", "Fuzz with the octave above", 0x6b3fa0, &make<Drive<5>>, 6);
    out.push_back({"eq", "Graphic EQ", "Seven bands", Kind::Filter, 0x55606e, 1,
                   {{"100", "100 Hz", -15, 15, 0, "dB"}, {"200", "200 Hz", -15, 15, 0, "dB"}, {"400", "400 Hz", -15, 15, 0, "dB"}, {"800", "800 Hz", -15, 15, 0, "dB"},
                    {"1600", "1.6 kHz", -15, 15, 0, "dB"}, {"3200", "3.2 kHz", -15, 15, 0, "dB"}, {"6400", "6.4 kHz", -15, 15, 0, "dB"}, {"level", "Level", -15, 15, 0, "dB"}}, &make<GraphicEq>});
    out.push_back({"wah", "Wah", "By hand, automatic, or following the picking", Kind::Filter, 0x1f1f24, 1,
                   {{"position", "Position", 0, 10, 3, ""}, {"touch", "Touch", 0, 10, 5, ""}, {"wave", "Wave", 0, 10, 0, ""}, {"rate", "Rate", .1f, 8, 1.5f, "Hz"},
                    {"peak", "Peak", 0, 10, 5, ""}}, &make<Wah>});
    out.push_back({"octaver", "Octaver", "One and two octaves below, one note at a time", Kind::Filter, 0x7a4b2a, 1,
                   {{"dry", "Dry", 0, 10, 10, ""}, {"oct1", "Octave 1", 0, 10, 6, ""}, {"oct2", "Octave 2", 0, 10, 0, ""}, {"tone", "Tone", 0, 10, 4, ""}}, &make<Octaver>});
    out.push_back({"chorus", "Chorus", "Wide and shimmering", Kind::Modulation, 0x5aa9c9, 1,
                   {{"rate", "Rate", .05f, 6, .8f, "Hz"}, {"depth", "Depth", 0, 10, 4, ""}, {"mix", "Mix", 0, 100, 45, "%"}}, &make<Swirl<0>>});
    out.push_back({"flanger", "Flanger", "The jet plane", Kind::Modulation, 0x8c5fb8, 1,
                   {{"rate", "Rate", .02f, 5, .25f, "Hz"}, {"depth", "Depth", 0, 10, 7, ""}, {"mix", "Mix", 0, 100, 50, "%"}, {"feedback", "Feedback", -90, 90, 55, "%"}}, &make<Swirl<1>>});
    out.push_back({"phaser", "Phaser", "Six stages, slow or bubbling", Kind::Modulation, 0xd98e32, 1,
                   {{"rate", "Rate", .02f, 8, .5f, "Hz"}, {"depth", "Depth", 0, 10, 8, ""}, {"feedback", "Feedback", 0, 85, 30, "%"}, {"mix", "Mix", 0, 100, 50, "%"}}, &make<Phaser>});
    out.push_back({"vibrato", "Vibrato", "The pitch wavers", Kind::Modulation, 0x3f8f8a, 1,
                   {{"rate", "Rate", .2f, 10, 4.5f, "Hz"}, {"depth", "Depth", 0, 10, 3, ""}}, &make<Swirl<2>>});
    out.push_back({"tremolo", "Tremolo", "The volume wavers, across both sides on demand", Kind::Modulation, 0x6f9a3e, 1,
                   {{"rate", "Rate", .3f, 14, 5, "Hz"}, {"depth", "Depth", 0, 10, 6, ""}, {"shape", "Shape", 0, 10, 1, ""}, {"pan", "Stereo", 0, 100, 0, "%"}}, &make<Tremolo>});
    out.push_back({"delay", "Digital delay", "Clean echoes, ping-pong on demand", Kind::Time, 0x3558a8, 1,
                   {{"time", "Time", 20, 2000, 380, "ms"}, {"feedback", "Feedback", 0, 95, 35, "%"}, {"mix", "Mix", 0, 100, 30, "%"}, {"tone", "Tone", 0, 10, 7, ""},
                    {"pingpong", "Ping-pong", 0, 100, 0, "%"}}, &make<Echo<false>>});
    out.push_back({"tape", "Tape echo", "Echoes that darken, saturate and drift", Kind::Time, 0x8a6b45, 1,
                   {{"time", "Time", 40, 1000, 320, "ms"}, {"feedback", "Feedback", 0, 105, 40, "%"}, {"mix", "Mix", 0, 100, 30, "%"}, {"tone", "Tone", 0, 10, 5, ""},
                    {"pingpong", "Ping-pong", 0, 100, 0, "%"}}, &make<Echo<true>>});
    out.push_back({"spring", "Spring reverb", "The springs of old combos", Kind::Time, 0x4f7a78, 1,
                   {{"decay", "Decay", 0, 10, 5, ""}, {"tone", "Tone", 0, 10, 6, ""}, {"drip", "Drip", 0, 10, 6, ""}, {"mix", "Mix", 0, 100, 25, "%"}}, &make<Reverb<true>>});
    out.push_back({"reverb", "Reverb", "From the small room to the cathedral", Kind::Time, 0x39406b, 1,
                   {{"decay", "Decay", 0, 10, 4.5f, ""}, {"tone", "Tone", 0, 10, 6, ""}, {"size", "Size", 0, 10, 5, ""}, {"mix", "Mix", 0, 100, 25, "%"},
                    {"predelay", "Pre-delay", 0, 150, 15, "ms"}}, &make<Reverb<false>>});
    out.push_back({"voice.plate", "Plate reverb", "Dense and bright, made for the voice", Kind::Time, 0x8f979f, 1,
                   {{"decay", "Decay", 0, 10, 4, ""}, {"tone", "Tone", 0, 10, 8, ""}, {"size", "Size", 0, 10, 2, ""}, {"mix", "Mix", 0, 100, 22, "%"},
                    {"predelay", "Pre-delay", 0, 150, 28, "ms"}}, &make<Reverb<false>>});
    out.push_back({"mixer", "Mixer", "Joins two paths: two amplifiers, a clean and a dirty sound...", Kind::Tool, 0x9aa1a9, 2,
                   {{"a", "Level A", -40, 12, -3, "dB"}, {"apan", "Pan A", -100, 100, 0, "%"}, {"b", "Level B", -40, 12, -3, "dB"}, {"bpan", "Pan B", -100, 100, 0, "%"}}, &make<Mixer>});
}

} // namespace rt::rig
