// SPDX-License-Identifier: GPL-3.0-or-later
// Amplifiers and cabinets computed by SectorRig. An amplifier is a chain like the real ones: input, triode
// stages (each with its coupling capacitor, its cathode and grid behaviour), the tone stack computed from
// component values, then the power stage with its supply that sags, presence and resonance.
// Simplified models inspired by families of amplifiers: not measurements of a given one (for that: Nam.cpp).
#include <string>

#include "rig/Block.h"
#include "rig/Dsp.h"

namespace rt::rig {
namespace {

struct Stage { float gain, bias, hp, lp; };   // drive into the triode, its operating point, corners around it (Hz)
struct AmpDef {
    const char *id, *name, *info;
    unsigned color;
    float inHp;                    // input coupling: how tight the bass is before distortion
    float bright, brightHz;        // treble let through by the bright capacitor when the gain is low (dB)
    std::vector<Stage> stages;
    int toneAfter;                 // the tone stack comes after this many stages
    ToneStackParts tone;
    float power;                   // drive of the power stage at full master
    float asym, sag;               // single-ended (1) or push-pull (0); softness of the supply
    float outDb;                   // measured so that every amplifier is about as loud (tests/test_rig.cpp)
};

constexpr double k = 1e3, M = 1e6, p = 1e-12, nF = 1e-9;
const ToneStackParts kUs{250 * k, 250 * k, 10 * k, 100 * k, 250 * p, 100 * nF, 47 * nF};
const ToneStackParts kUk{250 * k, 1 * M, 25 * k, 33 * k, 470 * p, 22 * nF, 22 * nF};
const ToneStackParts kUkOld{250 * k, 1 * M, 25 * k, 56 * k, 250 * p, 22 * nF, 22 * nF};
const ToneStackParts kHigh{250 * k, 250 * k, 25 * k, 47 * k, 500 * p, 20 * nF, 20 * nF};
const ToneStackParts kTweed{250 * k, 1 * M, 25 * k, 56 * k, 250 * p, 20 * nF, 20 * nF};
const ToneStackParts kChime{1 * M, 1 * M, 10 * k, 100 * k, 50 * p, 22 * nF, 22 * nF};
const ToneStackParts kBass{250 * k, 500 * k, 25 * k, 68 * k, 330 * p, 47 * nF, 33 * nF};

const std::vector<AmpDef>& amps() {
    static const std::vector<AmpDef> list = {
        {"amp.us-clean", "Clean US 65", "Two channels of American clean: scooped, sparkling, loads of headroom", 0x3a4652, 30, 7, 1800,
         {{1.6f, .10f, 20, 14000}, {1.5f, .05f, 15, 16000}}, 1, kUs, .9f, .05f, .15f, -0.6f},
        {"amp.us-tweed", "Tweed 5 W", "A tiny single-ended combo: breaks up early, warm and compressed", 0xb98d4f, 35, 2, 1500,
         {{3.5f, .22f, 25, 9000}, {4.0f, .18f, 30, 8500}}, 1, kTweed, 2.2f, 1, .55f, -12.5f},
        {"amp.us-bassman", "Tweed 4x10 45 W", "The end of the 1950s: round, punchy, growls when pushed", 0xa67c42, 30, 3, 1600,
         {{2.6f, .15f, 20, 11000}, {3.0f, .12f, 25, 11000}}, 2, kTweed, 1.7f, .1f, .35f, -10.8f},
        {"amp.uk-chime", "Chime UK 30 W", "British chime: bright, jangling, compresses softly", 0x6b3b30, 60, 6, 2200,
         {{3.0f, .16f, 60, 14000}, {3.0f, .12f, 45, 13000}}, 1, kChime, 2.0f, .45f, .45f, -9.1f},
        {"amp.uk-68", "Crunch UK 68", "British rock at full volume: open crunch that follows the picking", 0xb08a2e, 55, 6, 1400,
         {{4.0f, .14f, 45, 11000}, {4.5f, .16f, 40, 10000}}, 2, kUkOld, 2.3f, .06f, .3f, -15.3f},
        {"amp.uk-82", "Lead UK 82", "One more cascaded stage: the hard rock of the 1980s, biting mids", 0x2b2b2e, 90, 5, 1200,
         {{5.0f, .14f, 90, 10000}, {5.5f, .28f, 110, 9000}, {3.5f, .14f, 45, 10000}}, 3, kUk, 1.7f, .05f, .2f, -18.0f},
        {"amp.uk-silver", "Rock UK 100 W", "A hotter British head, thick low mids", 0x8b9096, 70, 4, 1100,
         {{5.5f, .12f, 70, 9500}, {6.5f, .24f, 90, 8500}, {4.0f, .15f, 40, 9500}}, 3, kUk, 2.0f, .05f, .28f, -18.3f},
        {"amp.us-lead", "Lead California 85", "Tone stack before the gain: singing sustain, liquid leads", 0x8a5a36, 80, 4, 1500,
         {{3.0f, .12f, 60, 12000}, {6.0f, .16f, 140, 8500}, {5.5f, .22f, 120, 7500}, {2.5f, .1f, 30, 9000}}, 1, kUs, 1.4f, .05f, .2f, -14.7f},
        {"amp.us-rect", "High gain US 92", "Huge low end and saturated wall of sound", 0x55585e, 75, 3, 1000,
         {{5.0f, .16f, 70, 9500}, {7.0f, .30f, 95, 8000}, {6.0f, .2f, 80, 8000}, {3.0f, .12f, 30, 9500}}, 4, kHigh, 1.8f, .05f, .45f, -16.7f},
        {"amp.us-block", "High gain US 91", "Tight, aggressive, very saturated: metal rhythm", 0x1f2a24, 130, 3, 1200,
         {{6.0f, .14f, 130, 9500}, {8.0f, .28f, 170, 8000}, {7.0f, .22f, 120, 7500}, {3.5f, .12f, 45, 9000}}, 4, kHigh, 1.5f, .04f, .12f, -17.9f},
        {"amp.de-97", "High gain DE 97", "German precision: dry, tight, clear under heavy saturation", 0x3d1f22, 150, 2, 1400,
         {{6.0f, .1f, 150, 11000}, {7.5f, .22f, 190, 9500}, {6.0f, .16f, 130, 9000}, {3.0f, .1f, 45, 11000}}, 4, kHigh, 1.2f, .03f, .06f, -17.1f},
        {"amp.boutique", "Boutique 50 W", "Between clean and lead, very sensitive to the guitar's volume", 0x6d5a78, 50, 4, 1700,
         {{3.0f, .14f, 45, 12000}, {4.0f, .16f, 60, 10500}, {3.0f, .12f, 45, 10500}}, 1, kUs, 1.8f, .06f, .3f, -14.4f},
        {"amp.jazz", "Clean transistor 120 W", "No tube at all: perfectly clean at any level", 0x5e666b, 25, 2, 2500,
         {{.35f, 0, 10, 19000}}, 1, kUs, .3f, 0, 0, 21.3f},
        {"amp.bass-tube", "Bass tubes 300 W", "The big bass head: round, deep, growls with gain", 0x24364a, 18, 3, 900,
         {{2.2f, .14f, 10, 7500}, {2.6f, .14f, 12, 7000}}, 1, kBass, 1.5f, .05f, .3f, -10.3f},
        {"amp.bass-combo", "Bass combo 60s 30 W", "The studio combo of the 1960s: warm, short, fits in any mix", 0x6b5a44, 30, 2, 900,
         {{2.6f, .16f, 22, 5200}, {2.8f, .16f, 25, 5000}}, 1, kBass, 2.0f, .15f, .5f, -11.7f},
        {"amp.bass-uk", "Bass UK 200 W", "British head: mids that cut, saturates like a guitar", 0x9a7b2f, 35, 4, 1300,
         {{3.6f, .14f, 28, 9000}, {4.0f, .16f, 32, 8500}}, 2, kUkOld, 2.0f, .05f, .3f, -15.4f},
        {"amp.bass-metal", "Bass high gain 400 W", "Grinding and saturated, for the pick", 0x33363c, 45, 4, 1500,
         {{4.5f, .14f, 45, 10000}, {5.5f, .22f, 60, 9000}, {3.0f, .12f, 28, 9500}}, 3, kHigh, 1.5f, .05f, .15f, -17.8f},
        {"amp.bass-modern", "Bass modern 500 W", "Clean, fast and tight, for slap and fingers", 0x2f4a45, 20, 5, 1500,
         {{.7f, .04f, 10, 15000}}, 1, kBass, .5f, 0, .03f, 6.5f},
    };
    return list;
}
const AmpDef& ampDef(const std::string& id) {
    for (const AmpDef& a : amps()) if (id == a.id) return a;
    return amps().front();
}

// A triode: soft on one side (cut-off), harder on the other (grid current), which moves its operating point
// when it is driven for long: the "bloom" of a tube amplifier.
struct Triode {
    float bias = 0, shift = 0, rel = 0;
    void prepare(float b, double rate) { bias = b; rel = static_cast<float>(1 - std::exp(-1 / (0.03 * rate))); shift = 0; }
    // tanh on the cut-off side, a harder saturation towards the grid
    static float shape(float x) { return x > 0 ? 0.8f * std::tanh(1.25f * x) : std::tanh(x); }
    float run(float x) {
        const float b = bias - shift, y = shape(x + b) - shape(b);
        shift += rel * (0.22f * std::max(0.0f, x + b - .6f) / (1 + std::fabs(x)) - shift);
        return y;
    }
};

class AmpBlock : public Block {
public:
    explicit AmpBlock(const Spec& s) : Block(s), m_def(ampDef(s.id)), m_tri(m_def.stages.size()), m_hp(m_tri.size()), m_lp(m_tri.size()) {}
    void prepare(double rate) override {
        m_rate = rate;
        const double os = rate * Oversampler::kFactor;
        m_in.highpass(m_def.inHp, .6, rate);
        m_in.reset();
        for (size_t i = 0; i < m_tri.size(); ++i) {
            m_tri[i].prepare(m_def.stages[i].bias, os);
            m_hp[i].set(m_def.stages[i].hp, os); m_hp[i].reset();
            m_lp[i].set(m_def.stages[i].lp, os); m_lp[i].reset();
        }
        m_os.reset(); m_tone.reset(); m_bright.reset(); m_pres.reset(); m_res.reset(); m_dc.set(12, os); m_dc.reset();
        m_sag.set(8, 120, os);
        m_gain = m_master = -1;
        for (float& v : m_seen) v = -1;
    }
    void process(const float* const* in, float* out, int n) override {
        // gain, bass, middle, treble, presence, resonance, master, sag, volume
        float v[8];
        for (int i = 0; i < 7; ++i) v[i] = value(i) / 10;
        const size_t last = spec().params.size() - 1;   // no sag knob on a stiff supply
        v[7] = last == 8 ? value(7) / 10 : .5f;
        if (v[1] != m_seen[1] || v[2] != m_seen[2] || v[3] != m_seen[3])
            m_tone.set(m_def.tone, std::exp((v[1] - 1) * 3.4), .02 + .98 * v[2], .01 + .98 * v[3], m_rate * Oversampler::kFactor);
        if (v[0] != m_seen[0]) m_bright.shelf(true, m_def.brightHz, m_def.bright * (1 - v[0]), m_rate);
        if (v[4] != m_seen[4]) m_pres.shelf(true, 2600, (v[4] - .4) * 11, m_rate);
        if (v[5] != m_seen[5]) m_res.peak(95, .8, (v[5] - .4) * 11, m_rate);
        std::copy_n(v, 8, m_seen);
        // Audio taper of the pots. The guitar comes in at about 0.1 to 0.5.
        const float gain = (m_def.stages.size() > 3 ? .05f : .25f) + 11 * v[0] * v[0] * (.35f + .65f * v[0]), master = .12f + 1.6f * v[6] * v[6];
        if (m_gain < 0) { m_gain = gain; m_master = master; }
        const float sag = m_def.sag * v[7] * 2, vol = dbToGain(value(last) + m_def.outDb);
        const size_t count = m_tri.size();
        const float makeup = 1 / (.35f + .65f * std::min(1.0f, master));
        for (int i = 0; i < n; ++i) {
            m_gain += .002f * (gain - m_gain);
            m_master += .002f * (master - m_master);
            float x = m_bright.run(m_in.run(.5f * (in[0][2 * i] + in[0][2 * i + 1])));
            x = m_os.run(x, [&](float s) {
                s *= m_gain;
                for (size_t t = 0; t < count; ++t) {
                    if (t == static_cast<size_t>(m_def.toneAfter)) s = m_tone.run(s) * 3.2f;
                    s = m_tri[t].run(s * m_def.stages[t].gain);
                    s = m_lp[t].run(s);
                    s -= m_hp[t].run(s);
                }
                if (static_cast<size_t>(m_def.toneAfter) >= count) s = m_tone.run(s) * 3.2f;
                // Power stage: its supply drops under load, the push-pull pair clips both sides alike.
                s *= m_def.power * m_master;
                s /= 1 + sag * m_sag.run(s);
                const float b = .3f * m_def.asym;
                s = std::tanh(s + b) - std::tanh(b);
                return s - m_dc.run(s);
            });
            x = m_res.run(m_pres.run(x)) * vol * makeup;
            out[2 * i] = out[2 * i + 1] = x;
        }
    }
private:
    const AmpDef& m_def;
    double m_rate = 48000;
    Oversampler m_os;
    Biquad m_in, m_bright, m_pres, m_res;
    ToneStack m_tone;
    std::vector<Triode> m_tri;
    std::vector<OnePole> m_hp, m_lp;
    OnePole m_dc;
    Envelope m_sag;
    float m_gain = -1, m_master = -1, m_seen[8]{};
};

// --- Cabinets: the resonance of the box, the voice of the speaker (its peaks and its steep fall), then the
// microphone. Filters, not measurements: load an impulse response for those.
struct Peak { float hz, q, db; };
struct CabDef {
    const char *id, *name, *info;
    float low, lowQ;           // under this the box gives nothing
    std::vector<Peak> peaks;
    float high, highQ;         // over this the speaker falls (24 dB per octave)
    float outDb;
};
const std::vector<CabDef>& cabs() {
    static const std::vector<CabDef> list = {
        {"cab.1x8", "1x8 small combo", "Boxy and mid-forward", 130, 1.1f, {{420, 1, 4}, {1100, 1.2f, 2}, {2600, 1.6f, 4}}, 4600, .8f, 0},
        {"cab.1x12-open", "1x12 open back", "American combo, airy", 95, 1.0f, {{180, 1, 2}, {450, .8f, -3}, {2700, 1.3f, 5}}, 5200, .9f, 0},
        {"cab.2x12-open", "2x12 open back", "Wide and clear clean sounds", 85, 1.0f, {{160, 1, 2.5f}, {500, .8f, -3.5f}, {2900, 1.2f, 5.5f}}, 5500, .9f, 0},
        {"cab.2x12-blue", "2x12 British chime", "Bell-like upper mids", 90, .9f, {{210, 1, 2}, {900, 1, -2}, {2300, 1.4f, 5}, {4200, 2, 4}}, 6200, .9f, 0},
        {"cab.4x10", "4x10 tweed", "Fast, punchy, bright", 85, 1.1f, {{150, 1, 2}, {600, .9f, -2}, {3300, 1.4f, 5}}, 5600, .9f, 0},
        {"cab.4x12-green", "4x12 vintage 25 W", "The British stack: warm, rounded top", 80, 1.2f, {{125, 1.2f, 4}, {420, .9f, -2.5f}, {1700, 1.2f, 2.5f}, {2700, 1.8f, 4}}, 4700, .9f, 0},
        {"cab.4x12-v", "4x12 modern 60 W", "Forward upper mids, made for high gain", 78, 1.2f, {{115, 1.3f, 4.5f}, {420, .9f, -3.5f}, {1500, 1.5f, 2}, {2400, 1.8f, 5.5f}}, 5000, 1.0f, 0},
        {"cab.4x12-over", "4x12 oversized", "Deep and scooped, heavy rhythm", 62, 1.3f, {{92, 1.3f, 5.5f}, {480, .8f, -5}, {2500, 1.6f, 5}}, 5000, 1.0f, 0},
        {"cab.1x15", "1x15 bass", "Old school, round bass", 48, 1.0f, {{85, 1, 4}, {500, .9f, -2}, {1500, 1.2f, 1.5f}}, 2800, .8f, 0},
        {"cab.1x12-bass", "1x12 bass combo", "Compact and warm", 62, 1.0f, {{105, 1, 3}, {420, .9f, -1.5f}, {1300, 1.2f, 2}}, 3400, .8f, 0},
        {"cab.2x10-bass", "2x10 bass", "Quick, forward mids", 65, 1.0f, {{105, 1, 2.5f}, {600, .9f, 1}, {2400, 1.1f, 3}}, 5200, .8f, 0},
        {"cab.4x10-bass", "4x10 bass with tweeter", "Tight and detailed bass", 55, .9f, {{95, 1, 2.5f}, {450, .9f, -2.5f}, {2200, 1, 2}}, 9000, .7f, 0},
        {"cab.8x10", "8x10 bass", "The bass fridge: punch in the low mids", 58, 1.1f, {{110, 1, 3.5f}, {380, .8f, -1.5f}, {900, 1.2f, 2}, {2300, 1.3f, 3}}, 4300, .8f, 0},
    };
    return list;
}
const CabDef& cabDef(const std::string& id) {
    for (const CabDef& c : cabs()) if (id == c.id) return c;
    return cabs().front();
}

class CabBlock : public Block {
public:
    explicit CabBlock(const Spec& s) : Block(s), m_def(cabDef(s.id)) {}
    void prepare(double rate) override {
        m_rate = rate;
        m_room.prepare(static_cast<size_t>(rate * .05));
        for (auto& f : m_f) f.reset();
        m_pos = m_dist = -1;
    }
    void process(const float* const* in, float* out, int n) override {
        const float pos = value(0) / 10, dist = value(1) / 100, room = value(2) / 10, level = dbToGain(value(3) + m_def.outDb);
        if (pos != m_pos || dist != m_dist) {
            m_pos = pos; m_dist = dist;
            size_t i = 0;
            m_f[i++].highpass(m_def.low, m_def.lowQ, m_rate);
            m_f[i++].shelf(false, 180, (1 - dist) * 4 - 2, m_rate);               // proximity effect
            for (const Peak& q : m_def.peaks) m_f[i++].peak(q.hz, q.q, q.db, m_rate);
            m_f[i++].shelf(true, 1900, 3 - pos * 11, m_rate);                     // centre of the cone: bright; edge: dark
            const double top = m_def.high * (1.12 - .35 * pos);
            m_f[i++].lowpass(top, m_def.highQ, m_rate);
            m_f[i++].lowpass(top * 1.25, .75, m_rate);
            m_count = i;
        }
        const float a = .0031f * static_cast<float>(m_rate), b = .0117f * static_cast<float>(m_rate), c = .0173f * static_cast<float>(m_rate);
        for (int i = 0; i < n; ++i) {
            float x = .5f * (in[0][2 * i] + in[0][2 * i + 1]);
            for (size_t f = 0; f < m_count; ++f) x = m_f[f].run(x);
            m_room.write(x);
            const float e = m_room.read(a) * .5f;   // first reflections, not the same on each side
            out[2 * i] = (x + room * (e + .4f * m_room.read(b))) * level;
            out[2 * i + 1] = (x + room * (.6f * e + .45f * m_room.read(c))) * level;
        }
    }
private:
    const CabDef& m_def;
    double m_rate = 48000;
    Biquad m_f[12];
    size_t m_count = 0;
    DelayLine m_room;
    float m_pos = -1, m_dist = -1;
};

} // namespace

std::unique_ptr<Block> makeAmp(const Spec& s) { return std::make_unique<AmpBlock>(s); }
std::unique_ptr<Block> makeCab(const Spec& s) { return std::make_unique<CabBlock>(s); }

void addAmps(std::vector<Spec>& out) {
    for (const AmpDef& a : amps()) {
        const float gain = a.stages.size() > 2 ? 5.5f : 4.5f;
        Spec s{a.id, a.name, a.info, Kind::Amp, a.color, 1,
                       {{"gain", "Gain", 0, 10, gain, ""}, {"bass", "Bass", 0, 10, 5, ""}, {"mid", "Middle", 0, 10, 5, ""},
                        {"treble", "Treble", 0, 10, 5.5f, ""}, {"presence", "Presence", 0, 10, 4.5f, ""}, {"resonance", "Resonance", 0, 10, 4, ""},
                        {"master", "Master", 0, 10, 5, ""}, {"sag", "Sag", 0, 10, 5, ""}, {"level", "Level", -30, 12, 0, "dB"}},
                       &makeAmp};
        if (a.sag < .05f) s.params.erase(s.params.begin() + 7);
        out.push_back(std::move(s));
    }
    out.push_back({"nam", "NAM capture", "A real amplifier or pedal, captured with Neural Amp Modeler (.nam file)", Kind::Amp, 0x7a2f3a, 1,
                   {{"input", "Input", -20, 20, 0, "dB"}, {"level", "Level", -30, 20, 0, "dB"}}, &makeNam, true});
}

void addCabs(std::vector<Spec>& out) {
    for (const CabDef& c : cabs())
        out.push_back({c.id, c.name, c.info, Kind::Cab, 0x4a3b2c, 1,
                       {{"position", "Mic position", 0, 10, 4, ""}, {"distance", "Distance", 0, 100, 25, "%"}, {"room", "Room", 0, 10, 1, ""},
                        {"level", "Level", -30, 12, 0, "dB"}},
                       &makeCab});
    out.push_back({"ir", "Impulse response", "A real cabinet, from its impulse response (.wav file)", Kind::Cab, 0x35503c, 1,
                   {{"input", "Input", -20, 20, 0, "dB"}, {"level", "Level", -30, 20, 0, "dB"}}, &makeNam, true});
}

} // namespace rt::rig
