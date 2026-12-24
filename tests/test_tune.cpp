// SPDX-License-Identifier: GPL-3.0-or-later
// The pitch corrector on voices made here (glottal pulses through the formants of an A): the right note at once or
// slowly, the vibrato kept or not, the timbre kept, silence and breath untouched, no click, the delay announced; and
// the tuner on every string of every tuning.
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <functional>
#include <random>

#include "rig/Rig.h"
#include "rig/Strings.h"
#include "rig/Tune.h"
#include "rig/Tuner.h"

using namespace rt::rig;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
constexpr double kRate = 48000;

static std::vector<float> voice(double seconds, const std::function<double(double)>& midi, double breath = .004) {
    std::vector<float> x;
    std::mt19937 g(1);
    std::normal_distribution<float> noise(0, 1);
    double phase = 0;
    Biquad f[4];
    const double hz[] = {700, 1220, 2600, 3300}, q[] = {7, 9, 14, 14};
    const float level[] = {1, .6f, .3f, .15f};
    for (int c = 0; c < 4; ++c) f[c].bandpass(hz[c], q[c], kRate);
    for (int i = 0; i < seconds * kRate; ++i) {
        const double hz0 = 440 * std::pow(2, (midi(i / kRate) - 69) / 12);
        phase += hz0 / kRate;
        phase -= std::floor(phase);
        // Glottal flow (Rosenberg), its slope.
        const double p = phase;
        double s = p < .4 ? std::sin(kPi * p / .4) * .5 : p < .56 ? -2.2 * std::sin(kPi / 2 * (p - .4) / .16) : 0;
        s += breath * noise(g);
        float y = 0;
        for (int c = 0; c < 4; ++c) y += level[c] * f[c].run(static_cast<float>(s));
        x.push_back(y * .5f);
    }
    return x;
}
static std::vector<float> run(PitchCorrector::Settings s, const std::vector<float>& x, int block = 128) {
    PitchCorrector c;
    c.prepare(kRate, s.range);
    std::vector<float> in(x.size() * 2), out(x.size() * 2);
    for (size_t i = 0; i < x.size(); ++i) in[2 * i] = in[2 * i + 1] = x[i];
    for (size_t at = 0; at < x.size(); at += static_cast<size_t>(block)) {
        c.set(s);
        c.process(&in[2 * at], &out[2 * at], static_cast<int>(std::min<size_t>(static_cast<size_t>(block), x.size() - at)));
    }
    std::vector<float> y(x.size());
    for (size_t i = 0; i < y.size(); ++i) y[i] = out[2 * i];
    return y;
}
// The notes heard every 20 ms from FROM to TO.
static std::vector<double> notes(const std::vector<float>& x, double from, double to) {
    std::vector<double> out;
    for (double t = from; t < to; t += .02) {
        const auto at = static_cast<size_t>(t * kRate);
        if (at + 4600 > x.size()) break;
        const double hz = pitch(std::vector<float>(x.begin() + static_cast<long>(at), x.begin() + static_cast<long>(at) + 4600), kRate);
        out.push_back(hz > 0 ? 69 + 12 * std::log2(hz / 440) : 0);
    }
    return out;
}
static double worst(const std::vector<double>& n, double note) { double w = 0; for (double v : n) w = std::max(w, std::fabs(v - note)); return w * 100; }
static double band(const std::vector<float>& x, double from, double to) {
    double s = 0;
    const size_t a = x.size() / 3, n = 16384;
    for (double f = from; f < to; f += 25) {
        std::complex<double> z;
        for (size_t i = 0; i < n; ++i) z += x[a + i] * (.5 - .5 * std::cos(2 * kPi * i / n)) * std::polar(1.0, -2 * kPi * f * i / kRate);   // a negative length is not allowed there
        s += std::norm(z);
    }
    return 10 * std::log10(s + 1e-12);
}
static double jump(const std::vector<float>& x) { double w = 0; for (size_t i = 9601; i + 4800 < x.size(); ++i) w = std::max<double>(w, std::fabs(x[i] - x[i - 1])); return w; }

