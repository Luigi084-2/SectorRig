// SPDX-License-Identifier: GPL-3.0-or-later
// The keyboard's loop and the instruments' loop in the same sound output, as the engine drives them: begun one with the
// other, whichever comes first, in bars or free, at any tempo; still together an hour later.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "arrange/AudioLoop.h"
#include "audio/Looper.h"

using namespace rt::audio;
using rt::arrange::AudioLoop;
using rt::arrange::Source;
using KState = Looper::State;
using AState = AudioLoop::State;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static int64_t g_now = 1;
static int64_t testClock() { return g_now; }

struct Out : MidiTarget {                               // notes the frame of each note of the keyboard's loop
    int64_t frame = 0;
    std::vector<int64_t> notes;
    void send(uint8_t status, uint8_t, uint8_t d2) override { if ((status & 0xF0) == 0x90 && d2 > 0 && (status & 0x0F) != 15) notes.push_back(frame); }
    void channelOff(int) override {}
    void render(float* out, unsigned n) override { std::fill_n(out, 2 * n, 0.0f); frame += n; }
};

struct Studio {
    Looper keys;
    AudioLoop loop;
    Out out;
    unsigned block;
    bool step = true;
    std::vector<int64_t> strikes;                       // when the guitar is struck
    std::vector<int64_t> heard;                         // when the loop gives a strike back
    float before = 0;
    explicit Studio(unsigned b) : block(b) { keys.setTiming(48000, 0); Looper::setTestClock(testClock); }
    ~Studio() { Looper::setTestClock(nullptr); }
    int64_t now() const { return out.frame; }
    void run(int64_t frames) {
        std::vector<float> x(2 * block), wet(2 * block), dry(block), o(2 * block);
        for (const int64_t end = now() + frames; now() < end;) {
            const int64_t at = now();
            g_now = 1 + at * 1000000000 / 48000;
            if (step) keys.setLead(loop.framesTo(keys.wantedLength()));
            keys.render(out, x.data(), block);
            g_now = 1 + now() * 1000000000 / 48000;
            for (unsigned i = 0; i < block; ++i) {
                float v = 0;
                for (int64_t s : strikes) if (at + i >= s + 1 && at + i < s + 41) v = .5f;      // the shortest card there is: one frame late
                dry[i] = wet[2 * i] = wet[2 * i + 1] = v;
            }
            std::fill(o.begin(), o.end(), 0.0f);
            const auto p = keys.pace();
            AudioLoop::Pace pace;
            pace.on = step; pace.playing = p.playing; pace.at = p.at; pace.length = p.length; pace.units = p.units; pace.started = p.started;
            loop.process(wet.data(), dry.data(), o.data(), block, 1, pace);
            for (unsigned i = 0; i < block; ++i) { const float v = o[2 * i]; if (v > .25f && before <= .25f) heard.push_back(at + i); before = v; }
            keys.poll();
            loop.poll();
        }
    }
};

// Each strike heard, against the nearest note of the keyboard's loop that it was played with (or OFFSET frames after).
static double apart(const std::vector<int64_t>& a, const std::vector<int64_t>& b, int64_t from) {
    double worst = 0;
    int n = 0;
    for (int64_t x : a) if (x >= from) {
        double d = 1e9;
        const auto i = std::lower_bound(b.begin(), b.end(), x);
        if (i != b.end()) d = std::min(d, std::fabs(static_cast<double>(*i - x)));
        if (i != b.begin()) d = std::min(d, std::fabs(static_cast<double>(*(i - 1) - x)));
        worst = std::max(worst, d);
        ++n;
    }
    return n ? worst : 1e9;
}

