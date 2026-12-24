// SPDX-License-Identifier: GPL-3.0-or-later
// The album: its limiter, its bands, its loudness, its files. No sound card, no window.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include <sndfile.h>

#include "arrange/Album.h"
#include "arrange/AlbumFiles.h"
#include "arrange/Loudness.h"
#include "rig/Eq.h"

using namespace rt::arrange;
namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
constexpr double kPi = 3.14159265358979323846;

double db(double x) { return 20 * std::log10(std::fabs(x) + 1e-15); }

// Music of a kind: a beat, a bass, chords and a hiss, with a quiet beginning.
std::vector<float> music(double seconds, float level, unsigned seed, float breath = .04f) {
    std::mt19937 g(seed);
    // Not std::normal_distribution: each system has its own, and the sound would not be the same everywhere.
    const auto hiss = [](std::mt19937& r) { float s = 0; for (int k = 0; k < 12; ++k) s += static_cast<float>(r() >> 8) / 16777216.0f; return s - 6; };
    std::vector<float> x;
    const auto n = static_cast<size_t>(seconds * kRate);
    x.reserve(2 * n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kRate, beat = std::fmod(t, .5);
        const double kick = .8 * std::exp(-beat * 18) * std::sin(2 * kPi * (50 + 80 * std::exp(-beat * 40)) * beat);
        const double bass = .3 * std::sin(2 * kPi * 73.4 * t), pad = .08 * (std::sin(2 * kPi * 440 * t) + std::sin(2 * kPi * 554.4 * t + 1) + std::sin(2 * kPi * 659.3 * t + 2));
        const float air = breath * hiss(g) * static_cast<float>(std::exp(-std::fmod(t, .25) * 20));
        const double rise = std::min(1.0, .3 + t / 3);
        x.push_back(level * static_cast<float>(rise * (kick + bass + pad * 1.3 + air)));
        x.push_back(level * static_cast<float>(rise * (kick + bass + pad * .7 - air)));
    }
    return x;
}
std::shared_ptr<const Wave> wave(const std::vector<float>& x) { return Wave::make(x, 2, "test"); }

// The true peak, worked out another way: sixteen points a sample, a long filter.
double truePeak(const std::vector<float>& x, size_t from, size_t to) {
    double top = 0;
    for (size_t c = 0; c < 2; ++c)
        for (size_t i = std::max<size_t>(from, 40); i + 40 < to; ++i) {
            if (std::fabs(x[2 * i + c]) < .55f) continue;            // nothing near the ceiling there
            for (int p = 0; p < 16; ++p) {
                double s = 0;
                const double f = p / 16.0;
                for (int k = -32; k <= 32; ++k) { const double d = f - k; s += x[2 * static_cast<size_t>(static_cast<long>(i) + k) + c] * (std::fabs(d) < 1e-9 ? 1 : std::sin(kPi * d) / (kPi * d) * (.5 + .5 * std::cos(kPi * d / 33.5))); }
                top = std::max(top, std::fabs(s));
            }
        }
    return top;
}

double tone(const std::vector<float>& x, double hz, double rate, size_t from, size_t n, size_t c) {   // its level
    std::complex<double> s = 0;
    double w = 0;
    for (size_t i = 0; i < n; ++i) { const double h = .5 - .5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n)); w += h; s += h * x[2 * (from + i) + c] * std::polar(1.0, -2 * kPi * hz * static_cast<double>(i) / rate); }
    return 2 * std::abs(s) / w;
}

} // namespace

