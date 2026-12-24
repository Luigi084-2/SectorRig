// SPDX-License-Identifier: GPL-3.0-or-later
// The mixing desk: clips where they were put, cut and faded, the knobs, the limiter, the loudness measure against its
// reference, files at other rates, the transport, and changes made while it plays.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>

#include <sndfile.h>

#include "arrange/Arrange.h"

using namespace rt::arrange;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static std::shared_ptr<const Wave> tone(double hz, double seconds, float level, int channels = 1) {
    std::vector<float> x;
    for (int i = 0; i < seconds * kRate; ++i) for (int c = 0; c < channels; ++c) x.push_back(level * static_cast<float>(std::sin(2 * 3.14159265358979 * hz * i / kRate)));
    return Wave::make(x, channels, "");
}
static double rms(const std::vector<float>& x, double from, double to, int c) {
    double s = 0; int n = 0;
    for (auto i = static_cast<size_t>(from * kRate); i < static_cast<size_t>(to * kRate) && 2 * i + 1 < x.size(); ++i, ++n) s += x[2 * i + static_cast<size_t>(c)] * x[2 * i + static_cast<size_t>(c)];
    return 20 * std::log10(std::sqrt(s / std::max(1, n)) + 1e-9);
}

int main() {
    double lufs = 0;
    {   // EBU Tech 3341: 1 kHz at -23 dBFS on both sides is -23 LUFS.
        std::vector<float> x;
        for (int i = 0; i < 20 * kRate; ++i) { const float v = std::pow(10.0f, -23 / 20.0f) * static_cast<float>(std::sin(2 * 3.14159265358979 * 1000 * i / kRate)); x.push_back(v); x.push_back(v); }
        lufs = Arrange::loudness(x);
        std::printf("reference -23 LUFS: %.2f\n", lufs);
        CHECK(std::fabs(lufs + 23) < .1);
    }
    Arrange a;
    a.master().knob[Master::Glue].store(0);
    const int t1 = a.addTrack("One", Source::Guitar);
    const int c1 = a.addClip(t1, tone(440, 1, .1f), kRate);
    auto out = a.mixdown(0, lufs, nullptr, nullptr);
    CHECK(rms(out, 0, .98, 0) < -100);
    CHECK(std::fabs(rms(out, 1.1, 1.9, 0) - (-23.01)) < .1);           // as it is: 0.1 is -23 dB rms
    CHECK(rms(out, 2.1, 2.3, 0) < -80);
    a.tracks()[0].strip->knob[Strip::Pan].store(100);
    out = a.mixdown(0, lufs, nullptr, nullptr);
    CHECK(rms(out, 1.1, 1.9, 0) < -90 && rms(out, 1.1, 1.9, 1) > -21);
    a.tracks()[0].strip->knob[Strip::Pan].store(0);
    a.tracks()[0].strip->knob[Strip::Volume].store(-6);
    CHECK(std::fabs(rms(a.mixdown(0, lufs, nullptr, nullptr), 1.1, 1.9, 0) + 29.01) < .1);
    a.tracks()[0].strip->knob[Strip::Volume].store(0);
    a.tracks()[0].strip->knob[Strip::Reverb].store(100);
    CHECK(rms(a.mixdown(0, lufs, nullptr, nullptr), 2.1, 2.4, 0) > -60);   // a tail
    a.tracks()[0].strip->knob[Strip::Reverb].store(0);
    // Cut in two, the second half moved: silence between.
    a.remember();
    const int c2 = a.splitClip(t1, c1, kRate * 3 / 2);
    CHECK(c2 && a.tracks()[0].clips.size() == 2 && !a.splitClip(t1, c1, kRate * 9));
    out = a.mixdown(0, lufs, nullptr, nullptr);
    CHECK(std::fabs(rms(out, 1.1, 1.45, 0) + 23.01) < .1 && std::fabs(rms(out, 1.55, 1.9, 0) + 23.01) < .1);
    Clip c = a.tracks()[0].clips[1];
    c.start = kRate * 3;
    c.fadeOut = kRate / 2;
    a.setClip(t1, c);
    out = a.mixdown(0, lufs, nullptr, nullptr);
    CHECK(rms(out, 1.6, 2.9, 0) < -80 && rms(out, 3.0, 3.1, 0) > -26 && rms(out, 3.4, 3.49, 0) < -36);
    CHECK(a.undo() && a.tracks()[0].clips.size() == 1 && a.redo() && a.tracks()[0].clips.size() == 2 && !a.redo());
    // Recordings: on the same track when there is room, else another.
    CHECK(a.trackFor(Source::Guitar, "Guitar", kRate * 10, kRate) == t1);
    const int other = a.trackFor(Source::Guitar, "Guitar", kRate, kRate);
    CHECK(other != t1 && a.tracks().size() == 2 && a.tracks()[1].name == "Guitar 2");
    a.addClip(other, tone(1000, 1, .1f, 2), kRate);
    a.tracks()[1].strip->solo.store(true);
    a.tracks()[1].strip->mute.store(true);
    CHECK(rms(a.mixdown(0, lufs, nullptr, nullptr), 1.1, 1.4, 0) < -90);
    a.tracks()[1].strip->solo.store(false);
    // The limiter holds, whatever comes in; a loudness asked for is reached.
    a.tracks()[0].strip->knob[Strip::Volume].store(12);
    a.master().knob[Master::Loudness].store(18);
    out = a.mixdown(0, lufs, nullptr, nullptr);
    float peak = 0;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    std::printf("limiter: peak %.3f\n", peak);
    CHECK(peak < .8915f && peak > .8f);
    a.tracks()[0].strip->knob[Strip::Volume].store(0);
    a.master().knob[Master::Loudness].store(0);
    out = a.mixdown(-14, lufs, nullptr, nullptr);
    std::printf("asked for -14 LUFS: %.2f\n", lufs);
    CHECK(std::fabs(lufs + 14) < .5);
    {   // Effects, groups, automation, separate tracks.
        Arrange b;
        const auto tone = [](double hz, float level, double seconds = 4) {
            std::vector<float> x;
            for (int i = 0; i < seconds * kRate; ++i) x.push_back(level * static_cast<float>(std::sin(2 * 3.14159265358979 * hz * i / kRate)));
            return Wave::make(x, 1, "tone");
        };
        std::string why;
        const int t1 = b.addTrack("one", Source::Guitar), g = b.addTrack("group", Source::Group), t2 = b.addTrack("two", Source::Voice);
        b.addClip(t1, tone(220, .1f), 0);
        b.addClip(t2, tone(330, .1f), 0);
        CHECK(!b.addClip(g, tone(100, .1f), 0));
        CHECK(b.setGroup(t2, g) && !b.setGroup(g, g) && !b.setGroup(t1, t2));
        // An effect: what the curve says.
        const int eq = b.addFx(t1, "studio.eq");
        CHECK(eq && !b.addFx(t1, "nothing") && !b.addFx(t1, "mixer"));
        b.setKnob(t1, eq, 6, 220); b.setKnob(t1, eq, 7, -12);
        CHECK(std::fabs(rms(b.stem(t1, nullptr, nullptr), 1, 3, 0) + 23.01 + 12) < .1);
        CHECK(std::fabs(rms(b.stem(t2, nullptr, nullptr), 1, 3, 0) + 23.01) < .1);
        b.tracks()[0].fx[0].block->bypass.store(true);
        CHECK(std::fabs(rms(b.stem(t1, nullptr, nullptr), 1, 3, 0) + 23.01) < .1);
        b.tracks()[0].fx[0].block->bypass.store(false);
        // The group's fader and effects act on its track; alone, muted.
        b.setKnob(g, 0, Strip::Volume, -6);
        CHECK(std::fabs(rms(b.stem(t2, nullptr, nullptr), 1, 3, 0) + 29.01) < .1);
        b.tracks()[1].strip->mute.store(true);
        CHECK(rms(b.stem(t2, nullptr, nullptr), 1, 3, 0) < -100);
        b.tracks()[1].strip->mute.store(false);
        b.setKnob(t2, 0, Strip::Reverb, 60); b.setKnob(t1, 0, Strip::Delay, 50);
        // The tracks one by one, added up: the mix before the master.
        const auto all = b.stem(0, nullptr, nullptr), one = b.stem(t1, nullptr, nullptr), two = b.stem(t2, nullptr, nullptr);
        double apart = 0;
        for (size_t i = 0; i < all.size(); ++i) apart = std::max<double>(apart, std::fabs(all[i] - (i < one.size() ? one[i] : 0) - (i < two.size() ? two[i] : 0)));
        std::printf("the tracks added up against the mix: %.1f dB\n", 20 * std::log10(apart + 1e-12));
        CHECK(apart < 2e-4);
        b.setKnob(t2, 0, Strip::Reverb, 0); b.setKnob(t1, 0, Strip::Delay, 0); b.setKnob(g, 0, Strip::Volume, 0);
        // An effect that holds the sound back: read earlier, it falls where it should.
        std::vector<float> clicks(2 * kRate);
        for (size_t k = 0; k < clicks.size(); ++k) clicks[k] = k < 12000 ? 0 : .2f * static_cast<float>(std::sin(2 * 3.14159265358979 * 200 * static_cast<double>(k) / kRate));
        b.clear();
        const int v = b.addTrack("voice", Source::Voice);
        b.addClip(v, Wave::make(clicks, 1, "clicks"), 0);
        const auto before = b.stem(v, nullptr, nullptr);
        CHECK(b.addFx(v, "voice.tune"));
        b.setKnob(v, b.tracks()[0].fx[0].id, 3, 0);      // no correction at all
        const auto after = b.stem(v, nullptr, nullptr);
        const auto onset = [](const std::vector<float>& m) { int i = 0; while (i < 40000 && std::fabs(m[2 * static_cast<size_t>(i)]) < .08f) ++i; return i; };
        const int shift = onset(after) - onset(before);
        std::printf("pitch correction on a track: %d frames late, of %d held back\n", shift, b.tracks()[0].fx[0].block->latency());
        CHECK(std::abs(shift) < 260);
        // Automation: down 20 dB in a second, exactly; the live desk does the same; the knob shows it.
        b.clear();
        const int a = b.addTrack("a", Source::Keys);
        b.addClip(a, tone(1000, .1f), 0);
        const int fx = b.addFx(a, "studio.eq");
        b.setCurve(a, {0, Strip::Volume, {{2 * kRate, -20}, {kRate, 0}}});
        CHECK(b.tracks()[0].curves[0].points[0].at == kRate && b.tracks()[0].curves[0].value(kRate * 3 / 2) == -10);
        auto y = b.stem(a, nullptr, nullptr);
        CHECK(std::fabs(rms(y, .2, .9, 0) + 23.01) < .05 && std::fabs(rms(y, 2.2, 3.8, 0) + 43.01) < .05 && std::fabs(rms(y, 1.49, 1.51, 0) + 33.01) < .4);
        b.setCurve(a, {fx, 15, {{0, 0}, {3 * kRate, 6}}});
        y = b.stem(a, nullptr, nullptr);
        CHECK(std::fabs(rms(y, 3.2, 3.8, 0) + 37.01) < .1);
        CHECK(b.knob(a, 0, Strip::Volume) == 0);         // writing a file leaves the desk as it is
        std::vector<float> o(960);
        b.seek(kRate * 5 / 2); b.play();
        for (int i = 0; i < 10; ++i) b.render(o.data(), 480);
        CHECK(b.knob(a, 0, Strip::Volume) == -20 && std::fabs(b.knob(a, fx, 15) - 5.2f) < .1f);
        // Written with the hand: during it, the hand is heard; then the curve goes back to what it was.
        b.hold(a, 0, Strip::Volume, true);
        for (int i = 0; i < 50; ++i) { b.setKnob(a, 0, Strip::Volume, -20 + static_cast<float>(i) / 5); b.render(o.data(), 480); b.follow(); }
        CHECK(b.knob(a, 0, Strip::Volume) > -11);
        b.release();
        const Curve* c = b.tracks()[0].curve(0, Strip::Volume);
        CHECK(c && c->points.size() < 12 && std::fabs(c->value(kRate * 26 / 10 + 12000) + 15) < .8 && c->value(kRate * 35 / 10) == -20 && c->value(kRate / 2) == 0);
        for (int i = 0; i < 20; ++i) b.render(o.data(), 480);
        CHECK(b.knob(a, 0, Strip::Volume) == -20);
        CHECK(b.undo() && b.tracks()[0].curve(0, Strip::Volume)->points.size() == 2);
        // Held without writing: nothing is kept. An effect taken away takes its curves; undone, it is all back.
        b.hold(a, fx, 15, false); b.setKnob(a, fx, 15, -3); b.follow(); b.release();
        CHECK(b.tracks()[0].curve(fx, 15)->points.size() == 2);
        b.remember();
        b.removeFx(a, fx);
        CHECK(b.tracks()[0].curves.size() == 1 && b.undo() && b.tracks()[0].curves.size() == 2 && b.tracks()[0].fx.size() == 1);
        b.setCurve(a, {0, Strip::Volume, {}});
        CHECK(b.tracks()[0].curves.size() == 1);
        // A group taken away: its tracks go to the master.
        const int h = b.addTrack("h", Source::Group);
        b.setGroup(a, h);
        b.removeTrack(h);
        CHECK(b.tracks()[0].into == 0);
        b.stop();
    }
    {   // Takes: the best of each, joined without a click, and nothing lost.
        Arrange b;
        b.master().knob[Master::Glue].store(0);
        std::string why;
        const auto sound = [](double hz, float level, const char* name) {
            std::vector<float> x;
            for (int i = 0; i < 4 * kRate; ++i) x.push_back(level * static_cast<float>(std::sin(2 * 3.14159265358979 * hz * i / kRate)));
            return Wave::make(x, 1, name);
        };
        const int t = b.addTrack("Guitar", Source::Guitar);
        const auto w1 = sound(110, .1f, "one"), w2 = sound(110, .05f, "two");
        Take k;
        k.source = Source::Guitar;
        k.track = t;
        k.at = kRate;
        k.file = "one";
        const int k1 = b.addTake(k, w1);
        k.at = kRate - 4800;                      // began a tenth of a second earlier
        k.file = "two";
        const int k2 = b.addTake(k, w2);
        CHECK(b.take(k1)->number == 1 && b.take(k2)->number == 2 && b.take(k2)->frames == 4 * kRate && b.take(k2)->peaks);
        CHECK(b.useTake(t, k1, 0, INT64_MAX, why) && b.tracks()[0].clips.size() == 1 && b.tracks()[0].clips[0].start == kRate);
        b.remember();
        CHECK(b.useTake(t, k2, kRate * 2, kRate * 3, why));
        const auto& cs = b.tracks()[0].clips;
        CHECK(cs.size() == 3 && cs[1].start == kRate * 2 && cs[1].from == kRate + 4800 && cs[1].wave == w2 && cs[2].from == kRate * 2 && b.takeOf(cs[1])->id == k2 && b.takeOf(cs[2])->id == k1);
        double l = 0;
        const auto mix = b.mixdown(0, l, nullptr, nullptr);
        CHECK(std::fabs(rms(mix, 1.2, 1.9, 0) + 23.01) < .1 && std::fabs(rms(mix, 2.1, 2.9, 0) + 29.03) < .1 && std::fabs(rms(mix, 3.1, 3.9, 0) + 23.01) < .1);
        // The slope is never steeper than the sound's own, by much: no click; and no hole at the joins.
        double step = 0, low = 1;
        for (size_t i = kRate * 3 / 2; i < static_cast<size_t>(kRate) * 7 / 2; ++i) step = std::max<double>(step, std::fabs(mix[2 * i] - mix[2 * i - 2]));
        for (size_t i = static_cast<size_t>(kRate) * 2 - 480; i < static_cast<size_t>(kRate) * 2 + 480; i += 48) { double p = 0; for (size_t j = i; j < i + 480; ++j) p = std::max<double>(p, std::fabs(mix[2 * j])); low = std::min(low, p); }
        std::printf("from take to take: steepest %.5f (its own %.5f), lowest %.3f\n", step, .1 * 2 * 3.14159265 * 110 / kRate, low);
        CHECK(step < .1 * 2 * 3.14159265 * 110 / kRate * 1.15 && low > .045);
        // Back to the first one: a single clip again. Undo.
        CHECK(b.useTake(t, k1, kRate * 2, kRate * 3, why) && cs.size() == 1 && cs[0].length == 4 * kRate);
        CHECK(!b.useTake(t, k2, kRate * 20, kRate * 21, why) && cs.size() == 1);
        CHECK(b.undo() && b.tracks()[0].clips.size() == 1 && b.takes().size() == 2);
        // A clip only cut in two is heard as if it had not been.
        const auto whole = b.mixdown(0, l, nullptr, nullptr);
        b.remember();
        b.splitClip(t, b.tracks()[0].clips[0].id, kRate * 5 / 2);
        const auto cut = b.mixdown(0, l, nullptr, nullptr);
        double apart = 0;
        for (size_t i = 0; i < std::min(whole.size(), cut.size()); ++i) apart = std::max<double>(apart, std::fabs(whole[i] - cut[i]));
        CHECK(apart < 1e-6);
        b.undo();
        // While it is recorded again, what was there is not heard, and nothing goes round.
        std::vector<float> o(960);
        const auto heard = [&](int64_t at) { b.stop(); for (int i = 0; i < 4; ++i) b.render(o.data(), 480); b.seek(at); b.play(); float p = 0; for (int i = 0; i < 12; ++i) { b.render(o.data(), 480); if (i > 8) for (float v : o) p = std::max(p, std::fabs(v)); } return p; };
        b.setCycle(true, kRate, kRate * 2);
        b.beginRecording(t, kRate * 2, kRate * 3);
        CHECK(heard(kRate * 3 / 2) > .05f && heard(kRate * 5 / 2) < .001f && heard(kRate * 7 / 2) > .05f);
        b.stop(); for (int i = 0; i < 4; ++i) b.render(o.data(), 480);
        b.seek(kRate * 19 / 10); b.play();
        for (int i = 0; i < 20; ++i) b.render(o.data(), 480);
        CHECK(b.position() > kRate * 2);
        b.endRecording();
        CHECK(heard(kRate * 5 / 2) > .05f);
        b.stop();
        // Moved with its clip: another take follows it there.
        CHECK(b.useTake(t, k2, kRate * 7, kRate * 8, why, kRate * 5) && b.tracks()[0].clips.back().from == kRate + 4800);
        b.removeTake(k2);
        CHECK(b.takes().size() == 1 && b.tracks()[0].clips.size() == 2);
        b.setPart(3, 9);
        CHECK(b.hasPart());
        b.clear();
        CHECK(b.takes().empty() && !b.hasPart());
    }
    {   // Time to get ready: from a bar before the start of everything, with the metronome, off all the same.
        Arrange b;
        const int t = b.addTrack("a", Source::File);
        std::vector<float> one(static_cast<size_t>(2 * kRate), .25f);
        b.addClip(t, Wave::make(one, 2, "one"), 0);
        b.setClick(false, 120, 4);                        // a beat: 24000 frames
        b.seekBefore(0, 96000, 0);
        CHECK(b.position() == -96000);
        b.play();
        std::vector<float> all, o(960);
        while (b.position() < 48000) { b.render(o.data(), 480); all.insert(all.end(), o.begin(), o.end()); }
        const auto peak = [&](int64_t from, int64_t to) { float p = 0; for (int64_t i = from + 96000; i < to + 96000; ++i) p = std::max(p, std::fabs(all[static_cast<size_t>(2 * i)])); return p; };
        for (int beat = 1; beat < 4; ++beat) CHECK(peak(-96000 + beat * 24000, -96000 + beat * 24000 + 400) > .08f && peak(-96000 + beat * 24000 + 5000, -96000 + beat * 24000 + 23000) < 1e-3f);
        CHECK(peak(1000, 40000) > .05f && std::fabs(all[static_cast<size_t>(2 * (96000 + 30000))] - all[static_cast<size_t>(2 * (96000 + 24100))]) < .02f);    // the music, no click on its beats
        b.stop();
        for (int i = 0; i < 4; ++i) b.render(o.data(), 480);
        b.seek(0);
        CHECK(b.position() == 0);
        b.play();
        for (int i = 0; i < 3; ++i) b.render(o.data(), 480);
        CHECK(b.position() > 0 && b.position() <= 1440);
    }
    {   // The automation goes with its clip.
        Arrange b;
        const int t = b.addTrack("a", Source::File);
        const auto at = [&](double s) { return b.tracks()[0].curve(0, Strip::Volume)->value(static_cast<int64_t>(s * kRate)); };
        const auto near2 = [](float x, float y) { return std::fabs(x - y) < .02f; };
        b.setCurve(t, {0, Strip::Volume, {{0, -3}, {10 * kRate, 0}, {11 * kRate, -12}, {12 * kRate, 0}, {20 * kRate, 0}}});
        b.setCurve(t, {0, Strip::Pan, {{0, -.5f}, {30 * kRate, .5f}}});
        const auto before = b.tracks()[0].curves;
        const auto same = [&] { for (size_t i = 0; i < before.size(); ++i) for (int64_t f = 0; f < 32 * kRate; f += 4800) if (std::fabs(before[i].value(f) - b.tracks()[0].curve(before[i].fx, before[i].param)->value(f)) > 1e-3f) return false; return true; };
        b.moveCurves(t, before, 9 * kRate + kRate / 2, 13 * kRate, 4 * kRate);
        CHECK(near2(at(15), -12) && near2(at(14.5), -6) && at(11) > -.5f && near2(at(20), 0) && near2(at(2), before[0].value(2 * kRate)));
        CHECK(std::fabs(b.tracks()[0].curve(0, Strip::Pan)->value(11 * kRate) - before[1].value(11 * kRate)) < 1e-4f);     // nothing drawn there: not moved
        // Dragged on, and back: as if nothing had been done.
        for (int k = -9; k <= 9; ++k) b.moveCurves(t, before, 9 * kRate + kRate / 2, 13 * kRate, k * kRate);
        b.moveCurves(t, before, 9 * kRate + kRate / 2, 13 * kRate, 0);
        CHECK(same() && b.tracks()[0].curve(0, Strip::Volume)->points.size() == 5);
        // To the very start; and a copy leaves the first where it is.
        b.moveCurves(t, before, 10 * kRate, 13 * kRate, -10 * kRate);
        CHECK(near2(at(1), -12) && at(11) > -.5f);
        b.moveCurves(t, before, 10 * kRate, 12 * kRate + 1, 2 * kRate + 1, true);
        CHECK(near2(at(11), -12) && near2(at(13), -12) && near2(at(16), 0));
        // All of it over the clip: it goes whole.
        b.setCurve(t, {0, Strip::Volume, {{2 * kRate, -60}, {3 * kRate, 0}}});
        b.moveCurves(t, b.tracks()[0].curves, 2 * kRate, 6 * kRate, 5 * kRate);
        CHECK(near2(at(7), -60) && near2(at(7.5), -30) && near2(at(8), 0));
        // Edited by hand after that: always in order, one value at a time.
        for (const Curve& c : b.tracks()[0].curves) for (size_t i = 1; i < c.points.size(); ++i) CHECK(c.points[i].at > c.points[i - 1].at);
    }
    {   // A file at 44.1 kHz comes in at the right pitch and level; written and read again the same.
        const auto p = std::filesystem::temp_directory_path() / u8"sectorrig-é.wav";
        const auto u = p.u8string();
        const std::string path(u.begin(), u.end());
        SF_INFO i{};
        i.samplerate = 44100; i.channels = 1; i.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
#ifdef _WIN32
        SNDFILE* f = sf_open((std::filesystem::temp_directory_path() / "sectorrig-w.wav").string().c_str(), SFM_WRITE, &i);
#else
        SNDFILE* f = sf_open(p.c_str(), SFM_WRITE, &i);
#endif
        std::vector<float> x(44100);
        for (size_t k = 0; k < x.size(); ++k) x[k] = .5f * static_cast<float>(std::sin(2 * 3.14159265358979 * 1000 * static_cast<double>(k) / 44100));
        sf_writef_float(f, x.data(), 44100);
        sf_close(f);
#ifdef _WIN32
        std::filesystem::rename(std::filesystem::temp_directory_path() / "sectorrig-w.wav", p);
#endif
        std::string error;
        const auto w = Wave::load(path, error);
        CHECK(w && std::llabs(w->frames - 48000) <= 1);
        double worst = 0;
        if (w) for (int k = 2000; k < 46000; ++k) worst = std::max(worst, std::fabs(w->at(k, 0) - .5 * std::sin(2 * 3.14159265358979 * 1000 * k / 48000.0)));
        std::printf("44.1 to 48 kHz: error %.1f dB\n", 20 * std::log10(worst / .5 + 1e-12));
        CHECK(worst < 5e-4);
        CHECK(saveStereo(path.substr(0, path.size() - 3) + "flac", out, error));
        const auto r = Wave::load(path.substr(0, path.size() - 3) + "flac", error);
        CHECK(r && r->channels == 2 && r->frames == static_cast<int64_t>(out.size() / 2) && std::fabs(r->at(60000, 1) - out[120001]) < 1e-5);
        CHECK(!Wave::load("/nowhere.wav", error) && !error.empty());
        std::filesystem::remove(p);
        std::filesystem::remove(std::filesystem::path(p).replace_extension(".flac"));
    }
    {   // The transport: plays from where it is put, goes round, and stands changes while it plays.
        std::vector<float> o(960);
        a.seek(kRate);
        a.play();
        for (int i = 0; i < 20; ++i) a.render(o.data(), 480);
        CHECK(std::llabs(a.position() - (kRate + 9600)) <= 128);
        CHECK(std::fabs(o[100]) + std::fabs(o[200]) + std::fabs(o[300]) > .01);
        a.setCycle(true, kRate, kRate * 5 / 4);
        for (int i = 0; i < 200; ++i) a.render(o.data(), 480);
        CHECK(a.position() >= kRate && a.position() <= kRate * 5 / 4 + 512);
        a.setCycle(false, 0, 0);
        std::atomic<bool> done{false};
        bool ok = true;
        std::thread audio([&] { std::vector<float> b(512); while (!done) { a.render(b.data(), 256); for (float v : b) ok = ok && std::isfinite(v) && std::fabs(v) < 1.3f; } });
        for (int i = 0; i < 300; ++i) {
            const int t = a.addTrack("x", Source::File);
            a.addClip(t, tone(300, .2, .2f), i * 1000);
            a.seek(i * 700);
            a.setClick(i % 2, 120, 4);
            if (i % 3) a.removeTrack(t);
            if (i % 50 == 0) a.stop(); else a.play();
        }
        done = true;
        audio.join();
        CHECK(ok);
        a.stop();
        for (int i = 0; i < 20; ++i) a.render(o.data(), 480);
        const auto p = a.position();
        a.render(o.data(), 480);
        CHECK(a.position() == p && !a.playing());
        a.clear();
        CHECK(a.tracks().empty() && a.length() == 0);
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