int main() {
    PitchCorrector::Settings s;
    s.scale = 0;
    s.speed = 10;
    // Half a semitone off is the hardest; 35 cents flat, on every kind of voice.
    for (const auto& [note, range] : {std::pair{45, 2}, {48, 1}, {57, 1}, {64, 0}, {69, 0}, {76, 0}}) {
        s.range = range;
        const auto x = voice(1.2, [n = note](double) { return n - .35; });
        const auto y = run(s, x);
        CHECK(worst(notes(x, .4, 1), note - .35) < 2);
        const double e = worst(notes(y, .4, 1), note), j = jump(y) / jump(x);
        std::printf("note %d, 35 cents flat: %.1f cents off after, steepest slope x%.2f, delay %.1f ms\n", note, e, j, PitchCorrector::latencyFor(kRate, range) / 48.0);
        CHECK(e < 4);
        CHECK(j < 1.6);
    }
    s.range = 1;
    {   // Vibrato: flat for the robot, kept by a slow correction (the middle of the note is what moves).
        const auto x = voice(3, [](double t) { return 60.3 + .4 * std::sin(2 * kPi * 5.5 * t); });
        const auto n1 = notes(run(s, x), 1, 2.6);
        auto slow = s;
        slow.speed = 1;
        const auto n2 = notes(run(slow, x), 1.5, 2.6);
        double lo = 99, hi = 0, mean = 0;
        for (double v : n2) { lo = std::min(lo, v); hi = std::max(hi, v); mean += v / static_cast<double>(n2.size()); }
        std::printf("vibrato of 80 cents: robot %.1f cents off, slow: %.0f cents wide around %+.1f cents\n", worst(n1, 60), (hi - lo) * 100, (mean - 60) * 100);
        CHECK(worst(n1, 60) < 12);
        CHECK(hi - lo > .45 && std::fabs(mean - 60) < .12);
    }
    {   // The scale: a C sharp in C major goes to C or D; a tune goes from note to note.
        auto c = s;
        c.scale = 1;
        const auto y = run(c, voice(1, [](double) { return 61.2; }));
        CHECK(worst(notes(y, .4, .8), 62) < 5);
        const auto z = run(c, voice(2, [](double t) { return t < 1 ? 60.2 : 63.8; }));
        CHECK(worst(notes(z, .4, .85), 60) < 5 && worst(notes(z, 1.3, 1.8), 64) < 5);
        CHECK(PitchCorrector::inScale(2, 3) && !PitchCorrector::inScale(2, 4) && PitchCorrector::inScale(1, -1));
    }
    {   // Transposed: the pitch moves, not the formants; the timbre alone moves them.
        auto c = s;
        const auto x = voice(1.2, [](double) { return 55; });
        for (const float up : {-7.0f, 5.0f, 12.0f}) {
            c.shift = up;
            c.range = 1;
            const auto y = run(c, x);
            const double e = worst(notes(y, .4, .9), 55 + up);
            const auto real = voice(1.2, [up](double) { return 55 + up; });   // the same head singing that note
            const double tilt = (band(y, 600, 1400) - band(y, 2300, 3500)) - (band(real, 600, 1400) - band(real, 2300, 3500));
            std::printf("transposed %+.0f: %.1f cents off, formants changed by %.1f dB\n", up, e, tilt);
            CHECK(e < 6 && std::fabs(tilt) < 4);
        }
    }
    {   // Nothing to correct: the very same sound, later by the delay announced. Breath, too.
        auto c = s;
        c.amount = 0;
        for (const double breath : {.004, .4}) {
            const auto x = breath > .1 ? [] { std::vector<float> n(48000); std::mt19937 g(2); std::normal_distribution<float> d(0, .1f); for (float& v : n) v = d(g); return n; }()
                                       : voice(1, [](double t) { return 57 + t; }, breath);
            const auto y = run(c, x);
            const auto d = static_cast<size_t>(PitchCorrector::latencyFor(kRate, c.range));
            double w = 0;
            for (size_t i = 6000; i + d < x.size(); ++i) w = std::max<double>(w, std::fabs(y[i + d] - x[i]));
            std::printf("untouched: %.1e\n", w);
            CHECK(w < 2e-3);
        }
        auto r = s;
        const auto n = run(r, std::vector<float>(48000, 0.0f));
        CHECK(std::all_of(n.begin(), n.end(), [](float v) { return v == 0; }));
    }
    {   // Bursts, breaks, jumps of an octave, any size of buffer: finite, and the same whatever the buffers.
        auto x = voice(4, [](double t) { return 50 + 12 * std::floor(std::fmod(t * 3, 3)) + std::sin(t * 9); });
        std::mt19937 g(3);
        for (size_t i = 0; i < x.size(); ++i) if (i / 7000 % 4 == 3) x[i] = 0; else if (i / 7000 % 5 == 2) x[i] = static_cast<float>(g() % 2000) / 5000 - .2f;
        for (int range = 0; range < 3; ++range) {
            s.range = range;
            const auto a = run(s, x, 128), b = run(s, x, 37);
            double d = 0, top = 0;
            for (size_t i = 0; i < a.size(); ++i) { d = std::max<double>(d, std::fabs(a[i] - b[i])); top = std::max<double>(top, std::fabs(a[i])); }
            CHECK(std::isfinite(top) && top < 1.5 && d < 1e-6);
        }
        s.range = 2;
        const auto t0 = std::chrono::steady_clock::now();
        run(s, x);
        const double load = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 4 * 100;
        std::printf("load: %.1f %% of a core\n", load);
        CHECK(load < 60);
    }
    {   // In a rig: found, its delay counted once it is wired, not when it is bypassed.
        Rig r;
        const int id = r.add("voice.tune", 0, 0);
        CHECK(id && r.latency() == 0);
        r.connect(Rig::kInput, id);
        r.connect(id, Rig::kOutput);
        CHECK(r.latency() == PitchCorrector::latencyFor(kRate, 1));
        r.nodes().at(id).block->bypass = true;
        CHECK(r.latency() == 0);
    }
    {   // The tuner: every string of every tuning, 20 cents flat, with the overtones of a real string (a little sharp).
        double off = 0;
        int count = 0;
        for (const bool isBass : {false, true}) for (int strings : stringCounts(isBass)) {
            const auto all = tunings(isBass, strings);
            CHECK(all.front().id == "standard" && all.front().notes == standardNotes(isBass, strings));
            for (const Tuning& t : all) {
                CHECK(static_cast<int>(t.notes.size()) == strings);
                for (size_t k = 0; k < t.notes.size(); ++k) {
                    CHECK(nearestString(t.notes, t.notes[k] - .2) == static_cast<int>(k));
                    const double f = 440 * std::pow(2, (t.notes[k] - .2 - 69) / 12);
                    std::vector<float> x(8192);
                    for (size_t i = 0; i < x.size(); ++i) {
                        double v = 0;
                        for (int h = 1; h <= 8; ++h) v += (h == 1 ? .5 : 1.0 / h) * std::sin(2 * kPi * f * h * std::sqrt(1 + 4e-5 * h * h) * static_cast<double>(i) / kRate + h);
                        x[i] = static_cast<float>(.2 * v * std::exp(-static_cast<double>(i) / 60000));
                    }
                    const double hz = pitch(x, kRate), cents = hz > 0 ? 1200 * std::log2(hz / f) : 999;
                    if (std::fabs(cents) > 3) std::printf("  %s, %d strings, string %zu: %.1f cents\n", t.id.c_str(), strings, k, cents);
                    off = std::max(off, std::fabs(cents));
                    ++count;
                }
            }
        }
        std::printf("tuner: %d strings, at most %.2f cents off\n", count, off);
        CHECK(off < 3);
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
