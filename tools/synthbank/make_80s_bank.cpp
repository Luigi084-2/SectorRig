// SPDX-License-Identifier: GPL-3.0-or-later
// Ritournelle 80s: a SoundFont 2 bank of synthesizer sounds in the spirit of the 1980s, computed here from
// nothing (no recording of anyone's instrument): band-limited analog waveforms (saw, square, pulse, triangle,
// a vowel-like wave) played through the SoundFont filter and envelopes, detuned layers for the width of the
// polysynths and string machines, and FM tones (electric piano, bass, bells, mallet) synthesized the way a
// two-operator FM synthesizer does it.
//
// Usage: make_80s_bank <output.sf2>. Deterministic: the same file every time. Run by CMake at build time.
//
// The file follows the SoundFont 2.01 specification (E-mu Systems / Creative Technology): RIFF "sfbk" with
// INFO, sdta (16-bit samples, each followed by 46 zero samples) and pdta (presets, instruments, samples).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 44100;

// ---------------------------------------------------------------- SoundFont generators (SF2.01, 8.1.2)
enum Gen : uint16_t {
    StartAddrsOffset = 0,
    ModLfoToPitch = 5,
    VibLfoToPitch = 6,
    InitialFilterFc = 8,
    InitialFilterQ = 9,
    ModLfoToFilterFc = 10,
    ModEnvToFilterFc = 11,
    ModLfoToVolume = 13,
    ChorusSend = 15,
    ReverbSend = 16,
    Pan = 17,
    DelayModLfo = 21,
    FreqModLfo = 22,
    DelayVibLfo = 23,
    FreqVibLfo = 24,
    AttackModEnv = 26,
    DecayModEnv = 28,
    SustainModEnv = 29,
    ReleaseModEnv = 30,
    AttackVolEnv = 34,
    HoldVolEnv = 35,
    DecayVolEnv = 36,
    SustainVolEnv = 37,
    ReleaseVolEnv = 38,
    KeynumToVolEnvDecay = 40,
    Instrument = 41,
    KeyRange = 43,
    InitialAttenuation = 48,
    CoarseTune = 51,
    FineTune = 52,
    SampleId = 53,
    SampleModes = 54,
};

int16_t timecents(double seconds) {
    if (seconds <= 0.001) return -12000;
    return static_cast<int16_t>(std::lround(1200.0 * std::log2(seconds)));
}
int16_t absCents(double hz) { return static_cast<int16_t>(std::lround(1200.0 * std::log2(hz / 8.176))); }
double midiHz(double key) { return 440.0 * std::pow(2.0, (key - 69.0) / 12.0); }

struct GenVal {
    uint16_t op;
    uint16_t amount;
};
GenVal gen(Gen g, int value) { return {g, static_cast<uint16_t>(static_cast<int16_t>(value))}; }
GenVal range(int lo, int hi) { return {KeyRange, static_cast<uint16_t>((hi & 0xFF) << 8 | (lo & 0xFF))}; }

struct SampleHeader {
    std::string name;
    uint32_t start, end, loopStart, loopEnd;
    uint8_t root;
    int8_t correction;
};

struct Zone {
    std::vector<GenVal> gens;   // keyRange first, sampleId / instrument last (added by the writer)
};

struct InstrumentDef {
    std::string name;
    std::vector<Zone> zones;   // the first one may be global (no sample)
};

struct PresetDef {
    std::string name;
    int program;
    int instrument;
};

// ---------------------------------------------------------------- samples
std::vector<int16_t> g_data;          // every sample, one after the other
std::vector<SampleHeader> g_samples;

// Adds a sample (values -1..1), loop [loopStart, loopEnd), with its pitch. Returns its index.
int addSample(const std::string& name, const std::vector<float>& v, uint32_t loopStart, uint32_t loopEnd, double hz) {
    float peak = 0;
    for (float x : v) peak = std::max(peak, std::fabs(x));
    const double scale = peak > 0 ? 0.8 * 32767.0 / peak : 0.0;   // every sample at the same peak
    SampleHeader h;
    h.name = name;
    h.start = static_cast<uint32_t>(g_data.size());
    for (float x : v) g_data.push_back(static_cast<int16_t>(std::lround(std::clamp(x * scale, -32767.0, 32767.0))));
    h.end = static_cast<uint32_t>(g_data.size());
    h.loopStart = h.start + loopStart;
    h.loopEnd = h.start + loopEnd;
    for (int i = 0; i < 46; ++i) g_data.push_back(0);   // required after every sample
    const double key = 69.0 + 12.0 * std::log2(hz / 440.0);
    const int root = static_cast<int>(std::lround(key));
    h.root = static_cast<uint8_t>(std::clamp(root, 0, 127));
    // Pitch correction: the cents to add to play the sample in tune at its root key.
    h.correction = static_cast<int8_t>(std::clamp<long>(std::lround((root - key) * 100.0), -99, 99));
    g_samples.push_back(h);
    return static_cast<int>(g_samples.size()) - 1;
}

