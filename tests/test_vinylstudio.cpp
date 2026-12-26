// SPDX-License-Identifier: GPL-3.0-or-later
// A side recorded from the input, cut, cleaned, kept in its file and opened again. No sound card, no window.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

#include "arrange/Arrange.h"
#include "audio/VinylStudio.h"

using rt::audio::VinylStudio;
namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
constexpr int kRate = 48000;
bool until(const std::function<bool()>& ok, int ms = 60000) {
    QElapsedTimer t;
    t.start();
    while (!ok() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return ok();
}
}

int main(int argc, char** argv) {
    QTemporaryDir home;
    qputenv("HOME", home.path().toUtf8());                 // Music, settings and copies: nothing of the person's is touched
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toUtf8());
    qputenv("XDG_CACHE_HOME", (home.path() + QStringLiteral("/cache")).toUtf8());
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SectorRigTest"));
    QCoreApplication::setApplicationName(QStringLiteral("vinyl"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());

    // Two songs, a click now and then, on the noise of a groove.
    std::mt19937 dice(4);
    const auto flat = [&] { return static_cast<float>(dice() >> 8) / 16777216.0f - .5f; };
    std::vector<float> side;
    for (int i = 0; i < 40 * kRate; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const bool song = (t > 4 && t < 16) || (t > 19 && t < 34);
        float l = .003f * flat(), r = .003f * flat();
        if (song) { const double e = .3 + .7 * std::exp(-4 * std::fmod(t, .5)); l += static_cast<float>(.25 * e * std::sin(6.2831853 * 220 * t)); r += static_cast<float>(.2 * e * std::sin(6.2831853 * 331 * t)); }
        if (i % 30011 < 6 && t > 3) { l += .4f; r -= .3f; }
        side.push_back(l);
        side.push_back(r);
    }
    QString file, recording;
    {
        VinylStudio v;
        CHECK(v.sides().empty() && v.ready());
        QString error;
        CHECK(v.record(kRate, false, error));
        std::vector<float> out(2 * 480);
        CHECK(!v.hear(side.data(), 480, out.data()));      // not heard unless it is asked for
        v.setThrough(true);
        size_t at = 2 * 480;
        for (int k = 0; at < side.size(); at += 2 * 480) {
            CHECK(v.hear(side.data() + at, 480, out.data()));
            if (++k % 100 == 0) { const double want = static_cast<double>(at) / 2 / kRate + .01; until([&] { return v.recorded() >= want - .02; }, 5000); }     // as fast as it is written
        }
        until([&] { return v.recorded() > 39.98; }, 5000);
        float l = 0, r = 0;
        v.takeInputPeaks(l, r);
        CHECK(l > .4f && r > .3f);
        std::vector<float> live;
        v.livePeaks(live);
        CHECK(live.size() == 800);
        v.stopRecording();
        CHECK(!v.recording() && v.sides().size() == 1);
        CHECK(until([&] { return v.ready(); }));
        const auto& s = v.sides().front();
        file = v.file();
        recording = s.file;
        CHECK(s.wave && s.wave->frames == 40 * kRate && std::fabs(s.wave->at(5 * kRate + 77, 0) - side[2 * (5 * kRate + 77)]) < 1e-6f);      // as it came
        CHECK(s.tracks.size() == 2 && s.clean && s.clean != s.wave && s.clean->frames == s.wave->frames);
        std::printf("%d songs, %lld clicks, %.1f dB\n", static_cast<int>(s.tracks.size()), static_cast<long long>(s.repaired), v.gainDb());
        CHECK(s.repaired > 55 && s.repaired < 75 && v.gainDb() > 9 && v.gainDb() < 14);
        // What is heard: the song, louder, through the player.
        v.seek(6 * kRate);
        v.play();
        std::vector<float> sum(2 * 480), aside(2 * 480);
        float top = 0;
        for (int k = 0; k < 100; ++k) { std::fill(sum.begin(), sum.end(), 0.0f); v.render(sum.data(), 480, aside.data()); for (float x : sum) top = std::max(top, std::fabs(x)); }
        CHECK(v.heard() && top > .7f && top < .95f && v.position() > 6 * kRate);
        v.setHearClean(false);
        v.stop();
        // Changes, and back.
        const int id = s.id;
        CHECK(v.cut(id, 10 * kRate) && v.sides().front().tracks.size() == 3 && !v.cut(id, 10 * kRate + 100));
        v.join(id, 0);
        CHECK(v.sides().front().tracks.size() == 2);
        v.removeTrack(id, 0);
        CHECK(v.songs() == 1);
        v.undo();
        CHECK(v.songs() == 2);
        CHECK(v.setTitles({"One", "Two", "Three"}) == 2);
        v.disc.title = "Disc";
        // The cleaning changed while it works, then nothing to clean at all.
        v.setCleaning({3, true});
        v.setCleaning({2, false});
        CHECK(until([&] { return v.ready(); }) && v.sides().front().cleaned == (rt::arrange::Cleaning{2, false}));
        v.findAgain(id, 1);
        CHECK(until([&] { return v.ready(); }) && v.songs() == 1 && v.sides().front().tracks[0].title == "One");
        v.setCleaning({0, false});
        CHECK(v.ready());
        // The input closed in the middle: what came is kept.
        CHECK(v.record(kRate, false, error));
        for (size_t f = 0; f < 2 * 480 * 300; f += 2 * 480) v.hear(side.data() + f, 480, out.data());
        int why = -1;
        QObject::connect(&v, &VinylStudio::recordingStopped, &v, [&](VinylStudio::Why w) { why = static_cast<int>(w); });
        v.interrupt(VinylStudio::Why::Input);
        CHECK(why == static_cast<int>(VinylStudio::Why::Input) && v.sides().size() == 2 && until([&] { return v.ready(); }) && v.sides()[1].wave->frames == 480 * 300);
        // One second at least, or nothing happened.
        CHECK(v.record(kRate, false, error));
        v.stopRecording();
        CHECK(v.sides().size() == 2);
        v.moveSide(v.sides()[1].id, -1);
        CHECK(v.sides()[1].tracks.size() == 1);
        v.removeSide(v.sides()[0].id);
        CHECK(v.sides().size() == 1 && QFileInfo(recording).exists());
    }
    CHECK(QFileInfo(recording).exists() && QFileInfo(file).exists() && QDir(QFileInfo(file).absolutePath()).entryList(QDir::Files).size() == 3);
    {
        VinylStudio v;
        v.open();                                          // the one of last time
        CHECK(v.sides().size() == 1 && v.disc.title == "Disc" && v.songs() == 1 && v.cleaning().clicks == 0 && !v.cleaning().rumble);
        CHECK(until([&] { return v.ready(); }) && v.sides().front().wave && v.sides().front().tracks[0].title == "One");
        // Closed while it works, and a recording that failed to be cleaned is never taken for a copy.
        v.setCleaning({2, true});
        v.startNew();
        CHECK(v.sides().empty() && v.file().isEmpty() && QFileInfo(recording).exists());
        CHECK(!v.openFile(recording) && !v.addFile(file));
        CHECK(v.addFile(recording) && until([&] { return v.ready(); }) && v.songs() == 2);
        v.findAgain(v.current(), 0);
    }
    QDir(QFileInfo(file).absolutePath()).removeRecursively();      // Windows and macOS have their own idea of where Music is
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures != 0;
}
