// SPDX-License-Identifier: GPL-3.0-or-later
// A record, made up: the needle put down, songs, silences full of crackles, the last groove. No sound card, no window.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "arrange/Vinyl.h"
#include "rig/Dsp.h"

using namespace rt::arrange;
namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
constexpr double kPi = 3.14159265358979323846;

struct Dice { std::mt19937 g; float flat() { return static_cast<float>(g() >> 8) / 16777216.0f; } float bell() { float s = 0; for (int i = 0; i < 12; ++i) s += flat(); return s - 6; } };

// A song: drums, a bass, chords, with a soft passage and an end that dies away.
void song(std::vector<float>& x, size_t at, double seconds, double root, float level, unsigned seed) {
    Dice d{std::mt19937(seed)};
    const auto n = static_cast<size_t>(seconds * kRate);
    double hat = 0;
    for (size_t i = 0; i < n && 2 * (at + i) + 1 < x.size(); ++i) {
        const double t = static_cast<double>(i) / kRate, beat = std::fmod(t, .5), bar = std::fmod(t, 2);
        const double soft = t > seconds * .4 && t < seconds * .4 + 4 ? .12 : 1, end = std::min(1.0, (seconds - t) / 3);
        const double kick = std::exp(-beat * 14) * std::sin(2 * kPi * (48 * beat + 3 * (1 - std::exp(-beat * 40))));
        const float noise = d.bell();
        hat = .6 * hat + noise;
        const double snare = std::fmod(t + .5, 1) < .2 ? std::exp(-std::fmod(t + .5, 1) * 22) * (noise * .25 + .4 * std::sin(2 * kPi * 190 * t)) : 0;
        const double chord = (std::sin(2 * kPi * root * 2 * t) + .6 * std::sin(2 * kPi * root * 3 * t + .4) + .4 * std::sin(2 * kPi * root * 5.04 * t)) * std::exp(-bar * .8) * .22;
        const double v = level * soft * end * (.5 * kick + .5 * snare + chord + .2 * std::sin(2 * kPi * root * t) + .02 * (noise - hat * .4) * std::exp(-std::fmod(t, .25) * 30));
        x[2 * (at + i)] += static_cast<float>(v * (1 + .3 * std::sin(t)));
        x[2 * (at + i) + 1] += static_cast<float>(v * (1 - .3 * std::sin(t)));
    }
}
std::shared_ptr<const Wave> wave(const std::vector<float>& x) { return Wave::make(x, 2, "side"); }
double db(double x) { return 20 * std::log10(x + 1e-15); }

struct Side { std::vector<float> clean, worn; std::vector<int64_t> start, end, clicks; };
Side side(float noise, double gap, unsigned seed) {
    Side s;
    const double songs[] = {41, 33, 52, 28};
    double at = 6;
    for (double l : songs) { s.start.push_back(std::llround(at * kRate)); s.end.push_back(std::llround((at + l) * kRate)); at += l + gap; }
    s.clean.assign(static_cast<size_t>((at + 14) * kRate) * 2, 0);
    for (int i = 0; i < 4; ++i) song(s.clean, static_cast<size_t>(s.start[static_cast<size_t>(i)]), songs[i], 98 + 11 * i, .5f, static_cast<unsigned>(i) + seed);
    Dice d{std::mt19937(seed + 99)};
    s.worn = s.clean;
    float low = 0;
    for (size_t i = static_cast<size_t>(1.5 * kRate); i < s.worn.size() / 2; ++i) {   // before: the needle is up
        low = .97f * low + .03f * d.bell();
        const float rumble = .01f * static_cast<float>(std::sin(2 * kPi * 8.0 * static_cast<double>(i) / kRate));
        s.worn[2 * i] += noise * (d.bell() * .5f + low * 2) + rumble;
        s.worn[2 * i + 1] += noise * (d.bell() * .5f + low * 2) - rumble;
    }
    const auto click = [&](size_t f, float size, int length) {
        const float sign = d.flat() > .5f ? 1.f : -1.f, right = .4f + .6f * d.flat();
        for (int k = 0; k < length && 2 * (f + static_cast<size_t>(k)) + 1 < s.worn.size(); ++k) {
            const float v = sign * size * static_cast<float>(std::exp(-k / (length * .3)) * std::cos(k * .9));
            s.worn[2 * (f + static_cast<size_t>(k))] += v;
            s.worn[2 * (f + static_cast<size_t>(k)) + 1] += v * right;
        }
    };
    for (int k = 0; k < 40; ++k) click(static_cast<size_t>(1.5 * kRate) + static_cast<size_t>(k * 60), .8f * d.flat(), 40);    // the needle put down
    for (size_t f = 3 * kRate; f < s.worn.size() / 2 - 2 * kRate; f += static_cast<size_t>(kRate * (.12 + .5 * d.flat()))) { s.clicks.push_back(static_cast<int64_t>(f)); click(f, .15f + .4f * d.flat(), 4 + static_cast<int>(14 * d.flat())); }
    for (size_t f = static_cast<size_t>(s.end.back() + 3 * kRate); f < s.worn.size() / 2; f += static_cast<size_t>(1.8 * kRate)) click(f, .3f, 60);     // the last groove, turn after turn
    return s;
}
} // namespace

