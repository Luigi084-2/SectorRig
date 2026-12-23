// SPDX-License-Identifier: GPL-3.0-or-later
// The loop of the guitar, the bass and the voice, with a player made here who hears the loop and plays along through a
// sound card as late as a real one: layers fall where they were heard, the loop closes without a click, whatever is
// pressed when.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <random>
#include <thread>

#include "arrange/AudioLoop.h"
#include "rig/Delay.h"

using namespace rt::arrange;
using State = AudioLoop::State;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

// PLAY: what the player plays at a moment, from what reaches the ears at that moment. The sound card takes LATE there and back.
struct Studio {
    AudioLoop loop;
    int64_t late, now = 0;
    std::function<float(int64_t, float)> play = [](int64_t, float) { return 0.0f; };
    std::vector<float> heard;                     // what left the loop, by moment of the ears
    std::deque<float> coming, going;              // half of the delay on the way in, half on the way out
    explicit Studio(int64_t l) : late(l), coming(static_cast<size_t>(std::max<int64_t>(64, l / 2)), 0.0f), going(static_cast<size_t>(l) - coming.size(), 0.0f) {}
    void run(int64_t frames) {
        constexpr int n = 64;
        for (int64_t done = 0; done < frames; done += n) {
            float wet[2 * n], dry[n], out[2 * n]{};
            for (int i = 0; i < n; ++i) { dry[i] = coming[static_cast<size_t>(i)]; wet[2 * i] = wet[2 * i + 1] = dry[i]; }
            loop.process(wet, dry, out, n, late);
            for (int i = 0; i < n; ++i) { coming.pop_front(); going.push_back(out[2 * i]); const float ear = going.front(); going.pop_front(); coming.push_back(play(now + i, ear)); heard.push_back(ear); }
            now += n;
            loop.poll();
        }
    }
};
static int64_t peakAt(const std::vector<float>& x) {   // frame of the loudest sample of an interleaved sound
    size_t b = 0;
    for (size_t i = 0; i < x.size(); i += 2) if (std::fabs(x[i]) > std::fabs(x[b])) b = i;
    return static_cast<int64_t>(b / 2);
}
static double steepest(const std::vector<float>& x, size_t from) { double w = 0; for (size_t i = from + 1; i < x.size(); ++i) w = std::max<double>(w, std::fabs(x[i] - x[i - 1])); return w; }

// The delay of a card, found from what comes back: soft, noisy, upside down; not found in noise alone.
static void delays() {
    std::mt19937 g(3);
    std::normal_distribution<float> noise(0, 1);
    struct { int delay; float level, hiss; bool found; } cases[] = {{0, 1, 0, true}, {1031, .5f, 0, true}, {2500, -.02f, .0005f, true}, {9000, .3f, .01f, true}, {15000, .1f, .002f, true}, {700, 0, .05f, false}, {700, 0, 0, false}, {21000, .5f, 0, false}};
    for (const auto& c : cases) for (const unsigned size : {128u, 480u, 1024u}) {
        rt::rig::DelayProbe p;
        p.start(48000);
        std::vector<float> line(48000 * 5, 0.0f), in(size), out(2 * size);
        size_t at = 0;
        while (p.running()) {
            for (unsigned i = 0; i < size; ++i) in[i] = line[at + i] + c.hiss * noise(g);
            p.hear(in.data(), size);
            std::fill(out.begin(), out.end(), 0.0f);
            p.render(out.data(), size);
            // The card gives back what was sent; within the buffer, only what a real one could.
            for (unsigned i = 0; i < size; ++i) line[at + i + static_cast<size_t>(c.delay) + size] += c.level * out[2 * i];
            at += size;
        }
        const double r = p.result();
        if (c.found) CHECK(std::fabs(r - (c.delay + static_cast<int>(size))) < 3); else CHECK(r < 0);
    }
}