int main() {
    for (const unsigned block : {64u, 480u}) for (const int bpm : {97, 110, 143}) {
        // The keyboard first: two bars, a note on each beat. Then the guitar over it.
        Studio s(block);
        LoopGrid g;
        g.bars = true; g.bpm = bpm; g.barCount = 2;
        s.keys.setGrid(g);
        s.keys.setMetronome(false);
        s.keys.record(Sound());
        const double beat = 48000 * 60.0 / bpm;
        s.run(static_cast<int64_t>(4 * beat) / block * block);
        while (s.keys.countingIn()) s.run(block);
        const int64_t zero = s.now() / block * block;
        (void)zero;
        for (int i = 0; i < 8; ++i) { s.keys.input(0x90, 60, 100); s.run(static_cast<int64_t>(beat / 3)); s.keys.input(0x80, 60, 0); while (s.keys.position() * 8 < i + 1 && s.keys.overdubbing()) s.run(block); }
        CHECK(s.keys.state() == KState::Playing && !s.keys.overdubbing() && s.keys.layers().size() == 1);
        const int64_t n = s.keys.length();
        CHECK(std::llabs(n - std::llround(8 * beat)) <= 1);
        s.run(static_cast<int64_t>(beat * 2.3));                 // somewhere in it
        // Four bars, by the number.
        AudioLoop::Follow f{static_cast<double>(n) / 2, 4, 4};
        s.loop.record(Source::Guitar, "Guitar", f);
        s.run(block);
        CHECK(s.loop.state() == AState::Counting);
        while (s.loop.state() == AState::Counting) s.run(block);
        CHECK(s.loop.state() == AState::First);
        // Struck with the third note of the second turn.
        const auto next = [&](int k) { return s.out.notes.back() + std::llround(k * beat); };
        s.strikes = {next(3)};
        while (s.loop.state() == AState::First) s.run(block);
        CHECK(s.loop.length() == 2 * n && s.loop.bars() == 4);
        s.heard.clear();
        const int64_t from = s.now();
        s.run(2 * n * 40);
        const double early = apart(s.heard, s.out.notes, from);
        const size_t was = s.heard.size();
        CHECK(was >= 38);
        // An hour.
        s.run(48000 * 3600 / 4);
        const double late = apart(s.heard, s.out.notes, s.now() - 48000 * 60);
        std::printf("%d bpm, buffers of %u: the guitar %.0f frames from the note it was played with, %.0f after a quarter of an hour\n", bpm, block, early, late);
        CHECK(early <= block + 2 && std::fabs(late - early) <= 2);      // the notes of the test come at the edge of a buffer
        // Stopped together, started again together, from the start.
        s.keys.stop();
        s.loop.stop();
        s.run(9600);
        CHECK(s.loop.state() == AState::Stopped);
        s.heard.clear();
        s.out.notes.clear();
        s.keys.play();
        s.run(4 * n);
        CHECK(s.loop.state() == AState::Playing && s.heard.size() == 2 && std::fabs(apart(s.heard, s.out.notes, 0) - early) <= 2);
        // Three bars more on the keyboard: bars stay on bars.
        CHECK(s.keys.duplicate(0, 0, 2) == 2);
        s.run(6 * n);
        const int64_t t = s.now();
        s.run(20 * n);
        CHECK(std::fabs(apart(s.heard, s.out.notes, t) - early) <= 3);
        // The guitar's loop stopped, alone, then put back: where the keyboard is.
        s.loop.stop();
        s.run(static_cast<int64_t>(beat * 1.7));
        s.loop.play();
        const int64_t u = s.now();
        s.run(6 * n);
        CHECK(std::fabs(apart(s.heard, s.out.notes, u + 100) - early) <= 3);
    }
    {   // The keyboard free, the guitar free: closed near two turns, early then late: two turns.
        for (const double at : {1.8, 2.3}) {
            Studio s(256);
            s.run(4800);
            s.keys.record(Sound());
            s.keys.input(0x90, 60, 100);
            s.run(256 * 200);
            s.keys.input(0x80, 60, 0);
            s.run(256 * 200);
            s.keys.record(Sound());
            CHECK(s.keys.state() == KState::Playing);
            const int64_t n = s.keys.length();
            s.run(30000);
            s.loop.record(Source::Bass, "Bass", {static_cast<double>(n), 0, 0});
            while (s.loop.state() != AState::First) s.run(256);
            const int64_t begun = s.out.notes.back();
            s.run(static_cast<int64_t>(at * static_cast<double>(n)));
            s.strikes = {begun + 5 * n + 0};
            s.loop.record(Source::Bass, "Bass", {});
            while (s.loop.length() == 0) s.run(256);
            CHECK(s.loop.length() == 2 * n && s.loop.bars() == 0);
            // A layer over it, struck on the keyboard's note; it comes back on it.
            s.loop.record(Source::Bass, "Bass", {});
            while (s.now() < begun + 6 * n) s.run(256);
            s.loop.record(Source::Bass, "Bass", {});
            s.heard.clear();
            const int64_t from = s.now();
            s.run(20 * n);
            CHECK(apart(s.heard, s.out.notes, from) <= 2);
        }
    }
    for (const bool bars : {true, false}) {   // The guitar first, at a tempo that is not a whole number; the keyboard over it.
        Studio s(128);
        AudioLoop::Grid g;
        g.on = bars; g.bpm = 101.7; g.bars = 2; g.click = false;
        s.loop.setGrid(g);
        s.loop.record(Source::Guitar, "Guitar");
        while (s.loop.state() != AState::First) s.run(128);
        s.strikes = {s.now() + 1000};
        s.run(128 * 500);
        if (!bars) s.loop.record(Source::Guitar, "Guitar");
        while (s.loop.length() == 0) s.run(128);
        const int64_t n = s.loop.length();
        CHECK(s.loop.bars() == (bars ? 2 : 0));
        s.run(n / 2);
        Looper::Follow f;
        f.unit = static_cast<double>(n) / (bars ? 2 : 1);
        f.units = bars ? 4 : 1;
        f.hasGrid = bars;
        f.grid.bars = bars; f.grid.bpm = 102; f.grid.barCount = 4; f.grid.beat = f.unit / 4 / 48000;
        s.keys.follow(f);
        s.keys.setMetronome(false);
        s.keys.record(Sound());
        s.run(1000);
        CHECK(s.keys.countingIn() && s.keys.overdubbing());
        s.keys.input(0x90, 50, 100);                      // practice, before the start: not kept
        s.run(500);
        s.keys.input(0x80, 50, 0);
        while (s.keys.countingIn()) s.run(128);
        s.heard.clear();
        while (s.heard.empty()) s.run(128);
        s.keys.input(0x90, 60, 100);                      // with the guitar
        s.run(2000);
        s.keys.input(0x80, 60, 0);
        while (s.keys.overdubbing()) s.run(128);
        CHECK(s.keys.layers().size() == 1 && std::llabs(static_cast<int64_t>(s.keys.length()) - (bars ? 2 * n : n)) <= 1);
        CHECK(std::count_if(s.keys.layers()[0].events.begin(), s.keys.layers()[0].events.end(), [](const LoopEvent& e) { return (e.status & 0xF0) == 0x90; }) == 1);
        s.out.notes.clear();
        s.heard.clear();
        const int64_t from = s.now();
        s.run(48000 * 900);
        const double early = apart({s.out.notes.begin(), s.out.notes.begin() + 5}, s.heard, from), late = apart({s.out.notes.end() - 5, s.out.notes.end()}, s.heard, from);
        std::printf("the guitar first, %s: the keyboard %.0f frames from it, %.0f after a quarter of an hour\n", bars ? "in bars" : "free", early, late);
        CHECK(early <= 130 && std::fabs(late - early) <= 2);
        // The keyboard stopped alone, then joined again with the next turn of the guitar.
        s.keys.stop();
        s.run(n / 3);
        s.keys.join(true);
        s.keys.play();
        s.out.notes.clear();
        s.run(8 * n);
        CHECK(!s.out.notes.empty() && std::fabs(apart(s.out.notes, s.heard, 0) - early) <= 2);
    }
    {   // Nothing played on the keyboard: no empty loop left behind.
        Studio s(256);
        s.loop.record(Source::Guitar, "Guitar");
        s.run(48000);
        s.loop.record(Source::Guitar, "Guitar");
        s.run(256);
        s.keys.follow({static_cast<double>(s.loop.length()), 1, false, {}});
        s.keys.record(Sound());
        s.run(48000 * 3);
        CHECK(s.keys.state() == KState::Empty && s.keys.length() == 0 && s.loop.state() == AState::Playing);
    }
    {   // Not in step: each as before.
        Studio s(256);
        s.step = false;
        s.loop.record(Source::Voice, "Voice");
        s.run(48000);
        s.loop.record(Source::Voice, "Voice");
        s.run(256);
        CHECK(s.loop.state() == AState::Playing && s.loop.length() == 48128);
        // Waiting for a loop that never plays: a second, then it goes.
        Studio w(256);
        w.loop.record(Source::Voice, "Voice", {50000, 1, 0});
        w.run(24000);
        CHECK(w.loop.state() == AState::Counting);
        w.run(30000);
        CHECK(w.loop.state() == AState::First);
        w.loop.stop();                                      // stopped: up to the end of its turn, then silent
        w.run(60000);
        CHECK(w.loop.state() == AState::Stopped && w.loop.length() == 50000);
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures != 0;
}