// A loop of L samples holding exactly k cycles: the pitch k * rate / L, as close as possible to hz.
void loopFor(double hz, int minLen, int maxLen, int kMultiple, int& L, int& k) {
    double best = 1e9;
    for (int len = minLen; len <= maxLen; ++len) {
        int cycles = static_cast<int>(std::lround(hz * len / kRate / kMultiple)) * kMultiple;
        if (cycles < kMultiple) cycles = kMultiple;
        const double err = std::fabs(1200.0 * std::log2(cycles * static_cast<double>(kRate) / len / hz));
        if (err < best) {
            best = err;
            L = len;
            k = cycles;
        }
        if (best < 0.05) break;
    }
}

// Zones every 6 semitones: roots 15, 21, ... 117, each over [root - 3, root + 2].
struct Split {
    int root, lo, hi;
};
std::vector<Split> splits(int first = 15, int last = 117) {
    std::vector<Split> s;
    for (int r = first; r <= last; r += 6) s.push_back({r, r - 3, r + 2});
    s.front().lo = 0;
    s.back().hi = 127;
    return s;
}

enum Wave { Saw, SawDown, Square, Pulse25, Pulse12, Triangle, Sine, Vox, WaveCount };
const char* kWaveNames[WaveCount] = {"Saw", "SawDn", "Square", "Pls25", "Pls12", "Tri", "Sine", "Vox"};

// Amplitude (and sign) of harmonic n of a wave; f: the harmonic's frequency (for the vowel's formants).
double harmonic(Wave w, int n, double f) {
    switch (w) {
    case Saw: return (n % 2 ? 1.0 : -1.0) / n;
    case SawDown: return -(n % 2 ? 1.0 : -1.0) / n;
    case Square: return n % 2 ? 1.0 / n : 0.0;
    case Pulse25: return std::sin(kPi * n * 0.25) / n;
    case Pulse12: return std::sin(kPi * n * 0.125) / n;
    case Triangle: return n % 2 ? ((n / 2) % 2 ? -1.0 : 1.0) / (static_cast<double>(n) * n) : 0.0;
    case Sine: return n == 1 ? 1.0 : 0.0;
    case Vox: {
        // An "ah": formants near 700, 1220 and 2600 Hz over a soft slope.
        const auto bump = [f](double fc, double width, double gain) {
            const double d = std::log2(f / fc) / width;
            return gain * std::exp(-d * d);
        };
        return (0.15 + bump(700, 0.35, 1.0) + bump(1220, 0.3, 0.7) + bump(2600, 0.25, 0.35)) / std::sqrt(static_cast<double>(n));
    }
    default: return 0.0;
    }
}

// One band-limited wave per zone: k cycles in L samples, written three times over (the loop is the middle
// copy, so the interpolation around its ends reads real waveform).
std::vector<int> makeWave(Wave w) {
    std::vector<int> ids;
    for (const Split& s : splits()) {
        int L = 0, k = 1;
        loopFor(midiHz(s.root), 2000, 6000, 1, L, k);
        const double f0 = k * static_cast<double>(kRate) / L;
        // Harmonics stay below 18 kHz up to the top of the zone.
        const double top = f0 * std::pow(2.0, (s.hi - s.root) / 12.0);
        const int H = std::max(1, static_cast<int>(18000.0 / top));
        constexpr int N = 16384;   // one cycle, finely tabulated
        std::vector<double> table(N, 0.0);
        static std::vector<double> sinTab;
        if (sinTab.empty()) {
            sinTab.resize(N);
            for (int i = 0; i < N; ++i) sinTab[i] = std::sin(2 * kPi * i / N);
        }
        for (int n = 1; n <= H; ++n) {
            double a = harmonic(w, n, n * f0);
            if (a == 0.0) continue;
            // Lanczos sigma: softens the ringing of the cut harmonics.
            const double x = kPi * n / (H + 1);
            a *= std::sin(x) / x;
            const bool cosine = w == Pulse25 || w == Pulse12;   // pulses are sums of cosines
            for (int i = 0; i < N; ++i) table[i] += a * sinTab[(static_cast<long long>(n) * i + (cosine ? N / 4 : 0)) % N];
        }
        double mean = 0;
        for (double v : table) mean += v;
        mean /= N;
        std::vector<float> v(3 * static_cast<size_t>(L));
        for (size_t i = 0; i < v.size(); ++i) {
            const double pos = std::fmod(static_cast<double>(i) * k / L, 1.0) * N;
            const int i0 = static_cast<int>(pos);
            const double t = pos - i0;
            v[i] = static_cast<float>(table[i0 % N] * (1 - t) + table[(i0 + 1) % N] * t - mean);
        }
        ids.push_back(addSample(std::string(kWaveNames[w]) + "-" + std::to_string(s.root), v, L, 2 * L, f0));
    }
    return ids;
}

