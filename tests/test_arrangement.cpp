// SPDX-License-Identifier: GPL-3.0-or-later
// The rigs of the instruments and the arrangement through the engine: kept in projects, found the same by another
// engine; a project of beta 0.1 (one rig) goes to the guitar; what the keyboard played goes to a track of its own.
// No sound card needed.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <cmath>
#include <cstdio>

#include "audio/Engine.h"
#include "rig/Tuner.h"

using namespace rt::audio;
using rt::rig::Instrument;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main(int argc, char** argv) {
    QTemporaryDir home;
    qputenv("HOME", home.path().toUtf8());
    if (argc > 1) qputenv("SECTORRIG_SOUNDS", QFileInfo(QFile::decodeName(argv[1])).absolutePath().toUtf8());
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("SectorRig-test"));
    QStandardPaths::setTestModeEnabled(true);
    std::vector<float> x;
    for (int i = 0; i < 96000; ++i) { x.push_back(.2f * static_cast<float>(std::sin(i * .05))); x.push_back(0); }
    const QString file = home.filePath(QString::fromUtf8("prise é.flac"));
    std::string error;
    CHECK(rt::arrange::saveStereo(file.toStdString(), x, error));
    QJsonObject saved;
    QString why;
    {
        Engine e;
        for (const auto& [who, block] : {std::pair{Instrument::Guitar, "amp.uk-68"}, {Instrument::Bass, "amp.bass-tube"}, {Instrument::Voice, "voice.tube"}}) {
            const int id = e.rig(who).add(block, 10, 20);
            e.rig(who).connect(rt::rig::Rig::kInput, id);
            e.rig(who).connect(id, rt::rig::Rig::kOutput);
            e.rig(who).nodes().at(id).block->setValue(0, 7);
        }
        CHECK(e.addFile(file, rt::arrange::Source::Bass, QStringLiteral("Basse"), 24000, why));
        CHECK(!e.addFile(home.filePath(QStringLiteral("none.wav")), rt::arrange::Source::Bass, QStringLiteral("x"), 0, why) && !why.isEmpty());
        auto& a = e.arrange();
        CHECK(a.tracks().size() == 1);
        rt::arrange::Clip c = a.tracks()[0].clips[0];
        c.from = 4800; c.length = 48000; c.fadeIn = 1000; c.fadeOut = 2000; c.gainDb = -3;
        a.setClip(a.tracks()[0].id, c);
        a.tracks()[0].strip->knob[rt::arrange::Strip::Pan].store(-40);
        a.tracks()[0].strip->mute.store(true);
        a.master().knob[rt::arrange::Master::Glue].store(6);
        a.setClick(false, 132, 3);
        {   // A loop of two layers, one louder than a file can hold.
            std::vector<rt::arrange::AudioLoop::Layer> ls;
            for (int k = 0; k < 2; ++k) {
                rt::arrange::AudioLoop::Layer l;
                l.source = k ? rt::arrange::Source::Bass : rt::arrange::Source::Guitar;
                l.name = k ? "Basse" : "Guitare";
                l.sound = std::make_shared<rt::arrange::AudioLoop::Sound>(30000);
                for (int i = 0; i < 60000; ++i) l.sound->data[i] = (k ? 1.6f : .3f) * static_cast<float>(std::sin(i / 2 * .03));
                l.sound->volume = k ? .25f : 1.0f;
                l.sound->mute = k == 0;
                ls.push_back(l);
            }
            e.audioLoop().restore(30000, ls);
        }
        saved = QJsonDocument::fromJson(QJsonDocument(e.projectData()).toJson()).object();
    }
    {
        Engine e;
        e.loadProject(saved, why);
        const auto has = [&](Instrument who, const char* block) {
            for (const auto& [id, n] : e.rig(who).nodes()) if (n.block && std::string(n.block->spec().id) == block) return n.block->value(0) == 7;
            return false;
        };
        CHECK(has(Instrument::Guitar, "amp.uk-68") && has(Instrument::Bass, "amp.bass-tube") && has(Instrument::Voice, "voice.tube"));
        const auto& a = e.arrange();
        CHECK(a.tracks().size() == 1 && a.tracks()[0].name == "Basse" && a.tracks()[0].source == rt::arrange::Source::Bass);
        if (a.tracks().size() == 1 && a.tracks()[0].clips.size() == 1) {
            const auto& c = a.tracks()[0].clips[0];
            CHECK(c.start == 24000 && c.from == 4800 && c.length == 48000 && c.fadeIn == 1000 && c.fadeOut == 2000 && c.gainDb == -3);
            CHECK(a.tracks()[0].strip->knob[rt::arrange::Strip::Pan].load() == -40 && a.tracks()[0].strip->mute.load());
        } else CHECK(!"clip");
        CHECK(a.master().knob[rt::arrange::Master::Glue].load() == 6 && a.bpm() == 132 && a.beats() == 3);
        {
            const auto& ls = e.audioLoop().layers();
            CHECK(ls.size() == 2 && e.audioLoop().length() == 30000);
            if (ls.size() == 2) {
                CHECK(ls[0].name == "Guitare" && ls[0].sound->mute && ls[1].source == rt::arrange::Source::Bass && ls[1].sound->volume == .25f);
                double w = 0;
                for (int i = 0; i < 60000; ++i) w = std::max<double>(w, std::fabs(ls[1].sound->data[i] - 1.6f * static_cast<float>(std::sin(i / 2 * .03))));
                CHECK(w < 1e-5);
            }
            CHECK(e.audioLoopToArrangement(3, why));     // the layer that is heard only, three times, at the same level
            CHECK(e.arrange().tracks().size() == 2 && e.arrange().tracks()[1].clips[0].length == 90000);
            const double db = e.arrange().tracks()[1].strip->knob[0].load() + 20 * std::log10(e.arrange().tracks()[1].clips[0].wave->peaks[9]);
            CHECK(std::fabs(db - 20 * std::log10(.25 * 1.6)) < .05);
            CHECK(e.arrange().undo() && e.arrange().tracks().size() == 1);
        }
        // Beta 0.1: one rig, no arrangement.
        QJsonObject old = saved;
        old.insert(QStringLiteral("rig"), saved.value(QStringLiteral("rigs")).toObject().value(QStringLiteral("bass")));
        old.remove(QStringLiteral("rigs"));
        old.remove(QStringLiteral("arrangement"));
        e.loadProject(old, why);
        CHECK(has(Instrument::Guitar, "amp.bass-tube") && e.arrange().tracks().empty());
        {   // A clip sung 40 cents flat, corrected: right, at the same place, and undone.
            std::vector<float> v;
            const double f = 220 * std::pow(2, -.4 / 12);
            for (int i = 0; i < 96000; ++i) {
                double y = 0;
                for (int h = 1; h < 9; ++h) y += std::sin(6.283185307 * f * h * i / 48000) / h;
                v.push_back(i < 24000 ? 0.0f : .1f * static_cast<float>(y));
            }
            auto& arr = e.arrange();
            const auto wave = rt::arrange::Wave::make(v, 1, home.filePath(QStringLiteral("chant.flac")).toStdString());
            const int t = arr.addTrack("Chant", rt::arrange::Source::Voice), k = arr.addClip(t, wave, 1000);
            rt::rig::PitchCorrector::Settings s;
            s.scale = 0;
            s.speed = 10;
            CHECK(e.correctPitch(t, k, s, QStringLiteral("corrigée"), why));
            const auto& c = arr.tracks()[0].clips[0];
            CHECK(c.wave != wave && c.start == 1000 && c.wave->frames == 96000 && c.wave->path.find("chant tuned") != std::string::npos);
            const auto start = [](const rt::arrange::Wave& w) { int64_t i = 0; while (i < w.frames && std::fabs(w.at(i, 0)) < .02f) ++i; return i; };
            CHECK(std::llabs(start(*c.wave) - start(*wave)) < 60);
            std::vector<float> m;
            for (int i = 0; i < 8192; ++i) m.push_back(c.wave->at(60000 + i, 0));
            const double hz = rt::rig::pitch(m, 48000);
            std::printf("corrected clip: %.2f Hz (220)\n", hz);
            CHECK(std::fabs(hz - 220) < .5);
            QFile::remove(QString::fromStdString(c.wave->path));
            CHECK(arr.undo() && arr.tracks()[0].clips[0].wave == wave && !e.correctPitch(t, 999, s, QString(), why));
            arr.clear();
        }
        {   // Takes: kept, heard in place of one another, found again in the project, those of earlier days too.
            QDir().mkpath(Engine::recordingsFolder());
            const auto file = [&](const char* name, float level) {
                const QString f = QDir(Engine::recordingsFolder()).filePath(QString::fromUtf8(name));
                std::vector<float> v;
                for (int i = 0; i < 96000; ++i) { v.push_back(level); v.push_back(level); }
                CHECK(rt::arrange::saveStereo(f.toStdString(), v, error));
                return f;
            };
            using rt::arrange::Source;
            using rt::arrange::Take;
            e.newProject();
            auto& arr = e.arrange();
            const int one = e.keepRecording(file("2026-01-01 10-00-00 guitar.flac", .1f), Source::Guitar, QStringLiteral("Guitare"), -480, 0, 0, INT64_MAX, why);
            CHECK(one && arr.tracks().size() == 1 && arr.tracks()[0].clips[0].start == 0 && arr.tracks()[0].clips[0].from == 480);
            const int track = arr.tracks()[0].id;
            // A passage again, begun a second before it.
            const int two = e.keepRecording(file("2026-01-01 10-05-00 guitar.flac", .2f), Source::Guitar, QStringLiteral("Guitare"), 0, track, 48000, 72000, why);
            CHECK(two && arr.tracks().size() == 1 && arr.tracks()[0].clips.size() == 3 && arr.tracks()[0].clips[1].start == 48000 && arr.tracks()[0].clips[1].length == 24000);
            const int three = e.keepRecording(file("2026-01-01 10-06-00 guitar.flac", .3f), Source::Guitar, QStringLiteral("Guitare"), 0, 0, 0, INT64_MAX, why);
            CHECK(three && arr.tracks().size() == 2 && arr.tracks()[1].name == "Guitare 2" && arr.take(three)->number == 3);
            CHECK(arr.undo() && arr.tracks().size() == 1 && arr.takes().size() == 3);       // the take is still there
            CHECK(e.putTake(three, 0, Take::kNowhere, QStringLiteral("Guitare"), why) && arr.tracks().size() == 2 && arr.take(three)->track == arr.tracks()[1].id);
            CHECK(e.putTake(one, 0, 480000, QStringLiteral("Guitare"), why) && arr.tracks()[0].clips.back().start == 480000 && arr.take(one)->at == -480);
            CHECK(e.putTake(one, 0, Take::kNowhere, QStringLiteral("Guitare"), why) && arr.takeOf(arr.tracks()[0].clips[0])->id == one);
            Take star = *arr.take(two);
            star.star = true;
            star.name = "la bonne";
            arr.changeTake(star);
            arr.setPart(48000, 72000);
            file("2026-01-01 09-00-00 bass.flac", .1f);
            file("2026-01-01 09-00-00 bass dry.flac", .1f);
            file("Mix.flac", .1f);
            auto others = e.otherRecordings();
            std::erase_if(others, [](const Take& t) { return t.name.starts_with("20") && !t.name.starts_with("2026-01-01"); });   // the loop of before
            CHECK(others.size() == 1 && others[0].source == Source::Bass && others[0].frames == 96000);
            const auto data = QJsonDocument::fromJson(QJsonDocument(e.projectData()).toJson()).object();
            if (!others.empty()) { const int id = e.addOtherRecording(others[0]); CHECK(id && e.addOtherRecording(others[0]) == id && e.listen(id, why) && e.listening()); e.stopListening(); for (const Take& t : e.otherRecordings()) CHECK(t.file != others[0].file); }
            Engine f;
            CHECK(f.loadProject(data, why));
            const auto& ts = f.arrange().takes();
            CHECK(ts.size() == 3 && ts[1].star && ts[1].name == "la bonne" && ts[1].at == 0 && ts[1].number == 2 && ts[0].at == -480 && ts[0].frames == 96000);
            CHECK(ts.size() == 3 && ts[0].track == f.arrange().tracks()[0].id && ts[2].track == f.arrange().tracks()[1].id && f.arrange().partFrom() == 48000 && f.arrange().partTo() == 72000);
            std::string er;
            CHECK(ts.size() == 3 && f.arrange().useTake(ts[1].track, ts[1].id, 0, 24000, er) && f.arrange().takeOf(f.arrange().tracks()[0].clips[0])->id == ts[1].id);
            // Beta 0.4: no list of takes: made from the tracks.
            QJsonObject before = data, tracks = data.value(QStringLiteral("arrangement")).toObject();
            tracks.remove(QStringLiteral("takes"));
            before.insert(QStringLiteral("arrangement"), tracks);
            CHECK(f.loadProject(before, why) && f.arrange().takes().size() == 2 && f.arrange().takes()[0].at == -480);
            {   // The mix: effects, groups, automation, found again as they were.
                auto& m = f.arrange();
                const int t = m.tracks()[0].id, g = m.addTrack("Guitares", Source::Group);
                CHECK(m.setGroup(t, g) && m.addFx(t, "delay"));
                const int eq = m.addFx(t, "studio.eq"), verb = m.addFx(g, "reverb");
                m.setKnob(t, eq, 7, -4.5f);
                m.tracks()[0].fx[0].block->bypass.store(true);
                m.setCurve(t, {0, rt::arrange::Strip::Pan, {{0, -50}, {48000, 50}}});
                m.setCurve(t, {eq, 4, {{4800, 3}}});
                m.setCurve(g, {verb, 3, {{0, 10}, {96000, 60}}});
                QJsonObject mixed = QJsonDocument::fromJson(QJsonDocument(f.projectData()).toJson()).object();
                Engine h;
                CHECK(h.loadProject(mixed, why));
                const auto& n = h.arrange().tracks();
                const auto& last = n.back();
                CHECK(last.source == Source::Group && last.name == "Guitares" && last.fx.size() == 1 && last.curves.size() == 1 && last.curves[0].fx == last.fx[0].id && last.curves[0].param == 3);
                CHECK(n[0].into == last.id && n[0].fx.size() == 2 && n[0].fx[0].block->bypass.load() && n[0].fx[1].block->value(7) == -4.5f);
                CHECK(n[0].curves.size() == 2 && n[0].curve(0, rt::arrange::Strip::Pan)->value(24000) == 0 && n[0].curve(n[0].fx[1].id, 4)->points[0].at == 4800);
            }
            f.newProject();
            CHECK(f.arrange().takes().empty());
            for (const QFileInfo& i : QDir(Engine::recordingsFolder()).entryInfoList({QStringLiteral("2026-01-01*"), QStringLiteral("Mix.flac")})) QFile::remove(i.filePath());
            e.newProject();
        }
        // What the keyboard played.
        e.start();
        if (e.bankPaths().isEmpty()) std::printf("no sound bank: keyboard not checked\n");
        else {
            Performance p;
            p.length = 48000;
            PerfEvent on;
            on.status = 0x90; on.d1 = 60; on.d2 = 100;
            p.events.push_back(on);
            e.takeToArrangement(p, 0, QStringLiteral("Clavier"));
            CHECK(e.rendering());
            QElapsedTimer t;
            t.start();
            while (e.rendering() && t.elapsed() < 60000) { QCoreApplication::processEvents(); QThread::msleep(5); }
            CHECK(e.arrange().tracks().size() == 1);
            if (!e.arrange().tracks().empty()) {
                const auto& k = e.arrange().tracks()[0];
                CHECK(k.source == rt::arrange::Source::Keys && k.clips.size() == 1 && k.clips[0].length >= 48000);
                float peak = 0;
                for (float v : k.clips[0].wave->peaks) peak = std::max(peak, v);
                std::printf("keyboard: %.2f s, peak %.3f\n", static_cast<double>(k.clips[0].length) / 48000, static_cast<double>(peak));
                CHECK(peak > .001f);
                CHECK(e.arrange().takes().size() == 1 && e.arrange().takeOf(k.clips[0]));
                QFile::remove(QString::fromStdString(k.clips[0].wave->path));
            }
        }
        e.newProject();
        CHECK(e.arrange().tracks().empty());
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