int main() {
    delays();
    for (const int64_t late : {64, 960, 3000}) {
        // A sine whose period has nothing to do with the loop: the worst for its closing.
        Studio s(late);
        const auto sine = [](int64_t t) { return .3f * static_cast<float>(std::sin(static_cast<double>(t) * .0321)); };
        s.play = [&](int64_t t, float) { return sine(t); };
        s.run(9600);
        s.loop.record(Source::Guitar, "Guitar");
        s.run(64);
        CHECK(s.loop.state() == State::First);
        s.run(48000 - 64);
        s.loop.record(Source::Guitar, "Guitar");
        s.run(64);
        CHECK(s.loop.state() == State::Playing && s.loop.length() == 48000 && s.loop.layers().size() == 1);
        const size_t from = s.heard.size();
        s.run(9600);                             // the player does not stop dead
        s.play = [](int64_t, float) { return 0.0f; };
        s.run(48000 * 4 - 9600);
        const double slope = steepest(s.heard, from);
        std::printf("delay %lld: steepest step %.4f (the sine itself %.4f)\n", static_cast<long long>(late), slope, .3 * .0321);
        CHECK(slope < .3 * .0321 * 1.6);
        // It is what was played, from the button on, heard as it was played: the ears' moment for the ears' moment.
        CHECK(!s.loop.busy());
        const auto one = s.loop.render(s.loop.layers()[0], 1);
        double off = 0;
        for (int64_t i = 1000; i < 47000; ++i) off = std::max<double>(off, std::fabs(one[static_cast<size_t>(2 * i)] - sine(9600 + late - std::max<int64_t>(64, late / 2) + i)));
        CHECK(off < 1e-6);
        // A second layer: a click played exactly when the first sample over .29 of the loop is heard.
        s.loop.record(Source::Bass, "Bass");
        s.run(6400);
        CHECK(s.loop.state() == State::Overdub);
        int64_t clicked = -1;
        s.play = [&](int64_t t, float ear) { if (clicked < 0 && ear > .29f) { clicked = t; return .8f; } return 0.0f; };
        s.run(24000);
        s.loop.record(Source::Bass, "Bass");
        s.run(9600);
        CHECK(clicked > 0 && s.loop.state() == State::Playing && !s.loop.busy() && s.loop.layers().size() == 2);
        const auto two = s.loop.render(s.loop.layers()[1], 1);
        const int64_t at = peakAt(two);
        CHECK(two[static_cast<size_t>(2 * at)] > .79f);
        CHECK(one[static_cast<size_t>(2 * at)] > .29f && one[static_cast<size_t>(2 * at)] < .3f);   // there, on the first layer
        // And both are heard together from now on.
        size_t clicks = 0;
        const size_t f2 = s.heard.size();
        s.play = [](int64_t, float) { return 0.0f; };
        s.run(48000 * 3);
        for (size_t i = f2; i < s.heard.size(); ++i) clicks += s.heard[i] > 1.0f;
        CHECK(clicks == 3);
        // Mute, volume, undo, redo, stop, play.
        s.loop.setMute(s.loop.layers()[0].id, true);
        s.loop.setVolume(s.loop.layers()[1].id, .5f);
        s.run(4800);
        size_t f3 = s.heard.size();
        s.run(48000);
        double top = 0;
        for (size_t i = f3; i < s.heard.size(); ++i) top = std::max<double>(top, std::fabs(s.heard[i]));
        CHECK(std::fabs(top - .4) < .01);
        s.loop.setMute(s.loop.layers()[0].id, false);
        CHECK(s.loop.undo() && s.loop.layers().size() == 1 && s.loop.redo() && s.loop.layers().size() == 2 && !s.loop.redo());
        s.loop.play();
        s.run(4800);
        CHECK(s.loop.state() == State::Stopped);
        f3 = s.heard.size();
        s.run(4800);
        CHECK(std::all_of(s.heard.begin() + static_cast<long>(f3), s.heard.end(), [](float v) { return v == 0; }));
        s.loop.play();
        s.run(64);
        CHECK(s.loop.state() == State::Playing);
        CHECK(s.loop.undo() && s.loop.undo() && !s.loop.undo());
        s.run(256);
        CHECK(s.loop.state() == State::Empty && s.loop.layers().empty());
        CHECK(s.loop.redo());                       // the loop comes back, playing
        s.run(256);
        CHECK(s.loop.state() == State::Playing && s.loop.length() == 48000);
        s.loop.clear();
        s.run(256);
        CHECK(s.loop.state() == State::Empty);
    }
    for (const int64_t late : {64, 960, 3000}) {   // begins with the first note: its attack whole, and the loop as long as what was played
        Studio s(late);
        const int64_t note = 20000, length = 60032;
        s.play = [&](int64_t t, float) { const int64_t k = t - note; return k < 0 ? .002f * static_cast<float>(t % 7) / 7 : (k % length < 3000 ? .5f * static_cast<float>(std::sin(k % length * .06) * (1 - k % length / 3000.0)) : 0.0f); };
        s.loop.setOnSound(true);
        s.loop.record(Source::Guitar, "Guitar");
        s.run(6400);
        CHECK(s.loop.state() == State::Waiting);
        while (s.now < note + length) s.run(64);
        s.loop.record(Source::Guitar, "Guitar");    // pressed on the beat the player feels
        s.run(9600);
        s.play = [](int64_t, float) { return 0.0f; };
        s.run(length * 2);
        const int64_t n = s.loop.length();
        std::printf("on the first note, delay %lld: loop of %lld for %lld\n", static_cast<long long>(late), static_cast<long long>(n), static_cast<long long>(length));
        CHECK(std::llabs(n - length) <= 64);
        const auto x = s.loop.render(s.loop.layers()[0], 1);
        int64_t first = 0;
        while (first < n && std::fabs(x[static_cast<size_t>(2 * first)]) < .02f) ++first;
        CHECK(first > 400 && first < 600);
        float top = 0;
        for (int64_t i = first; i < first + 200; ++i) top = std::max(top, std::fabs(x[static_cast<size_t>(2 * i)]));
        CHECK(top > .45f);                          // not softened by the fade
        CHECK(steepest(s.heard, static_cast<size_t>(note + length)) < .045);
    }
    {   // In bars: a bar of count-in, then the exact length by itself.
        Studio s(960);
        AudioLoop::Grid g;
        g.on = true; g.bpm = 137; g.beats = 3; g.bars = 2;
        s.loop.setGrid(g);
        const int64_t beat = std::llround(60.0 * kRate / 137);
        s.loop.record(Source::Voice, "Voice");
        s.run(64);
        CHECK(s.loop.state() == State::Counting && s.loop.countIn() == 3);
        int64_t clicks = 0;
        s.run(beat * 3 + 640);
        for (size_t i = 1; i + 1 < s.heard.size(); ++i) if (std::fabs(s.heard[i]) > .01f && (i < 200 || std::all_of(s.heard.begin() + static_cast<long>(i) - 200, s.heard.begin() + static_cast<long>(i), [](float v) { return std::fabs(v) < .01f; }))) { ++clicks; i += 4000; }
        CHECK(clicks == 4 && s.loop.state() == State::First);
        s.run(beat * 6);
        CHECK(s.loop.state() == State::Playing && s.loop.length() == beat * 6);
        s.loop.record(Source::Voice, "Voice");
        s.run(640);
        s.loop.finish();
        s.run(4800);
        CHECK(s.loop.state() == State::Playing && s.loop.layers().size() == 2);
    }
    {   // Pressed twice by mistake, given up while counting or waiting: nothing stays.
        Studio s(960);
        s.loop.record(Source::Guitar, "x");
        s.run(2000);
        s.loop.record(Source::Guitar, "x");
        s.run(640);
        CHECK(s.loop.state() == State::Empty && s.loop.layers().empty());
        s.loop.setOnSound(true);
        s.loop.record(Source::Guitar, "x");
        s.run(640);
        s.loop.record(Source::Guitar, "x");
        s.run(640);
        CHECK(s.loop.state() == State::Empty && s.loop.layers().empty());
        s.loop.record(Source::Guitar, "x");
        s.run(640);
        s.loop.finish();
        s.run(640);
        CHECK(s.loop.state() == State::Empty && s.loop.layers().empty());
    }
    {   // Given back as it was kept; a layer in the middle taken away.
        Studio s(960);
        std::vector<AudioLoop::Layer> l;
        for (int k = 0; k < 3; ++k) {
            AudioLoop::Layer a;
            a.sound = std::make_shared<AudioLoop::Sound>(20000);
            for (int i = 0; i < 40000; ++i) a.sound->data[i] = .1f * static_cast<float>(1 << k);
            l.push_back(a);
        }
        s.loop.restore(20000, l);
        s.run(64);
        CHECK(s.loop.state() == State::Stopped && s.loop.length() == 20000);
        s.loop.play();
        s.run(9600);
        CHECK(std::fabs(s.heard.back() - .7f) < .001);
        s.loop.remove(s.loop.layers()[1].id);
        s.run(9600);
        CHECK(std::fabs(s.heard.back() - .5f) < .001);
        CHECK(steepest(s.heard, 0) < .21);          // the layer goes at once: one step, no more
        CHECK(s.loop.render(s.loop.layers()[0], 3).size() == 120000);
    }
    {   // Everything pressed at random while it plays: finite, and nothing freed too early (seen by the address checker).
        AudioLoop loop;
        std::atomic<bool> done{false};
        bool ok = true;
        std::thread audio([&] {
            std::vector<float> wet(512, .1f), dry(256, .1f), out(512);
            while (!done) { std::fill(out.begin(), out.end(), 0.0f); loop.process(wet.data(), dry.data(), out.data(), 256, 500); for (float v : out) ok = ok && std::isfinite(v); }
        });
        std::mt19937 g(5);
        for (int i = 0; i < 3000; ++i) {
            switch (g() % 12) {
            case 0: case 1: case 2: case 3: loop.record(static_cast<Source>(g() % 3), "x"); break;
            case 4: loop.play(); break;
            case 5: loop.undo(); break;
            case 6: loop.redo(); break;
            case 7: if (!loop.layers().empty()) loop.remove(loop.layers()[g() % loop.layers().size()].id); break;
            case 8: loop.setOnSound(g() % 2); break;
            case 9: loop.finish(); break;
            case 10: if (g() % 8 == 0) loop.clear(); break;
            default: loop.stop();
            }
            std::this_thread::sleep_for(std::chrono::microseconds(g() % 400));
            loop.poll();
            for (const auto& l : loop.layers()) (void)l.sound->peaks[3].load();
        }
        done = true;
        audio.join();
        CHECK(ok);
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