// FM tones: a carrier and a modulator (ratio r), the modulation index falling from i0 to i1 (time constant
// tau); after `settle` seconds everything is steady and the wave repeats: the loop is there. A second,
// brighter modulator (ratio r2, index j0, falling fast) can add an attack.
struct Fm {
    double r, i0, i1, tau;
    double r2, j0, tau2;
    double settle;
    int kMultiple;        // the loop's cycle count must make every ratio periodic
    double keyScale;      // index smaller for high notes: (f / 262 Hz) ^ -keyScale
};

std::vector<int> makeFm(const char* name, const Fm& fm, int first, int last) {
    std::vector<int> ids;
    for (const Split& s : splits(first, last)) {
        int L = 0, k = 1;
        loopFor(midiHz(s.root), 1500, 5000, fm.kMultiple, L, k);
        const double f0 = k * static_cast<double>(kRate) / L;
        const double scale = std::pow(f0 / 262.0, -fm.keyScale);
        const int settle = static_cast<int>(fm.settle * kRate);
        const size_t n = static_cast<size_t>(settle) + 2 * static_cast<size_t>(L) + 64;
        std::vector<float> v(n);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / kRate;
            const bool steady = static_cast<int>(i) >= settle;
            // Phases as whole fractions of the loop: exactly periodic once steady.
            const double pc = 2 * kPi * std::fmod(static_cast<double>(i) * k / L, 1.0);
            const double pm = 2 * kPi * std::fmod(static_cast<double>(i) * k * fm.r / L, 1.0);
            const double idx = (steady ? fm.i1 : fm.i1 + (fm.i0 - fm.i1) * std::exp(-t / fm.tau)) * scale;
            double x = std::sin(pc + idx * std::sin(pm));
            if (fm.j0 > 0 && !steady) {
                const double p2 = 2 * kPi * std::fmod(static_cast<double>(i) * k * fm.r2 / L, 1.0);
                const double e = std::exp(-t / fm.tau2);
                x += 0.45 * e * std::sin(pc + fm.j0 * scale * e * std::sin(p2));
            }
            v[i] = static_cast<float>(x);
        }
        // A few milliseconds of fade-in: no click at the start.
        for (int i = 0; i < 64 && i < static_cast<int>(n); ++i) v[i] *= static_cast<float>(i / 64.0);
        ids.push_back(addSample(std::string(name) + "-" + std::to_string(s.root), v, static_cast<uint32_t>(settle),
                                static_cast<uint32_t>(settle + L), f0));
    }
    return ids;
}

// ---------------------------------------------------------------- sounds
struct Layer {
    Wave wave = Saw;
    int fine = 0;           // cents
    int coarse = 0;         // semitones
    int pan = 0;            // -500..500
    double phase = 0.0;     // 0..1 of the loop: where the layer starts
    int attenuation = 0;    // cB, relative
};

struct Patch {
    const char* name = "";
    std::vector<Layer> layers;
    const std::vector<int>* fmSamples = nullptr;   // instead of waves
    double attack = 0.002, hold = 0, decay = 1.0, release = 0.2;
    double sustainDb = 0;                         // drop at sustain, dB (>= 96: silent)
    double cutoff = 0;                            // Hz; 0 = open
    double qDb = 0;
    double modAttack = 0, modDecay = 0.5, modSustain = 1.0, modRelease = 0.3;
    int envToCutoff = 0;                          // cents
    double lfoHz = 0, lfoDelay = 0;
    int lfoToCutoff = 0, lfoToVolume = 0;         // cents, cB
    double vibHz = 5.5, vibDelay = 0;
    int vibDepth = 0;                             // cents
    int keyToDecay = 0;                           // tc per key
    int chorus = 200, reverb = 250;               // per mille
    int attenuation = 0;                          // cB
};

