// SPDX-License-Identifier: GPL-3.0-or-later
// The rig: every block with a plucked string through it (no NaN, no runaway, about the same loudness), the tone
// stack against the circuit, aliasing of the drives, the cables, NAM captures and impulse responses, the load.
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>

#include <sndfile.h>

#include "rig/Dsp.h"
#include "rig/Eq.h"
#include "rig/Rig.h"
#include "rig/Tuner.h"

using namespace rt::rig;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

// A guitar chord (Karplus-Strong), peak 0.35.
static std::vector<float> chord(double rate, double seconds, bool bass = false) {
    std::vector<float> out(static_cast<size_t>(rate * seconds));
    unsigned seed = 7;
    for (double hz : bass ? std::vector<double>{55.0} : std::vector<double>{82.4, 123.5, 164.8, 207.7, 246.9}) {
        const size_t n = static_cast<size_t>(rate / hz);
        std::vector<float> d(n);
        float z = 0;
        for (float& v : d) { seed = seed * 1664525u + 1013904223u; z += .5f * ((seed >> 8) / 8388608.0f - 1 - z); v = z; }
        size_t i = 0;
        for (float& o : out) { const size_t j = (i + 1) % n; o += d[i]; d[i] = .9985f * .5f * (d[i] + d[j]); i = j; }
    }
    float peak = 0;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    for (float& v : out) v *= .35f / peak;
    return out;
}
static double rmsDb(const std::vector<float>& v) { double s = 0; for (float x : v) s += double(x) * x; return 10 * std::log10(s / v.size() + 1e-20); }
static std::vector<float> through(Block& b, const std::vector<float>& mono) {
    std::vector<float> out(mono.size() * 2);
    float in[2 * kMaxFrames], silence[2 * kMaxFrames]{};
    for (size_t at = 0; at + 64 <= mono.size(); at += 64) {
        for (int i = 0; i < 64; ++i) in[2 * i] = in[2 * i + 1] = mono[at + i];
        const float* p[2] = {in, silence};
        b.process(p, &out[2 * at], 64);
    }
    return out;
}
static double magnitude(const std::vector<float>& stereo, double hz, double rate) {
    std::complex<double> s = 0;
    const size_t n = stereo.size() / 2, from = n / 2;
    for (size_t i = from; i < n; ++i) {
        const double w = .5 - .5 * std::cos(2 * kPi * (i - from) / (n - from));
        s += w * stereo[2 * i] * std::polar(1.0, -2 * kPi * hz * i / rate);
    }
    return 20 * std::log10(std::abs(s) * 4 / (n - from) + 1e-12);
}