int main() {
    for (const auto& [noise, gap] : {std::pair{.0012f, 2.2}, {.004f, 1.6}, {.0004f, 4.0}}) {
        const Side s = side(noise, gap, 3);
        const auto w = wave(s.worn);
        const auto t = findTracks(*w);
        std::printf("noise %.0f dB, silences of %.1f s: %d songs", db(noise), gap, static_cast<int>(t.size()));
        CHECK(t.size() == 4);
        double worst = 0;
        for (size_t i = 0; i < std::min<size_t>(4, t.size()); ++i) {
            CHECK(t[i].start <= s.start[i] && t[i].start > s.start[i] - kRate * 4 / 10);          // no beginning cut
            CHECK(t[i].end > s.end[i] - kRate * 6 / 10 && t[i].end < s.end[i] + kRate * 2);
            if (i) CHECK(t[i].start >= t[i - 1].end);
            worst = std::max(worst, std::fabs(static_cast<double>(t[i].start - s.start[i])) / kRate);
        }
        std::printf(", the beginnings within %.2f s\n", worst);
        CHECK(findTracks(*w, 3).size() == 3 && findTracks(*w, 4).size() == 4 && findTracks(*w, 5).size() == 5);
        for (int n = 1; n < 7; ++n) { const auto p = findTracks(*w, n); for (size_t i = 0; i < p.size(); ++i) CHECK(p[i].end > p[i].start && p[i].end <= w->frames && (!i || p[i].start >= p[i - 1].end)); }
    }
    {   // Songs without a silence: one, or as many as the sleeve says, cut without a hole. Nothing at all: nothing.
        std::vector<float> x(static_cast<size_t>(120 * kRate) * 2, 0);
        song(x, 0, 123, 110, .5f, 1);
        CHECK(findTracks(*wave(x)).size() == 1);
        const auto p = findTracks(*wave(x), 3);
        CHECK(p.size() == 3 && p[0].end == p[1].start && p[1].end == p[2].start);
        std::vector<float> none(static_cast<size_t>(30 * kRate) * 2, 0);
        CHECK(findTracks(*wave(none)).empty() && findTracks(*wave({0, 0, 0, 0})).empty());
        std::vector<float> hiss(static_cast<size_t>(30 * kRate) * 2);
        Dice d{std::mt19937(1)};
        for (float& v : hiss) v = .0003f * d.bell();
        CHECK(findTracks(*wave(hiss)).empty());
    }
    {   // The end of the side is heard by itself, neither in the songs nor between them.
        Side s = side(.0012f, 3, 5);
        std::vector<float> x = s.worn;
        for (int k = 0; k < 5; ++k) x.insert(x.end(), s.worn.end() - 2 * 9 * kRate, s.worn.end());       // the last groove, for a while
        RunOut o;
        double at = 0;
        for (size_t f = 0; at == 0 && f + 960 <= x.size(); f += 960) if (o.push(x.data() + f, 480)) at = static_cast<double>(f) / 2 / kRate;
        const double end = static_cast<double>(s.end.back()) / kRate;
        std::printf("the side ends at %.0f s, noticed at %.0f s\n", end, at);
        CHECK(at > end + 20 && at < end + 40);
    }
    {   // The clicks. Without them, the music is not touched; with them, it comes back.
        Side s = side(.0004f, 2, 7);
        const auto worn = wave(s.worn), clean = wave(s.clean);
        const auto run = [](const Wave& w, Cleaning c, int64_t& n) { std::vector<float> o; CHECK(cleanSide(w, c, [&](const float* x, int f) { o.insert(o.end(), x, x + 2 * f); return true; }, n)); return o; };
        int64_t n = 0;
        auto o = run(*worn, {0, false}, n);
        double apart = 0;
        for (size_t i = 0; i < o.size(); ++i) apart = std::max<double>(apart, std::fabs(o[i] - worn->at(static_cast<int64_t>(i / 2), static_cast<int>(i % 2))));
        CHECK(n == 0 && o.size() == s.worn.size() && apart < 1e-7);
        for (int strength = 1; strength <= 3; ++strength) {
            o = run(*clean, {strength, false}, n);
            double p = 0, q = 0;
            size_t touched = 0;
            for (size_t i = 0; i < o.size(); ++i) { const double d = o[i] - s.clean[i]; p += d * d; q += s.clean[i] * s.clean[i]; touched += std::fabs(d) > 1e-6; }
            std::printf("strength %d: new music, %lld places redrawn, %.4f %% of the samples, %.0f dB under it", strength, static_cast<long long>(n), 100. * static_cast<double>(touched) / static_cast<double>(o.size()), 10 * std::log10(q / (p + 1e-20)));
            CHECK(10 * std::log10(p / q + 1e-20) < -48);
            o = run(*worn, {strength, false}, n);
            // Around the clicks, in the songs: what is left of them.
            double before = 0, after = 0;
            int heard = 0, all = 0;
            for (int64_t c : s.clicks) {
                if (c < s.start[0] || c > s.end[3]) continue;
                // Under a drum being hit, a click is left alone, and nobody hears it.
                if (std::fmod(static_cast<double>(c - *(std::upper_bound(s.start.begin(), s.start.end(), c) - 1)) / kRate, .5) < .1) continue;
                double b = 0, a = 0;
                for (int64_t f = c; f < c + 20; ++f) for (size_t ch = 0; ch < 2; ++ch) { const size_t i = static_cast<size_t>(2 * f) + ch; b = std::max<double>(b, std::fabs(s.worn[i] - s.clean[i])); a = std::max<double>(a, std::fabs(o[i] - s.clean[i])); }
                before += b * b; after += a * a; ++all; heard += a > .2 * b;
            }
            std::printf("; worn: %d clicks, %.0f dB softer, %d still there\n", all, 10 * std::log10(before / after), heard);
            CHECK(10 * std::log10(before / after) > 17 && heard < all * (strength == 1 ? 5 : 3) / 100);
        }
        // The rumble under 20 Hz goes, a bass of 41 Hz stays.
        std::vector<float> x;
        for (int i = 0; i < 6 * kRate; ++i) { const auto v = static_cast<float>(.3 * std::sin(2 * kPi * 41 * i / kRate)), u = static_cast<float>(.3 * std::sin(2 * kPi * 6 * i / kRate)); x.push_back(v); x.push_back(u); }
        o = run(*wave(x), {0, true}, n);
        float l = 0, r = 0;
        for (size_t i = o.size() / 2; i < o.size(); i += 2) { l = std::max(l, std::fabs(o[i])); r = std::max(r, std::fabs(o[i + 1])); }
        CHECK(l > .29f && l < .305f && r < .005f);
        std::atomic<bool> stop{true};
        CHECK(!cleanSide(*worn, {}, [](const float*, int) { return true; }, n, nullptr, &stop));
    }
    {   // To files: the right part, the gain, the fades, both rates.
        const auto dir = std::filesystem::temp_directory_path() / ("sectorrig-vinyl-" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(dir);
        const auto file = [&](const char* f) { return (dir / f).string(); };
        std::vector<float> x;
        for (int i = 0; i < 10 * kRate; ++i) { x.push_back(.25f * static_cast<float>(std::sin(2 * kPi * 440 * i / kRate))); x.push_back(static_cast<float>(i) / (20 * kRate)); }
        const auto w = wave(x);
        CHECK(std::fabs(peakOf(*w, 0, kRate) - .25f) < 2e-3f && std::fabs(peakOf(*w, 0, w->frames) - .5f) < .08f);
        std::vector<Output> to(2);
        to[0].kind = FileKind::Flac24; to[0].files = {file("1.flac"), file("2.flac")}; to[0].tags.resize(2); to[0].tags[0].title = "One";
        to[1].kind = FileKind::Flac16; to[1].rate = 44100; to[1].files = {file("1c.flac"), file("2c.flac")};
        std::string error;
        CHECK(writeVinyl({{w, kRate, 3 * kRate, 480, 4800}, {w, 5 * kRate, 9 * kRate, 0, 0}}, 1.5f, to, nullptr, nullptr, error));
        const auto a = Wave::load(to[0].files[0], error), b = Wave::load(to[0].files[1], error), c = Wave::load(to[1].files[1], error);
        CHECK(a && b && c && a->frames == 2 * kRate && b->frames == 4 * kRate && std::llabs(c->frames - 4 * kRate) < 3);
        if (a && b) CHECK(std::fabs(a->at(kRate, 1) - 1.5f * x[static_cast<size_t>(4 * kRate + 1)]) < 1e-6f && std::fabs(a->at(0, 1)) < 1e-3f && std::fabs(a->at(2 * kRate - 1, 1)) < 1e-3f && std::fabs(b->at(0, 1) - 1.5f * .25f) < 1e-4f);
        std::atomic<bool> halt{true};
        to[0].files = {file("x.flac"), file("y.flac")};
        CHECK(!writeVinyl({{w, 0, kRate, 0, 0}, {w, 0, kRate, 0, 0}}, 1, to, nullptr, &halt, error) && !std::filesystem::exists(file("x.flac")));
        std::error_code busy;
        std::filesystem::remove_all(dir, busy);
    }
    const auto t = titlesFrom("A1. So What 9:22\r\nA2 Freddie Freeloader\t9:46\n\n  03 - Blue in Green (5:37)\n4) All Blues\n1999 6:15\n99 Luftballons\nB2\tFlamenco Sketches\n21 Guns\n2:00 am\n5. 7:30\n7 Seconds 5:06\n");
    const std::vector<std::string> good{"So What", "Freddie Freeloader", "Blue in Green", "All Blues", "1999", "99 Luftballons", "Flamenco Sketches", "21 Guns", "2:00 am"};
    for (size_t i = 0; i < good.size(); ++i) if (i >= t.size() || t[i] != good[i]) { std::printf("title %d: \"%s\"\n", static_cast<int>(i), i < t.size() ? t[i].c_str() : "-"); ++failures; }
    CHECK(!t.empty() && t.back() == "7 Seconds");
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures != 0;
}