std::vector<InstrumentDef> g_instruments;
std::vector<PresetDef> g_presets;

void addPatch(const Patch& p, const std::vector<std::vector<int>>& waves) {
    InstrumentDef inst;
    inst.name = p.name;
    Zone global;
    auto& g = global.gens;
    g.push_back(gen(AttackVolEnv, timecents(p.attack)));
    if (p.hold > 0) g.push_back(gen(HoldVolEnv, timecents(p.hold)));
    g.push_back(gen(DecayVolEnv, timecents(p.decay)));
    g.push_back(gen(SustainVolEnv, static_cast<int>(std::lround(std::min(144.0, p.sustainDb) * 10))));
    g.push_back(gen(ReleaseVolEnv, timecents(p.release)));
    if (p.keyToDecay) g.push_back(gen(KeynumToVolEnvDecay, p.keyToDecay));
    if (p.cutoff > 0) g.push_back(gen(InitialFilterFc, absCents(p.cutoff)));
    if (p.qDb > 0) g.push_back(gen(InitialFilterQ, static_cast<int>(std::lround(p.qDb * 10))));
    if (p.envToCutoff) {
        g.push_back(gen(AttackModEnv, timecents(p.modAttack)));
        g.push_back(gen(DecayModEnv, timecents(p.modDecay)));
        g.push_back(gen(SustainModEnv, static_cast<int>(std::lround((1.0 - p.modSustain) * 1000))));
        g.push_back(gen(ReleaseModEnv, timecents(p.modRelease)));
        g.push_back(gen(ModEnvToFilterFc, p.envToCutoff));
    }
    if (p.lfoHz > 0) {
        g.push_back(gen(FreqModLfo, absCents(p.lfoHz)));
        if (p.lfoDelay > 0) g.push_back(gen(DelayModLfo, timecents(p.lfoDelay)));
        if (p.lfoToCutoff) g.push_back(gen(ModLfoToFilterFc, p.lfoToCutoff));
        if (p.lfoToVolume) g.push_back(gen(ModLfoToVolume, p.lfoToVolume));
    }
    if (p.vibDepth) {
        g.push_back(gen(FreqVibLfo, absCents(p.vibHz)));
        if (p.vibDelay > 0) g.push_back(gen(DelayVibLfo, timecents(p.vibDelay)));
        g.push_back(gen(VibLfoToPitch, p.vibDepth));
    }
    g.push_back(gen(ChorusSend, p.chorus));
    g.push_back(gen(ReverbSend, p.reverb));
    g.push_back(gen(SampleModes, 1));   // loop while the key is held, and during the release
    inst.zones.push_back(global);

    const auto addZones = [&](const std::vector<int>& ids, const std::vector<Split>& sp, const Layer& l) {
        for (size_t z = 0; z < ids.size() && z < sp.size(); ++z) {
            Zone zone;
            zone.gens.push_back(range(sp[z].lo, sp[z].hi));
            const int att = p.attenuation + l.attenuation;
            if (att) zone.gens.push_back(gen(InitialAttenuation, att));
            if (l.pan) zone.gens.push_back(gen(Pan, l.pan));
            if (l.coarse) zone.gens.push_back(gen(CoarseTune, l.coarse));
            if (l.fine) zone.gens.push_back(gen(FineTune, l.fine));
            if (l.phase > 0) {
                const SampleHeader& h = g_samples[ids[z]];
                const uint32_t loopLen = h.loopEnd - h.loopStart;
                zone.gens.push_back(gen(StartAddrsOffset, static_cast<int>(std::min<uint32_t>(32000, static_cast<uint32_t>(l.phase * loopLen)))));
            }
            zone.gens.push_back(gen(SampleId, ids[z]));
            inst.zones.push_back(zone);
        }
    };
    if (p.fmSamples) {
        // FM zones: 6 semitones apart from root 27 (see makeFm calls).
        for (const Layer& l : p.layers) addZones(*p.fmSamples, splits(27, 105), l);
    } else {
        for (const Layer& l : p.layers) addZones(waves[l.wave], splits(), l);
    }
    g_instruments.push_back(inst);
    g_presets.push_back({p.name, static_cast<int>(g_presets.size()), static_cast<int>(g_instruments.size()) - 1});
}