int main() {
    const std::string dir = (std::filesystem::temp_directory_path() / ("sectorrig-album-" + std::to_string(std::random_device{}()))).string();
    std::filesystem::create_directories(dir);
    const auto file = [&](const char* n) { return dir + "/" + n; };
    std::string error;

    {   // The limiter: the wave between the samples stays under the ceiling, what is under it is left alone.
        std::vector<float> x;
        for (int i = 0; i < kRate; ++i) { const float v = static_cast<float>(std::sin(kPi / 2 * i + kPi / 4)) * (i > 24000 ? 1.6f : .5f); x.push_back(v); x.push_back(-v); }   // samples at .707 of the wave
        for (const auto& in : {x, music(3, 2.5f, 5), music(2, 5, 6, .12f), music(2, 2.5f, 7, .3f), music(2, 5, 8, .3f)}) {      // the last ones: far more hiss than any cymbal
            Limiter l;
            std::vector<float> o = in;
            for (size_t i = 0; i + 1 < o.size(); i += 2) l.run(o[i], o[i + 1], rt::rig::dbToGain(-1));
            const double top = db(truePeak(o, 0, o.size() / 2));
            std::printf("limiter at -1: true peak %.2f dB\n", top);
            CHECK(top < -.99 && top > -1.3);
        }
        Limiter l;
        std::vector<float> o = x;
        for (size_t i = 0; i + 1 < o.size(); i += 2) l.run(o[i], o[i + 1], rt::rig::dbToGain(-1));
        double apart = 0;
        for (size_t i = 0; i < 20000; ++i) apart = std::max<double>(apart, std::fabs(o[2 * (i + Limiter::kLatency)] - x[2 * i]));
        CHECK(apart < 1e-5);
    }
    {   // Three bands, added up again: every frequency as it was. Then each on its own.
        auto b = rt::rig::findSpec("studio.bands")->make(*rt::rig::findSpec("studio.bands"));
        double worst = 0;
        const auto level = [&](double hz, float amp) {
            b->prepare(kRate);
            std::vector<float> x, y;
            for (int i = 0; i < 48000; ++i) { const auto v = amp * static_cast<float>(std::sin(2 * kPi * hz * i / kRate)); x.push_back(v); x.push_back(v); }
            y.resize(x.size());
            for (size_t i = 0; i + 256 <= x.size(); i += 256) { const float* in[1] = {&x[i]}; b->process(in, &y[i], 128); }
            return db(tone(y, hz, kRate, 24000, 19200, 0) / amp);
        };
        for (double hz : {30., 100., 140., 200., 600., 2000., 4500., 7000., 15000.}) worst = std::max(worst, std::fabs(level(hz, .3f)));
        std::printf("three bands doing nothing: %.4f dB away at worst\n", worst);
        CHECK(worst < .01);
        b->setValue(2, -30); b->setValue(3, 4);
        CHECK(level(60, .3f) < -8 && std::fabs(level(1000, .3f)) < .1 && std::fabs(level(9000, .3f)) < .1);
        b->setValue(3, 1); b->setValue(10, 5);
        CHECK(std::fabs(level(60, .1f)) < .1 && std::fabs(level(11000, .1f) - 5) < .3);
    }
    {   // The width.
        auto w = rt::rig::findSpec("studio.width")->make(*rt::rig::findSpec("studio.width"));
        const auto run = [&](float width, float mono, double hz, double& l, double& r) {
            w->setValue(0, width); w->setValue(1, mono);
            w->prepare(kRate);
            std::vector<float> x, y;
            for (int i = 0; i < 48000; ++i) { x.push_back(.2f * static_cast<float>(std::sin(2 * kPi * hz * i / kRate))); x.push_back(0); }
            y.resize(x.size());
            for (size_t i = 0; i + 256 <= x.size(); i += 256) { const float* in[1] = {&x[i]}; w->process(in, &y[i], 128); }
            l = tone(y, hz, kRate, 24000, 19200, 0); r = tone(y, hz, kRate, 24000, 19200, 1);
        };
        double l, r;
        run(100, 20, 500, l, r); CHECK(std::fabs(l - .2) < 1e-3 && r < 1e-4);
        run(0, 20, 500, l, r); CHECK(std::fabs(l - .1) < 1e-3 && std::fabs(r - .1) < 1e-3);
        run(100, 300, 60, l, r); CHECK(std::fabs(l - r) < 2e-3);
        run(100, 100, 3000, l, r); std::printf("mono under 100 Hz, at 3 kHz: left %.4f, right %.4f\n", l, r); CHECK(std::fabs(l - .2) < 2e-3 && r < .012);
    }
    {   // 44.1 kHz: long enough, no seam, nothing folded back.
        for (const double hz : {997., 19000.}) {
            ToCdRate to;
            std::vector<float> out;
            std::mt19937 g(1);
            std::vector<float> x;
            for (int i = 0; i < 160 * 600; ++i) { const auto v = static_cast<float>(.5 * std::sin(2 * kPi * hz * i / kRate)); x.push_back(v); x.push_back(-v); }
            for (size_t i = 0; i < x.size() / 2;) { const int n = static_cast<int>(std::min<size_t>(1 + g() % 700, x.size() / 2 - i)); to.push(&x[2 * i], n, out); i += static_cast<size_t>(n); }
            to.finish(out);
            CHECK(out.size() / 2 == 147 * 600);
            double off = 0;
            for (size_t i = 200; i < 147 * 600 - 200; ++i) off = std::max(off, std::fabs(out[2 * i] - .5 * std::sin(2 * kPi * hz * static_cast<double>(i) / 44100)));
            std::printf("48 to 44.1 kHz at %.0f Hz: error %.1f dB\n", hz, db(off / .5));
            CHECK(db(off / .5) < (hz < 1000 ? -100 : -80));
        }
        ToCdRate to;
        std::vector<float> out, x;
        for (int i = 0; i < 48000; ++i) { const auto v = static_cast<float>(.5 * std::sin(2 * kPi * 23500 * i / kRate)); x.push_back(v); x.push_back(v); }
        to.push(x.data(), 48000, out);
        double top = 0;
        for (size_t i = 400; i < out.size() - 400; ++i) top = std::max<double>(top, std::fabs(out[i]));
        std::printf("23.5 kHz, which 44.1 kHz cannot hold: %.1f dB\n", db(top / .5));
        CHECK(db(top / .5) < -80);
    }

    // An album of three: loud, quiet, ordinary.
    Album a;
    CHECK(a.length() == 0 && a.at(0) == -1);
    const float levels[3] = {.8f, .15f, .4f};
    int ids[3];
    for (int i = 0; i < 3; ++i) {
        // Through a file, as the program does: played from the disk.
        const std::string f = file(("song" + std::to_string(i) + ".wav").c_str());
        CHECK(saveStereo(f, music(6 + i, levels[i], static_cast<unsigned>(i)), error));
        Song s;
        s.title = "Song " + std::to_string(i + 1);
        s.wave = openMapped(f, error);
        CHECK(s.wave && s.wave->map && s.wave->frames == (6 + i) * kRate && s.wave->channels == 2);
        if (!s.wave) return 1;
        const auto again = Wave::load(f, error);
        CHECK(again && again->frames == s.wave->frames && again->peaks.size() == s.wave->peaks.size());
        double apart = 0;
        for (int64_t k = 0; again && k < again->frames; ++k) for (int c = 0; c < 2; ++c) apart = std::max<double>(apart, std::fabs(again->at(k, c) - s.wave->at(k, c)));
        CHECK(apart < 2.5e-7);                    // the last of the 24 bits
        s.lufs = loudnessOf(*s.wave);
        ids[i] = a.add(s);
    }
    CHECK(!openMapped(file("nothing.wav"), error) && !error.empty());
    CHECK(a.start(0) == 0 && a.start(1) >= a.end(0) + 2 * kRate && a.start(1) % Album::kSector == 0 && a.start(2) % Album::kSector == 0);
    CHECK(a.at(100) == 0 && a.at(a.end(0) + 10) == 1 && a.at(a.length() + 5) == 2);
    a.setLevels(-14, .4, -1);
    const double quiet = a.songs()[0].lufs - a.songs()[1].lufs;
    CHECK(std::fabs(quiet - 14.5) < 1 && std::fabs(a.wanted(0) + 14) < 1e-9 && std::fabs(a.wanted(1) + 14 + .4 * 12) < 1e-9);
    // The effects: turned a little, heard, saved in the copies.
    auto& desk = a.desk();
    const auto fx = [&](size_t i) { return desk.tracks()[0].fx[i].id; };
    desk.setKnob(a.track(), fx(0), 4, 2);
    desk.setKnob(a.track(), fx(1), 3, 2);
    desk.setKnob(a.track(), fx(2), 0, 120);
    a.changed();
    const auto measure = [&] {
        const Mastered m(a);
        for (int i = 0; i < 3; ++i) {
            const auto r = m.measure(i, nullptr);
            CHECK(r.ok);
            Song s = a.songs()[static_cast<size_t>(i)];
            s.measured = s.known = true; s.gain = r.gain; s.aim = r.aim; s.masterLufs = r.lufs; s.peak = r.peak; s.limited = r.limited;
            a.change(s);
        }
    };
    measure();
    for (int i = 0; i < 3; ++i) {
        const Song& s = a.songs()[static_cast<size_t>(i)];
        std::printf("song %d: mix %.1f LUFS, master %.2f (wanted %.2f), true peak %.2f, limited %.1f dB\n", i + 1, s.lufs, s.masterLufs, a.wanted(i), s.peak, s.limited);
        CHECK(s.measured && std::fabs(s.masterLufs - a.wanted(i)) < .15 && s.peak < -.98);
    }
    // Written whole: the same loudness, song by song; the ceiling; the length.
    std::vector<float> out;
    CHECK(Mastered(a).run([&](const float* x, int n, int64_t at) { CHECK(at == static_cast<int64_t>(out.size() / 2)); out.insert(out.end(), x, x + 2 * n); return true; }, nullptr, nullptr));
    CHECK(static_cast<int64_t>(out.size() / 2) == a.length());
    for (int i = 0; i < 3; ++i) {
        const std::vector<float> part(out.begin() + 2 * a.start(i), out.begin() + 2 * a.end(i));
        CHECK(std::fabs(Arrange::loudness(part) - a.wanted(i)) < .3);
    }
    CHECK(db(truePeak(out, 0, out.size() / 2)) < -.98);
    for (int64_t i = a.end(0) + 4800; i < a.start(1); ++i) if (std::fabs(out[static_cast<size_t>(2 * i)]) > 1e-4f) { CHECK(!"the gap is silent"); break; }
    {   // Heard: the same sound as written.
        desk.seek(0);
        desk.play();
        std::vector<float> live, b(960);
        while (static_cast<int64_t>(live.size() / 2) < 10 * kRate) { desk.render(b.data(), 480); live.insert(live.end(), b.begin(), b.end()); }
        desk.stop();
        double worst = 0, power = 0;
        for (size_t i = 24000; i < 9 * static_cast<size_t>(kRate); ++i) { const double d = live[2 * (i + Limiter::kLatency)] - out[2 * i]; worst += d * d; power += out[2 * i] * out[2 * i]; }
        std::printf("played against written: %.1f dB\n", 10 * std::log10(worst / power));
        CHECK(10 * std::log10(worst / power) < -45);
        // Before mastering, as loud.
        a.setBare(true);
        desk.seek(0); desk.play();
        live.clear();
        while (static_cast<int64_t>(live.size() / 2) < 6 * kRate) { desk.render(b.data(), 480); live.insert(live.end(), b.begin(), b.end()); }
        CHECK(std::fabs(Arrange::loudness(live) + 14) < 1.2);
        desk.stop();
        a.setBare(false);
    }
    // Louder: the limiter works, and says so.
    a.setLevels(-9, 0, -1);
    CHECK(!a.songs()[0].measured && a.wanted(1) == -9);
    measure();
    CHECK(std::fabs(a.songs()[1].masterLufs + 9) < .4 && a.songs()[1].limited > .5 && a.songs()[1].peak < -.98);
    // Moved, over one another, by hand.
    a.move(ids[2], -2);
    CHECK(a.songs()[0].id == ids[2] && a.songs()[0].measured);
    Song s = *a.song(ids[0]);
    s.gap = -1;
    a.change(s);
    CHECK(a.songs()[1].measured && a.start(1) < a.end(0) && a.start(1) % Album::kSector == 0);
    out.clear();
    CHECK(Mastered(a).run([&](const float* x, int n, int64_t) { out.insert(out.end(), x, x + 2 * n); return true; }, nullptr, nullptr));
    double step = 0;
    for (size_t i = 1; i < out.size() / 2; ++i) step = std::max<double>(step, std::fabs(out[2 * i]));
    CHECK(step < .9);
    s.offset = -3;
    a.change(s);
    CHECK(!a.songs()[1].measured && a.wanted(1) == -12 && a.songs()[0].measured && a.songs()[2].measured);     // the others do not change
    std::atomic<bool> stop{true};
    CHECK(!Mastered(a).measure(0, &stop).ok && !Mastered(a).run([](const float*, int, int64_t) { return true; }, nullptr, &stop));
    a.remove(ids[2]);
    CHECK(a.songs().size() == 2 && a.start(0) == 0);
    {   // The average spectrum: a tone where it is, the same whatever the level.
        std::vector<float> x;
        for (int i = 0; i < 4 * kRate; ++i) { const auto v = static_cast<float>(.1 * std::sin(2 * kPi * 1000 * i / kRate)); x.push_back(v); x.push_back(v); }
        const auto w = wave(x);
        const auto p = spectrum(*w, loudnessOf(*w));
        const auto top = std::max_element(p.begin(), p.end()) - p.begin();
        CHECK(top == static_cast<long>(3 * std::log2(1000 / 20.)) && p[5] < p[static_cast<size_t>(top)] - 60);
        for (float& v : x) v *= .25f;
        const auto q = spectrum(*wave(x), loudnessOf(*wave(x)));
        CHECK(std::fabs(q[static_cast<size_t>(top)] - p[static_cast<size_t>(top)]) < .1);
    }
    {   // Files, and what they say of themselves.
        const std::vector<float> x = music(3, .5f, 9);
        Tags t;
        t.title = "Été à Honfleur \xF0\x9F\x8E\xB8"; t.artist = "Les Œufs"; t.album = "Début"; t.albumArtist = "Les Œufs"; t.year = "2026"; t.genre = "Rock"; t.isrc = "FRABC2600012"; t.track = 3; t.tracks = 11;
        t.cover.assign(5000, 0x5A); t.coverType = "image/jpeg";
        for (const FileKind k : {FileKind::Wav24, FileKind::Wav16, FileKind::Flac24, FileKind::Flac16, FileKind::Mp3}) {
            const std::string f = file(("out" + std::to_string(static_cast<int>(k)) + "." + ending(k)).c_str());
            SoundWriter w;
            if (!w.open(f, k, k == FileKind::Wav16 ? 44100 : 48000, error)) { std::printf("%s: %s\n", ending(k), error.c_str()); CHECK(k == FileKind::Mp3); continue; }
            for (size_t i = 0; i < x.size() / 2; i += 1000) CHECK(w.write(&x[2 * i], 1000));
            CHECK(w.close(error) && writeTags(f, k, t, error));
            if (k == FileKind::Wav16) { CHECK(Wave::length(f) == static_cast<int64_t>(3. * kRate * kRate / 44100)); continue; }
            const auto r = Wave::load(f, error);
            CHECK(r && std::llabs(r->frames - 3 * kRate) < 3000);
            if (r && k != FileKind::Mp3) {
                double worst = 0, mean = 0;
                for (int64_t i = 0; i < r->frames; ++i) { const double d = r->at(i, 0) - x[static_cast<size_t>(2 * i)]; worst = std::max(worst, std::fabs(d)); mean += d; }
                std::printf("%s %d: %.2f steps of 16 bits at worst, %.2g on average\n", ending(k), static_cast<int>(k), worst * 32768, mean / static_cast<double>(r->frames));
                CHECK(worst < (k == FileKind::Flac16 ? 2.4 / 32768 : 1e-6) && std::fabs(mean / static_cast<double>(r->frames)) < 1e-6 + (k == FileKind::Flac16 ? 1e-6 : 0));
            }
            if (k != FileKind::Wav24) {
                std::ifstream in(std::filesystem::path(f), std::ios::binary);
                const std::string all{std::istreambuf_iterator<char>(in), {}};
                CHECK(all.find("FRABC2600012") != std::string::npos && all.find(std::string(5000, 0x5A)) != std::string::npos && all.find("image/jpeg") != std::string::npos);
                if (k != FileKind::Mp3) CHECK(all.find("TITLE=Été à Honfleur") != std::string::npos && all.find("TRACKNUMBER=3") != std::string::npos);
                std::string twice;
                CHECK(writeTags(f, k, t, error));
                std::ifstream in2(std::filesystem::path(f), std::ios::binary);
                twice.assign(std::istreambuf_iterator<char>(in2), {});
                CHECK(twice == all);                                  // written again: the same file
            }
        }
        const std::string cue = cueSheet("Début.wav", "Début", "Les \"Œufs\"", {{"Un", "", "FRABC2600001", 0, 0}, {"Deux", "Invité", "", 588 * 75 * 100, 588 * (75 * 102 + 7)}});
        CHECK(cue.find("TRACK 02 AUDIO\r\n    TITLE \"Deux\"\r\n    PERFORMER \"Invité\"\r\n    INDEX 00 01:40:00\r\n    INDEX 01 01:42:07\r\n") != std::string::npos);
        CHECK(cue.find("PERFORMER \"Les 'Œufs'\"") == 0 && cue.find("    ISRC FRABC2600001\r\n    INDEX 01 00:00:00") != std::string::npos);
        CHECK(cleanIsrc("fr-abc-26-00012") == "FRABC2600012" && cleanIsrc("12ABC2600012").empty() && cleanIsrc("FRABC26000").empty() && nextIsrc("FRABC2600099", 1) == "FRABC2600100" && nextIsrc("FRABC2699999", 1).empty());
    }
    {   // The album written: a file a song, and the CD, whose tracks begin where its sheet says.
        a.setLevels(-14, .4, -1);
        {
            const Mastered m(a);
            for (int i = 0; i < 2; ++i) { const auto r = m.measure(i, nullptr); Song q = a.songs()[static_cast<size_t>(i)]; q.measured = q.known = true; q.gain = r.gain; q.aim = r.aim; a.change(q); }
        }
        const Mastered m(a);
        std::vector<Output> to(3);
        to[0].kind = FileKind::Wav24; to[0].files = {file("p1.wav"), file("p2.wav")};
        to[1].kind = FileKind::Wav16; to[1].rate = 44100; to[1].files = {file("cd.wav")};
        to[2].kind = FileKind::Flac16; to[2].rate = 44100; to[2].files = {file("t1.flac"), file("t2.flac")}; to[2].tags.resize(2); to[2].tags[1].title = "Two";
        std::vector<Checked> seen;
        CHECK(deliver(m, to, seen, nullptr, nullptr, error));
        CHECK(seen.size() == 2 && std::fabs(seen[0].lufs - a.wanted(0)) < .3 && std::fabs(seen[1].lufs - a.wanted(1)) < .3 && seen[0].peak < -.9);
        const auto p1 = Wave::load(file("p1.wav"), error), p2 = Wave::load(file("p2.wav"), error);
        CHECK(p1 && p2 && p1->frames == a.start(1) && p1->frames + p2->frames == a.length());
        SF_INFO info{};
        const auto count = [&](const char* n) { info = {}; SNDFILE* f = sf_open(file(n).c_str(), SFM_READ, &info); std::vector<int> x(static_cast<size_t>(2 * info.frames)); sf_readf_int(f, x.data(), info.frames); sf_close(f); return x; };
        const auto cd = count("cd.wav"), t1 = count("t1.flac"), t2 = count("t2.flac");
        CHECK(info.samplerate == 44100 && static_cast<int64_t>(t1.size() / 2) == a.start(1) / 640 * 588 && t1.size() + t2.size() == cd.size());
        int64_t apart = 0;                               // cut without a seam: only the dither differs
        for (size_t i = 0; i < cd.size(); ++i) apart = std::max<int64_t>(apart, std::llabs(int64_t(cd[i]) - (i < t1.size() ? t1[i] : t2[i - t1.size()])));
        CHECK(apart <= 3 * 65536);
        to.resize(1);
        to[0].files = {file("no-such-folder/a.wav"), file("no-such-folder/b.wav")};
        error.clear();
        CHECK(!deliver(m, to, seen, nullptr, nullptr, error) && !error.empty());
        std::atomic<bool> halt{true};
        to[0].files = {file("x1.wav"), file("x2.wav")};
        CHECK(!deliver(m, to, seen, nullptr, &halt, error) && !std::filesystem::exists(file("x1.wav")));
    }
    a.clear();
    std::error_code busy;                                             // Windows keeps the files that are still mapped
    std::filesystem::remove_all(dir, busy);
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures != 0;
}