int main(int argc, char** argv) {
    const double rate = 48000;
    const std::vector<float> guitar = chord(rate, 2), bass = chord(rate, 2, true);
    const double ref = rmsDb(guitar);
    std::printf("%-26s %9s %7s %7s %8s\n", "block", "loudness", "peak", "low", "CPU %");
    for (const Spec& s : catalogue()) {
        auto b = s.make(s);
        b->prepare(rate);
        const bool amp = s.kind == Kind::Amp && !s.file && std::strncmp(s.id, "voice.", 6) != 0, bassy = std::strstr(s.id, "bass-") != nullptr;
        const auto t0 = std::chrono::steady_clock::now();
        const auto out = through(*b, bassy ? bass : guitar);
        const double cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 2 * 100;
        float peak = 0;
        bool ok = true;
        for (float x : out) { ok = ok && std::isfinite(x); peak = std::max(peak, std::fabs(x)); }
        std::printf("%-26s %9.1f %7.2f %7s %8.2f\n", s.id, rmsDb(out) - (bassy ? rmsDb(bass) : ref), peak, "", cpu);
        CHECK(ok);
        CHECK(peak < 1.1);
        CHECK(rmsDb(out) > -70);
        if (amp && (rmsDb(out) > -17 || rmsDb(out) < -26)) {   // the clean ones lower: their peaks are higher
            std::printf("FAILED: %s off by %.1f dB\n", s.id, rmsDb(out) + 18); ++failures; }
        // Every knob at both ends, loud noise in: still a finite, bounded sound; and every knob does something.
        for (size_t k = 0; k < s.params.size(); ++k) {
            std::vector<float> ends[2];
            for (int e = 0; e < 2; ++e) {
                auto c = s.make(s);
                c->prepare(rate);
                if (std::strcmp(s.params[k].key, "rate") == 0 && c->indexOf("wave") >= 0) c->setValue(static_cast<size_t>(c->indexOf("wave")), 5);
                if (std::strcmp(s.id, "studio.bands") == 0) for (size_t g : {2u, 5u, 8u}) { c->setValue(g, -45); c->setValue(g + 1, 3); c->setValue(g + 2, 2); }   // it does nothing until it is asked to
                if (std::strcmp(s.id, "studio.eq") == 0) for (int g : {EqKnobs::LowGain, EqKnobs::Gain1, EqKnobs::Gain2, EqKnobs::Gain3, EqKnobs::HighGain}) c->setValue(static_cast<size_t>(g), 6);   // flat, a frequency does nothing
                c->setValue(k, e ? s.params[k].max : s.params[k].min);
                std::vector<float> shortIn(guitar.begin(), guitar.begin() + 60000);
                if (std::strcmp(s.id, "voice.tune") == 0) {   // it moves a voice alone, and the key matters in a scale only
                    for (size_t i = 0; i < shortIn.size(); ++i) { shortIn[i] = 0; for (int h = 1; h < 8; ++h) shortIn[i] += .1f / static_cast<float>(h) * static_cast<float>(std::sin(2 * kPi * 226 * h * static_cast<double>(i) / rate)); }
                    if (std::strcmp(s.params[k].key, "key") == 0) c->setValue(1, 1);
                }
                if (std::strcmp(s.params[k].key, "release") == 0) for (size_t i = 6000; i < shortIn.size(); ++i) shortIn[i] *= .004f;
                ends[e] = through(*c, shortIn);
                for (float x : ends[e]) if (!std::isfinite(x) || std::fabs(x) > 60) { ok = false; break; }
            }
            CHECK(ok);
            double diff = 0;
            for (size_t i = 0; i < ends[0].size(); ++i) diff = std::max<double>(diff, std::fabs(ends[0][i] - ends[1][i]));
            const bool mixerB = std::strcmp(s.id, "mixer") == 0 && k >= 2;   // nothing plugged there
            const bool narrow = std::strcmp(s.id, "studio.width") == 0 && k < 2;   // this sound has no width: see test_album
            if (diff < 1e-4 && !mixerB && !narrow && !s.file) { std::printf("FAILED: %s, knob %s does nothing\n", s.id, s.params[k].key); ++failures; }
        }
    }
    {   // The precise equalizer does what its curve shows.
        auto b = findSpec("studio.eq")->make(*findSpec("studio.eq"));
        const float set[EqKnobs::Count] = {60, 110, 4, 320, -9, 4, 1500, 5, .7f, 5200, -4, 2, 9000, 6, 15000, -2};
        for (size_t i = 0; i < EqKnobs::Count; ++i) b->setValue(i, set[i]);
        b->prepare(rate);
        double worst = 0;
        for (double f : {40., 60., 110., 250., 320., 700., 1500., 3000., 5200., 9000., 15000., 18000.}) {
            std::vector<float> sine(96000);
            for (size_t i = 0; i < sine.size(); ++i) sine[i] = .1f * static_cast<float>(std::sin(2 * kPi * f * static_cast<double>(i) / rate));
            auto out = through(*b, sine);
            out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(out.size() / 2));
            sine.erase(sine.begin(), sine.begin() + 48000);
            worst = std::max(worst, std::fabs(rmsDb(out) - rmsDb(sine) - eqResponse(set, f, rate)));
        }
        std::printf("precise equalizer against its curve: %.3f dB at worst; at 60 Hz %.2f dB\n", worst, eqResponse(set, 60, rate));
        CHECK(worst < .05);
        const float none[EqKnobs::Count] = {20, 110, 0, 300, 0, 1, 1200, 0, 1, 4000, 0, 1, 8000, 0, 20000, 0};
        CHECK(std::fabs(eqResponse(none, 20, rate)) < 1e-6 && std::fabs(eqResponse(none, 19000, rate)) < 1e-6);
        b->setValue(EqKnobs::Q1, 8);
        const auto again = sameBlock(*b, rate);
        CHECK(again->value(EqKnobs::Q1) == 8 && again->value(EqKnobs::LowCut) == 60);
    }
    {   // The tone stack against a nodal solve of the circuit.
        const ToneStackParts q{250e3, 1e6, 25e3, 33e3, 470e-12, 22e-9, 22e-9};
        const double l = .4, m = .7, t = .3;
        double B[4], A[4], worst = 0;
        ToneStack::analog(q, l, m, t, B, A);
        for (double f = 40; f < 12000; f *= 1.3) {
            using C = std::complex<double>;
            const C s(0, 2 * kPi * f);
            C Y[6][7]{};   // nodes: capacitor C1 end, output, bottom of treble, bottom of bass, wiper of middle, R4 end
            const auto part = [&](int a, int b, C y) { Y[a][a] += y; if (b >= 0) { Y[b][b] += y; Y[a][b] -= y; Y[b][a] -= y; } };
            const auto source = [&](int a, C y) { Y[a][a] += y; Y[a][6] += y; };
            source(0, s * q.C1); source(5, 1 / q.R4);
            part(0, 1, 1 / ((1 - t) * q.R1)); part(1, 2, 1 / (t * q.R1)); part(2, 3, 1 / (l * q.R2));
            part(3, 4, 1 / ((1 - m) * q.R3)); part(4, -1, 1 / (m * q.R3)); part(5, 2, s * q.C2); part(5, 4, s * q.C3);
            for (int c = 0; c < 6; ++c) for (int r = 0; r < 6; ++r) if (r != c) { const C g = Y[r][c] / Y[c][c]; for (int k = c; k < 7; ++k) Y[r][k] -= g * Y[c][k]; }
            const double circuit = std::abs(Y[1][6] / Y[1][1]);
            const double formula = std::abs((B[0] + s * (B[1] + s * (B[2] + s * B[3]))) / (A[0] + s * (A[1] + s * (A[2] + s * A[3]))));
            worst = std::max(worst, std::fabs(20 * std::log10(formula / circuit)));
        }
        std::printf("tone stack against the circuit: %.5f dB at worst\n", worst);
        CHECK(worst < .001);
    }
    // Distortion of a 220 Hz note at gain 1, as set at first, and 10: clean amplifiers clean, the others not.
    std::printf("%-26s %6s %6s %6s\n", "distortion %", "1", "set", "10");
    for (const Spec& s : catalogue()) {
        if (s.kind != Kind::Amp || s.file || !std::strncmp(s.id, "voice.", 6)) continue;
        double thd[3];
        for (int g = 0; g < 3; ++g) {
            auto b = s.make(s);
            b->prepare(rate);
            if (g != 1) b->setValue(0, g ? 10.0f : 1.0f);
            std::vector<float> sine(48000);
            for (size_t i = 0; i < sine.size(); ++i) sine[i] = .15f * static_cast<float>(std::sin(2 * kPi * 220 * i / rate));
            const auto out = through(*b, sine);
            double h = 0;
            for (int k = 2; k < 20; ++k) h += std::pow(10, magnitude(out, 220 * k, rate) / 10);
            thd[g] = 100 * std::sqrt(h / std::pow(10, magnitude(out, 220, rate) / 10));
        }
        std::printf("%-26s %6.1f %6.1f %6.1f\n", s.id, thd[0], thd[1], thd[2]);
        CHECK(thd[2] >= thd[0] - 1);   // the most saturated ones have nothing left to add
        if (!std::strcmp(s.id, "amp.jazz") || !std::strcmp(s.id, "amp.bass-modern") || !std::strcmp(s.id, "amp.us-clean")) CHECK(thd[1] < 8);
        if (!std::strcmp(s.id, "amp.us-rect") || !std::strcmp(s.id, "amp.us-block") || !std::strcmp(s.id, "amp.de-97")) CHECK(thd[1] > 25);
    }
    {   // Aliasing: 5 kHz into the metal distortion. Its harmonics over 24 kHz must not come back (30 kHz -> 18 kHz).
        const Spec* s = findSpec("drive.metal");
        auto b = s->make(*s);
        b->prepare(rate);
        b->setValue(1, 10);
        std::vector<float> sine(48000);
        for (size_t i = 0; i < sine.size(); ++i) sine[i] = .3f * static_cast<float>(std::sin(2 * kPi * 5010 * i / rate));
        const auto out = through(*b, sine);
        const double wanted = magnitude(out, 5010, rate), folded = magnitude(out, 48000 - 7 * 5010, rate);
        std::printf("aliasing: %.1f dB under the note\n", wanted - folded);
        CHECK(wanted - folded > 50);
    }
    for (double hz : {30.87, 41.2, 82.41, 110.0, 146.83, 196.0, 246.94, 329.63, 987.77}) {   // the tuner, within a cent
        std::vector<float> x(8192);
        for (size_t i = 0; i < x.size(); ++i) {
            const double t = 2 * kPi * hz * i / rate;
            x[i] = static_cast<float>(.1 * std::sin(t) + .12 * std::sin(2 * t + 1) + .05 * std::sin(3 * t));
        }
        const double cents = 1200 * std::log2(pitch(x, rate) / hz);
        if (!(std::fabs(cents) < 1)) { std::printf("FAILED: tuner at %.2f Hz: %.2f cents\n", hz, cents); ++failures; }
    }
    CHECK(pitch(std::vector<float>(8192), rate) == 0);
    // Each instrument has its own equipment, and enough of it.
    for (int w = 0; w < kInstruments; ++w) {
        int count[3]{};
        for (const Spec& s : catalogue()) if (fits(s, static_cast<Instrument>(w))) ++count[s.kind == Kind::Amp ? 0 : s.kind == Kind::Cab ? 1 : 2];
        std::printf("instrument %d: %d amplifiers, %d cabinets, %d pedals\n", w, count[0], count[1], count[2]);
        CHECK(count[0] >= 4 && count[2] >= 10);
    }
    for (const Spec& s : catalogue()) CHECK(std::string(s.id).starts_with("studio.") || fits(s, Instrument::Guitar) || fits(s, Instrument::Bass) || fits(s, Instrument::Voice));
    CHECK(!fits(*findSpec("amp.uk-82"), Instrument::Bass) && !fits(*findSpec("amp.bass-tube"), Instrument::Guitar) && !fits(*findSpec("voice.tube"), Instrument::Guitar));
    Rig rig;
    std::vector<float> out(2 * guitar.size());
    const auto play = [&] { for (size_t at = 0; at + 100 <= guitar.size(); at += 100) rig.process(&guitar[at], &out[2 * at], 100); };
    play();
    CHECK(rmsDb(out) < -150);                                      // nothing plugged: silence
    CHECK(rig.connect(Rig::kInput, Rig::kOutput) && rig.reachesOutput());
    play();
    CHECK(std::fabs(rmsDb(out) - ref) < .2);                       // a cable: the guitar itself
    const Rig::Cable direct = rig.cables()[0];
    const int drive = rig.add("drive.mid", 0, 0), amp = rig.add("amp.uk-82", 0, 0), amp2 = rig.add("amp.us-clean", 0, 0), mix = rig.add("mixer", 0, 0);
    CHECK(drive && amp && amp2 && mix && !rig.add("nothing", 0, 0));
    CHECK(rig.insertOn(direct, drive) && rig.cables().size() == 2);
    rig.disconnect({drive, Rig::kOutput, 0});
    CHECK(rig.connect(drive, amp) && rig.connect(Rig::kInput, amp2) && rig.connect(amp, mix, 0) && rig.connect(amp2, mix, 1) && rig.connect(mix, Rig::kOutput));
    CHECK(!rig.connect(mix, drive));                               // a loop
    CHECK(!rig.connect(amp, amp) && !rig.connect(drive, amp) && !rig.connect(amp, mix, 2) && !rig.connect(Rig::kOutput, amp));
    play();
    CHECK(rmsDb(out) > -30);
    const double both = rmsDb(out);
    CHECK(rig.disconnect({amp, mix, 0}));
    play();
    CHECK(std::fabs(rmsDb(out) - both) > .5);                      // one amplifier fewer
    rig.connect(amp, mix, 0);
    CHECK(rig.removeAndJoin(drive) && rig.nodes().count(drive) == 0);
    CHECK(std::find(rig.cables().begin(), rig.cables().end(), Rig::Cable{Rig::kInput, amp, 0}) != rig.cables().end());
    {   // Cables and knobs changed all the time while the sound runs.
        std::atomic<bool> stop{false};
        bool finite = true;
        std::thread audio([&] {
            std::vector<float> o(512);
            size_t at = 0;
            while (!stop) { rig.process(&guitar[at], o.data(), 256); at = (at + 256) % (guitar.size() - 256); for (float x : o) finite = finite && std::isfinite(x); }
        });
        for (int i = 0; i < 300; ++i) {
            const int id = rig.add(catalogue()[i % catalogue().size()].id, 0, 0);
            rig.insertOn(rig.cables().front(), id);
            rig.nodes().at(amp).block->setValue(0, static_cast<float>(i % 11));
            rig.nodes().at(amp).block->bypass = i % 3 == 0;
            rig.removeAndJoin(id);
        }
        stop = true;
        audio.join();
        CHECK(finite);
        CHECK(rig.nodes().size() == 5);
    }
    // A capture, and an impulse response whose sound is known: a single sample, delayed.
    const auto wav = (std::filesystem::temp_directory_path() / "sectorrig-test-ir.wav").string();
    {
        SF_INFO info{};
        info.samplerate = 48000; info.channels = 1; info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_24;
        SNDFILE* f = sf_open(wav.c_str(), SFM_WRITE, &info);
        std::vector<float> ir(2048);
        ir[10] = .01f;
        sf_writef_float(f, ir.data(), 2048);
        sf_close(f);
    }
    rig.clear();
    const int ir = rig.add("ir", 0, 0);
    std::string error;
    rig.connect(Rig::kInput, ir);
    rig.connect(ir, Rig::kOutput);
    CHECK(rig.loadFile(ir, wav, error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
    play();
    std::printf("impulse response: %.2f dB of the guitar\n", rmsDb(out) - ref);
    CHECK(std::fabs(rmsDb(out) - ref) < .3);
    CHECK(!rig.loadFile(ir, "/nowhere/at-all.wav", error) && !error.empty());
    std::filesystem::remove(wav);
    if (argc > 1) {
        rig.clear();
        const int nam = rig.add("nam", 0, 0);
        rig.connect(Rig::kInput, nam);
        rig.connect(nam, Rig::kOutput);
        error.clear();
        CHECK(rig.loadFile(nam, argv[1], error));
        if (!error.empty()) std::printf("%s\n", error.c_str());
        const auto t0 = std::chrono::steady_clock::now();
        play();
        std::printf("NAM capture: %.1f dB, CPU %.1f %%\n", rmsDb(out), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 2 * 100);
        CHECK(rmsDb(out) > -100);
        bool finite = true;
        for (float x : out) finite = finite && std::isfinite(x);
        CHECK(finite);
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
