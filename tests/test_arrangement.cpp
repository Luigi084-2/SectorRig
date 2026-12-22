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
        // Beta 0.1: one rig, no arrangement.
        QJsonObject old = saved;
        old.insert(QStringLiteral("rig"), saved.value(QStringLiteral("rigs")).toObject().value(QStringLiteral("bass")));
        old.remove(QStringLiteral("rigs"));
        old.remove(QStringLiteral("arrangement"));
        e.loadProject(old, why);
        CHECK(has(Instrument::Guitar, "amp.bass-tube") && e.arrange().tracks().empty());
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