// ---------------------------------------------------------------- file
struct Writer {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(v & 0xFF), u8(v >> 8); }
    void u32(uint32_t v) { u16(v & 0xFFFF), u16(v >> 16); }
    void id(const char* s) { for (int i = 0; i < 4; ++i) u8(static_cast<uint8_t>(s[i])); }
    void name20(const std::string& s) {
        for (int i = 0; i < 20; ++i) u8(i < static_cast<int>(s.size()) && i < 19 ? static_cast<uint8_t>(s[i]) : 0);
    }
    size_t open(const char* chunk) {
        id(chunk);
        u32(0);
        return b.size();
    }
    void close(size_t at) {
        if ((b.size() - at) % 2) u8(0);
        const uint32_t size = static_cast<uint32_t>(b.size() - at);
        for (int i = 0; i < 4; ++i) b[at - 4 + i] = static_cast<uint8_t>(size >> (8 * i));
    }
    void zstr(const char* chunk, const std::string& s) {
        const size_t at = open(chunk);
        for (char c : s) u8(static_cast<uint8_t>(c));
        u8(0);
        close(at);
    }
};

bool write(const char* path) {
    Writer w;
    w.id("RIFF");
    w.u32(0);
    const size_t riff = w.b.size();
    w.id("sfbk");

    size_t list = w.open("LIST");
    w.id("INFO");
    {
        const size_t at = w.open("ifil");
        w.u16(2);
        w.u16(1);
        w.close(at);
    }
    w.zstr("isng", "EMU8000");
    w.zstr("INAM", "Ritournelle 80s");
    w.zstr("ICOP", "SectorRig authors, GPL-3.0-or-later");
    w.zstr("ICMT", "Synthesizer sounds in the spirit of the 1980s, computed by SectorRig (tools/synthbank).");
    w.zstr("ISFT", "SectorRig make_80s_bank");
    w.close(list);

    list = w.open("LIST");
    w.id("sdta");
    {
        const size_t at = w.open("smpl");
        for (int16_t v : g_data) w.u16(static_cast<uint16_t>(v));
        w.close(at);
    }
    w.close(list);

    list = w.open("LIST");
    w.id("pdta");
    // Presets: one zone each, pointing at its instrument.
    {
        const size_t at = w.open("phdr");
        for (size_t i = 0; i < g_presets.size(); ++i) {
            w.name20(g_presets[i].name);
            w.u16(static_cast<uint16_t>(g_presets[i].program));
            w.u16(0);                                   // bank 0 of this file
            w.u16(static_cast<uint16_t>(i));            // its bag
            w.u32(0), w.u32(0), w.u32(0);
        }
        w.name20("EOP");
        w.u16(0), w.u16(0);
        w.u16(static_cast<uint16_t>(g_presets.size()));
        w.u32(0), w.u32(0), w.u32(0);
        w.close(at);
    }
    {
        const size_t at = w.open("pbag");
        for (size_t i = 0; i <= g_presets.size(); ++i) {
            w.u16(static_cast<uint16_t>(i));            // one generator per preset zone
            w.u16(0);
        }
        w.close(at);
    }
    {
        const size_t at = w.open("pmod");
        for (int i = 0; i < 10; ++i) w.u8(0);
        w.close(at);
    }
    {
        const size_t at = w.open("pgen");
        for (const PresetDef& p : g_presets) w.u16(Instrument), w.u16(static_cast<uint16_t>(p.instrument));
        w.u32(0);
        w.close(at);
    }
    // Instruments.
    std::vector<GenVal> igen;
    std::vector<uint16_t> ibag;
    std::vector<uint16_t> instBag;
    for (const InstrumentDef& inst : g_instruments) {
        instBag.push_back(static_cast<uint16_t>(ibag.size()));
        for (const Zone& z : inst.zones) {
            ibag.push_back(static_cast<uint16_t>(igen.size()));
            for (const GenVal& g : z.gens) igen.push_back(g);
        }
    }
    if (ibag.size() >= 65535 || igen.size() >= 65535) {
        std::fprintf(stderr, "make_80s_bank: too many zones\n");
        return false;
    }
    {
        const size_t at = w.open("inst");
        for (size_t i = 0; i < g_instruments.size(); ++i) {
            w.name20(g_instruments[i].name);
            w.u16(instBag[i]);
        }
        w.name20("EOI");
        w.u16(static_cast<uint16_t>(ibag.size()));
        w.close(at);
    }
    {
        const size_t at = w.open("ibag");
        for (uint16_t g : ibag) w.u16(g), w.u16(0);
        w.u16(static_cast<uint16_t>(igen.size())), w.u16(0);
        w.close(at);
    }
    {
        const size_t at = w.open("imod");
        for (int i = 0; i < 10; ++i) w.u8(0);
        w.close(at);
    }
    {
        const size_t at = w.open("igen");
        for (const GenVal& g : igen) w.u16(g.op), w.u16(g.amount);
        w.u32(0);
        w.close(at);
    }
    {
        const size_t at = w.open("shdr");
        for (const SampleHeader& h : g_samples) {
            w.name20(h.name);
            w.u32(h.start), w.u32(h.end), w.u32(h.loopStart), w.u32(h.loopEnd);
            w.u32(kRate);
            w.u8(h.root);
            w.u8(static_cast<uint8_t>(h.correction));
            w.u16(0);
            w.u16(1);   // mono
        }
        w.name20("EOS");
        for (int i = 0; i < 26; ++i) w.u8(0);
        w.close(at);
    }
    w.close(list);
    const uint32_t size = static_cast<uint32_t>(w.b.size() - riff);
    for (int i = 0; i < 4; ++i) w.b[riff - 4 + i] = static_cast<uint8_t>(size >> (8 * i));

    const std::string tmp = std::string(path) + ".part";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(w.b.data(), 1, w.b.size(), f) == w.b.size();
    if (std::fclose(f) != 0 || !ok) return false;
    std::remove(path);
    return std::rename(tmp.c_str(), path) == 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: make_80s_bank <output.sf2>\n");
        return 2;
    }
    std::vector<std::vector<int>> waves(WaveCount);
    for (int w = 0; w < WaveCount; ++w) waves[w] = makeWave(static_cast<Wave>(w));
    // FM: electric piano (body 1:1, a 14:1 "tine" at the attack), bass, bells (3.5:1), mallet (4:1).
    const std::vector<int> ep = makeFm("FmEP", {1.0, 1.9, 0.35, 0.28, 14.0, 1.3, 0.05, 0.9, 1, 0.35}, 27, 105);
    const std::vector<int> bass = makeFm("FmBass", {1.0, 5.0, 1.5, 0.12, 0, 0, 0, 0.6, 1, 0.1}, 27, 105);
    const std::vector<int> bell = makeFm("FmBell", {3.5, 5.0, 0.8, 0.35, 0, 0, 0, 1.8, 2, 0.25}, 27, 105);
    const std::vector<int> mallet = makeFm("FmMallet", {4.0, 3.0, 0.0, 0.035, 10.0, 1.5, 0.01, 0.25, 1, 0.2}, 27, 105);

    const auto L = [](Wave w, int fine = 0, int pan = 0, double phase = 0, int coarse = 0, int att = 0) {
        Layer l;
        l.wave = w, l.fine = fine, l.pan = pan, l.phase = phase, l.coarse = coarse, l.attenuation = att;
        return l;
    };
    std::vector<Patch> patches;
    {
        Patch p;
        p.name = "Brass Synth";
        p.layers = {L(Saw, -6, -250), L(Saw, 6, 250, 0.37)};
        p.attack = 0.03, p.decay = 1.5, p.sustainDb = 3, p.release = 0.25;
        p.cutoff = 900, p.qDb = 3, p.modAttack = 0.09, p.modDecay = 0.7, p.modSustain = 0.55, p.envToCutoff = 3000;
        p.vibDepth = 8, p.vibDelay = 0.5, p.chorus = 300, p.reverb = 250, p.attenuation = 60;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Poly Synth";
        p.layers = {L(Saw, 0, -200), L(SawDown, 4, 200, 0.5), L(Square, -3, 0, 0.21, -12, 40)};
        p.attack = 0.004, p.decay = 2.5, p.sustainDb = 4, p.release = 0.45;
        p.cutoff = 1300, p.qDb = 2, p.modDecay = 0.5, p.modSustain = 0.45, p.envToCutoff = 2400;
        p.chorus = 600, p.reverb = 300, p.attenuation = 80;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Juno Pad";
        p.layers = {L(Saw, -7, -300), L(SawDown, 7, 300, 0.5), L(Pulse25, 2, 0, 0.73, 0, 30)};
        p.attack = 0.6, p.decay = 4, p.sustainDb = 2, p.release = 1.6;
        p.cutoff = 1100, p.modAttack = 1.0, p.modDecay = 2, p.modSustain = 0.7, p.envToCutoff = 1500;
        p.lfoHz = 0.3, p.lfoToCutoff = 300, p.chorus = 800, p.reverb = 450, p.attenuation = 90;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "String Machine";
        p.layers = {L(Saw, -11, -350), L(Saw, -4, -120, 0.31), L(Saw, 4, 120, 0.57), L(Saw, 11, 350, 0.83)};
        p.attack = 0.25, p.decay = 3, p.sustainDb = 1, p.release = 0.9;
        p.cutoff = 2600, p.qDb = 1, p.vibHz = 5.5, p.vibDelay = 0.3, p.vibDepth = 6;
        p.chorus = 900, p.reverb = 450, p.attenuation = 110;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Sweep Pad";
        p.layers = {L(Saw, -5, -250), L(Saw, 5, 250, 0.44), L(Saw, 0, 0, 0.12, 12, 60)};
        p.attack = 0.9, p.decay = 4, p.sustainDb = 1, p.release = 2.2;
        p.cutoff = 500, p.qDb = 12, p.lfoHz = 0.12, p.lfoToCutoff = 2400;
        p.chorus = 650, p.reverb = 500, p.attenuation = 100;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Vox Pad";
        p.layers = {L(Vox, -6, -250), L(Vox, 6, 250, 0.5)};
        p.attack = 0.4, p.decay = 4, p.sustainDb = 1, p.release = 1.3;
        p.vibHz = 5, p.vibDelay = 0.2, p.vibDepth = 9, p.chorus = 700, p.reverb = 500, p.attenuation = 60;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Warm Pad";
        p.layers = {L(Triangle, -4, -200), L(Saw, 4, 200, 0.5, 0, 40), L(Sine, 0, 0, 0, -12, 60)};
        p.attack = 0.5, p.decay = 4, p.sustainDb = 1, p.release = 1.6;
        p.cutoff = 1200, p.chorus = 700, p.reverb = 450, p.attenuation = 50;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Saw Lead";
        p.layers = {L(Saw, 0, -100), L(Saw, 8, 100, 0.4)};
        p.attack = 0.004, p.decay = 2, p.sustainDb = 2, p.release = 0.15;
        p.cutoff = 2500, p.qDb = 6, p.modDecay = 0.3, p.modSustain = 0.7, p.envToCutoff = 1800;
        p.vibHz = 5.5, p.vibDelay = 0.45, p.vibDepth = 15, p.chorus = 150, p.reverb = 250, p.attenuation = 60;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Square Lead";
        p.layers = {L(Square, 0, -100), L(Square, -6, 100, 0.3)};
        p.attack = 0.004, p.decay = 2, p.sustainDb = 2, p.release = 0.12;
        p.cutoff = 3500, p.qDb = 3, p.vibHz = 5.5, p.vibDelay = 0.45, p.vibDepth = 15;
        p.chorus = 150, p.reverb = 250, p.attenuation = 60;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Pulse Lead";
        p.layers = {L(Pulse12)};
        p.attack = 0.002, p.decay = 1, p.sustainDb = 0, p.release = 0.05;
        p.vibHz = 6, p.vibDelay = 0.3, p.vibDepth = 10, p.chorus = 0, p.reverb = 150, p.attenuation = 30;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Soft Lead";
        p.layers = {L(Triangle), L(Sine, 3, 0, 0.25, 12, 80)};
        p.attack = 0.02, p.decay = 2, p.sustainDb = 1, p.release = 0.25;
        p.vibHz = 5, p.vibDelay = 0.35, p.vibDepth = 12, p.chorus = 250, p.reverb = 300, p.attenuation = 10;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Synth Pluck";
        p.layers = {L(Saw, -6, -200), L(Saw, 6, 200, 0.5)};
        p.attack = 0.002, p.decay = 1.6, p.sustainDb = 144, p.release = 0.35, p.keyToDecay = 30;
        p.cutoff = 350, p.qDb = 9, p.modDecay = 0.28, p.modSustain = 0, p.envToCutoff = 4800;
        p.chorus = 300, p.reverb = 350, p.attenuation = 60;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Analog Bass";
        p.layers = {L(Saw), L(Square, -4, 0, 0.3, -12, 30)};
        p.attack = 0.002, p.decay = 2, p.sustainDb = 3, p.release = 0.08;
        p.cutoff = 280, p.qDb = 10, p.modDecay = 0.35, p.modSustain = 0.25, p.envToCutoff = 3000;
        p.chorus = 0, p.reverb = 60, p.attenuation = 40;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Acid Bass";
        p.layers = {L(Saw)};
        p.attack = 0.002, p.decay = 1.5, p.sustainDb = 4, p.release = 0.05;
        p.cutoff = 220, p.qDb = 18, p.modDecay = 0.2, p.modSustain = 0, p.envToCutoff = 4200;
        p.chorus = 0, p.reverb = 60, p.attenuation = 20;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Square Bass";
        p.layers = {L(Square), L(Sine, 0, 0, 0, -12, 20)};
        p.attack = 0.002, p.decay = 2, p.sustainDb = 2, p.release = 0.08;
        p.cutoff = 800, p.qDb = 3, p.modDecay = 0.4, p.modSustain = 0.4, p.envToCutoff = 1200;
        p.chorus = 0, p.reverb = 60, p.attenuation = 40;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "Fat Bass";
        p.layers = {L(Saw, -8, -150), L(Saw, 8, 150, 0.5), L(Square, 0, 0, 0.2, -12, 20)};
        p.attack = 0.002, p.decay = 2, p.sustainDb = 3, p.release = 0.1;
        p.cutoff = 420, p.qDb = 6, p.modDecay = 0.5, p.modSustain = 0.3, p.envToCutoff = 2400;
        p.chorus = 100, p.reverb = 60, p.attenuation = 70;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "FM E.Piano";
        p.fmSamples = &ep;
        p.layers = {L(Sine, -3, -150), L(Sine, 3, 150)};
        p.attack = 0.001, p.decay = 7, p.sustainDb = 144, p.release = 0.5, p.keyToDecay = 40;
        p.lfoHz = 4.5, p.lfoToVolume = 15, p.chorus = 400, p.reverb = 300, p.attenuation = 60;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "FM Bass";
        p.fmSamples = &bass;
        p.layers = {L(Sine)};
        p.attack = 0.001, p.decay = 3, p.sustainDb = 12, p.release = 0.06;
        p.chorus = 0, p.reverb = 60, p.attenuation = 20;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "FM Bells";
        p.fmSamples = &bell;
        p.layers = {L(Sine, -2, -100), L(Sine, 2, 100)};
        p.attack = 0.001, p.decay = 9, p.sustainDb = 144, p.release = 2.5, p.keyToDecay = 20;
        p.chorus = 300, p.reverb = 550, p.attenuation = 70;
        patches.push_back(p);
    }
    {
        Patch p;
        p.name = "FM Mallet";
        p.fmSamples = &mallet;
        p.layers = {L(Sine)};
        p.attack = 0.001, p.decay = 1.8, p.sustainDb = 144, p.release = 0.4, p.keyToDecay = 30;
        p.chorus = 100, p.reverb = 400, p.attenuation = 20;
        patches.push_back(p);
    }
    // Levels matched to GeneralUser GS (values: the measured difference in cB) (measured with FluidSynth at key 60, velocity 100: sustained sounds to
    // the same loudness as its pads, struck ones to the same peak as its piano).
    const struct {
        const char* name;
        int cb;
    } kLevel[] = {{"Brass Synth", 68}, {"Poly Synth", 84},  {"Juno Pad", 84},    {"String Machine", 92}, {"Sweep Pad", 41},
                  {"Vox Pad", 74},     {"Warm Pad", 112},   {"Saw Lead", 60},    {"Square Lead", 120},   {"Pulse Lead", 51},
                  {"Soft Lead", 115},  {"Synth Pluck", 32}, {"Analog Bass", 77}, {"Acid Bass", 16},      {"Square Bass", 116},
                  {"Fat Bass", 89},    {"FM E.Piano", 76},  {"FM Bass", 19},     {"FM Bells", 73},       {"FM Mallet", 34}};
    for (Patch& p : patches)
        for (const auto& l : kLevel)
            if (std::strcmp(l.name, p.name) == 0) p.attenuation += l.cb * 5 / 2;   // FluidSynth applies 0.4 of it
    for (const Patch& p : patches) addPatch(p, waves);

    if (!write(argv[1])) {
        std::fprintf(stderr, "make_80s_bank: cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("make_80s_bank: %s, %zu sounds, %zu samples, %.1f MB\n", argv[1], g_presets.size(), g_samples.size(),
                g_data.size() * 2.0 / 1e6);
    return 0;
}
