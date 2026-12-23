// SPDX-License-Identifier: GPL-3.0-or-later
// The rigs of the instruments and the arrangement through the engine: kept in projects, found the same by another
// engine; a project of beta 0.1 (one rig) goes to the guitar; what the keyboard played goes to a track of its own.
// No sound card needed.
#include <QCoreApplication>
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
            CHECK(e.correctPitch(t, k, s, why));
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
            CHECK(arr.undo() && arr.tracks()[0].clips[0].wave == wave && !e.correctPitch(t, 999, s, why));
            arr.clear();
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
                QFile::remove(QString::fromStdString(k.clips[0].wave->path));
            }
        }
        e.newProject();
        CHECK(e.arrange().tracks().empty());
    }
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
