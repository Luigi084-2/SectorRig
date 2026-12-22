// SPDX-License-Identifier: GPL-3.0-or-later
// Projects with the whole engine (needs miniaudio's silent "null" output: SECTORRIG_DUMMY_AUDIO, and the two
// sound banks): an 80s sound, levels, sound controls, a loop with blocks and a recording, written as JSON,
// read back by another engine (as after a restart) and found identical. Then SFZ instruments: added, in their
// family, played, kept in a project and its take, added back on another computer, replaced when gone.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "audio/Engine.h"

using namespace rt::audio;

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                              \
    } while (0)

static void wait(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

static bool ready(Engine& e) {
    QElapsedTimer t;
    t.start();
    while (e.state() != Engine::State::Ready && t.elapsed() < 10000) wait(20);
    return e.state() == Engine::State::Ready;
}

// An SFZ instrument named as a piano: one region, a 440 Hz sine sample.
static QString writeSfz(const QString& folder, const QString& name) {
    QDir().mkpath(folder);
    const QString wav = QDir(folder).filePath(QStringLiteral("sine.wav"));
    {
        std::ofstream f(QFile::encodeName(wav).toStdString(), std::ios::binary);
        const int rate = 48000, n = rate;
        const auto u32 = [&f](uint32_t v) { f.put(char(v)).put(char(v >> 8)).put(char(v >> 16)).put(char(v >> 24)); };
        const auto u16 = [&f](uint16_t v) { f.put(char(v)).put(char(v >> 8)); };
        f.write("RIFF", 4);
        u32(36 + n * 2);
        f.write("WAVEfmt ", 8);
        u32(16), u16(1), u16(1), u32(rate), u32(rate * 2), u16(2), u16(16);
        f.write("data", 4);
        u32(n * 2);
        for (int i = 0; i < n; ++i) u16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(16000 * std::sin(2 * 3.14159265358979 * 440 * i / rate)))));
    }
    const QString sfz = QDir(folder).filePath(name);
    std::ofstream(QFile::encodeName(sfz).toStdString()) << "<region> sample=sine.wav pitch_keycenter=69\n";
    return sfz;
}

static void waitSfz(Engine& e, int status) {
    QElapsedTimer t;
    t.start();
    while (e.keysSfzStatus() != status && t.elapsed() < 10000) wait(20);
}

static void sfzTests(const QString& root) {
    const QString sfz = writeSfz(QDir(root).filePath(QStringLiteral("SFZ/My Grand")), QStringLiteral("My_Grand_Piano.sfz"));
    QJsonObject project;
    {
        Engine e;
        e.start();
        CHECK(ready(e));
        CHECK(e.sfzInstruments().empty());
        CHECK(e.addSfz({sfz}) == 1);
        CHECK(e.addSfz({sfz}) == 0);                                   // once only
        CHECK(e.addSfz({QDir(root).filePath(QStringLiteral("SFZ/My Grand/sine.wav")), QStringLiteral("/nowhere.sfz")}) == 0);
        CHECK(e.sfzInstruments().size() == 1);
        if (e.sfzInstruments().size() != 1) return;
        CHECK(e.sfzInstruments()[0].name == "My Grand Piano" && e.sfzInstruments()[0].family == 0);
        // At the head of the pianos: the first sound of the list.
        CHECK(e.sounds()[0].isSfz() && e.sounds()[0].name == "My Grand Piano");
        e.selectSound(0);
        waitSfz(e, static_cast<int>(SfzSynth::Status::Ready));
        CHECK(e.keysSfzStatus() == static_cast<int>(SfzSynth::Status::Ready));
        e.startTake();
        e.keyNote(69, 100);
        wait(300);
        e.keyNote(69, 0);
        wait(200);
        e.stopTake();
        int selects = 0;
        for (const PerfEvent& ev : e.lastTake().setup)
            if (ev.kind == PerfEvent::Select && ev.d1 == 0 && ev.sfz >= 0 && sfzPath(ev.sfz) == QFile::encodeName(sfz).toStdString()) ++selects;
        CHECK(selects == 1);
        project = e.projectData();
        CHECK(project.value(QStringLiteral("sound")).toObject().value(QStringLiteral("sfz")).toString() == sfz);
        CHECK(project.value(QStringLiteral("take")).toObject().value(QStringLiteral("sfz")).toArray().size() == 1);
        // Moved to the strings: still the sound played, now in that family.
        e.setSfzFamily(0, 5);
        CHECK(e.currentSound() >= 0 && e.sounds()[e.currentSound()].isSfz() && e.sounds()[e.currentSound()].category() == 5);
        // Removed: one of the strings instead.
        e.removeSfz(0);
        CHECK(e.sfzInstruments().empty());
        CHECK(e.currentSound() >= 0 && !e.sounds()[e.currentSound()].isSfz() && e.sounds()[e.currentSound()].category() == 5);
    }
    // Another computer (an empty list): the project's instrument is added back, with its family, and played.
    {
        const QByteArray text = QJsonDocument(project).toJson(QJsonDocument::Compact);
        Engine e;
        e.start();
        CHECK(ready(e));
        CHECK(e.sfzInstruments().empty());
        QString error;
        CHECK(e.loadProject(QJsonDocument::fromJson(text).object(), error));
        CHECK(e.sfzInstruments().size() == 1);
        CHECK(e.currentSound() >= 0 && e.sounds()[e.currentSound()].isSfz());
        waitSfz(e, static_cast<int>(SfzSynth::Status::Ready));
        CHECK(e.keysSfzStatus() == static_cast<int>(SfzSynth::Status::Ready));
        // The take read back: its sound chosen is the same file.
        int selects = 0;
        for (const PerfEvent& ev : e.lastTake().setup)
            if (ev.kind == PerfEvent::Select && ev.sfz >= 0 && sfzPath(ev.sfz) == QFile::encodeName(sfz).toStdString()) ++selects;
        CHECK(selects == 1);
        CHECK(e.projectData() == project);                       // saved again: the same
        CHECK(project.value(QStringLiteral("app")).toString() == QStringLiteral("SectorRig"));
        // A project of Ritournelle opens as well (and is written back as SectorRig's); another program's does not.
        QJsonObject other = project;
        other.insert(QStringLiteral("app"), QStringLiteral("Ritournelle"));
        CHECK(e.loadProject(other, error));
        CHECK(e.projectData() == project);
        other.insert(QStringLiteral("app"), QStringLiteral("Something else"));
        CHECK(!e.loadProject(other, error));
        e.removeSfz(0);
    }
    // The file gone: a piano of the bank instead.
    {
        QFile::remove(sfz);
        Engine e;
        e.start();
        CHECK(ready(e));
        QString error;
        CHECK(e.loadProject(project, error));
        CHECK(e.sfzInstruments().empty());
        CHECK(e.currentSound() >= 0 && !e.sounds()[e.currentSound()].isSfz() && e.sounds()[e.currentSound()].category() == 0);
    }
}

// SFZ drum kits for the pads: a catalogue kit installed before 1.0 (family 14, no gain) becomes a kit with the
// catalogue's gain and note map; chosen for the pads, kept between sessions; removed, a kit of the bank instead.
static void kitTests(const QString& root, const QString& catalogue) {
    if (catalogue.isEmpty()) return;
    const QString folder = QDir(root).filePath(QStringLiteral("SFZ/freepats-colombo-kit"));
    const QString file = writeSfz(folder, QStringLiteral("ColomboADK FreePats 20200530.sfz"));
    {
        QSettings st;   // as 0.9 wrote it
        st.remove(QStringLiteral("sfz"));
        st.beginWriteArray(QStringLiteral("sfz"), 1);
        st.setArrayIndex(0);
        st.setValue(QStringLiteral("file"), file);
        st.setValue(QStringLiteral("name"), QStringLiteral("Colombo Drumkit"));
        st.setValue(QStringLiteral("family"), 14);
        st.endArray();
    }
    {
        Engine e;
        e.start();
        CHECK(ready(e));
        CHECK(e.sfzInstruments().size() == 1);
        if (e.sfzInstruments().size() != 1) return;
        const Sound kit = e.sfzInstruments()[0];
        CHECK(kit.family == Sound::kDrumKitCategory && kit.isKit());
        CHECK(kit.gainDb == 3.5f);
        const int8_t* map = rt::audio::sfzNoteMap(kit.sfz);
        CHECK(map && map[36] == 48 && map[38] == 51 && map[42] == 57);
        CHECK(!e.drumKits().empty() && e.drumKits()[0] == kit);
        e.selectKit(0);
        CHECK(e.currentKit() == 0);
        e.pad(0, 100);
        wait(100);
        e.pad(0, 0);
    }
    {
        Engine e;   // the next launch: still the SFZ kit, still a kit (not changed back)
        e.start();
        CHECK(ready(e));
        CHECK(e.currentKit() == 0 && e.currentKit() < static_cast<int>(e.drumKits().size()) && e.drumKits()[0].isSfz());
        CHECK(!e.sfzInstruments().empty() && e.sfzInstruments()[0].family == Sound::kDrumKitCategory);
        e.removeSfz(0);
        CHECK(e.currentKit() >= 0 && !e.drumKits()[static_cast<size_t>(e.currentKit())].isSfz());
    }
}

// Lists of sounds: the encoder and Previous / Next go through the active list only; kept in the settings.
static void listTests() {
    {
        Engine e;
        e.start();
        CHECK(ready(e));
        CHECK(e.soundLists().empty() && e.activeList() == -1);
        CHECK(e.browsed().size() == e.sounds().size());
        CHECK(e.addSoundList(QStringLiteral("  ")) == -1);              // no name, no list
        const int fav = e.addSoundList(QStringLiteral("Favourites"));
        CHECK(fav == 0 && e.activeList() == 0);
        CHECK(e.browsed().size() == e.sounds().size());                // empty: every sound still browsed
        // Three sounds of three families, in the order the person chose.
        CHECK(e.addToList(fav, 40));
        CHECK(e.addToList(fav, 0));
        CHECK(e.addToList(fav, 41));
        CHECK(!e.addToList(fav, 0));                                   // once only
        CHECK(e.inList(fav, 41) && !e.inList(fav, 1));
        CHECK((e.browsed() == std::vector<int>{40, 0, 41}));
        e.selectSound(5);                                              // outside the list
        e.step(1);
        CHECK(e.currentSound() == 40);
        e.step(1);
        CHECK(e.currentSound() == 0);
        e.step(1);
        CHECK(e.currentSound() == 41);
        e.step(1);
        CHECK(e.currentSound() == 40);                                 // wraps
        e.step(-1);
        CHECK(e.currentSound() == 41);
        // Next family within the list: 40 and 41 are both organs, 0 a piano.
        e.selectSound(40);
        e.nextCategory();
        CHECK(e.currentSound() == 0);
        e.nextCategory();
        CHECK(e.currentSound() == 41);
        e.moveInList(fav, 2, -1);                                      // 41 before 0
        CHECK((e.browsed() == std::vector<int>{40, 41, 0}));
        e.removeFromList(fav, 0);
        CHECK((e.browsed() == std::vector<int>{41, 0}));
        const int song = e.addSoundList(QStringLiteral("Song A"));
        CHECK(song == 1 && e.activeList() == 1);
        e.addToList(song, 10);
        e.renameSoundList(song, QStringLiteral("Song B"));
        e.setActiveList(-1);
        e.step(1);                                                     // every sound again: after 41
        CHECK(e.currentSound() == 42);
        e.setActiveList(fav);
    }
    {   // Read back by another engine (the next launch).
        Engine e;
        e.start();
        CHECK(ready(e));
        CHECK(e.soundLists().size() == 2 && e.activeList() == 0);
        if (e.soundLists().size() == 2) {
            CHECK(e.soundLists()[1].name == "Song B");
            CHECK((e.browsed() == std::vector<int>{41, 0}));
        }
        e.removeSoundList(0);
        CHECK(e.soundLists().size() == 1 && e.activeList() == -1);
        e.removeSoundList(0);
        CHECK(e.soundLists().empty());
    }
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);   // settings of the test, not the user's
    if (argc < 3 || !QFile::exists(QString::fromLocal8Bit(argv[1])) || !QFile::exists(QString::fromLocal8Bit(argv[2]))) {
        std::printf("SKIP: the two sound banks are needed\n");
        return 0;
    }
    QTemporaryDir dir;
    QFile::copy(QString::fromLocal8Bit(argv[1]), dir.filePath(QStringLiteral("GeneralUser-GS.sf2")));
    QFile::copy(QString::fromLocal8Bit(argv[2]), dir.filePath(QStringLiteral("Ritournelle-80s.sf2")));
    qputenv("SECTORRIG_SOUNDS", QFile::encodeName(dir.path()));
    if (argc > 3) qputenv("SECTORRIG_SFZ_CATALOG", QFile::encodeName(QString::fromLocal8Bit(argv[3])));   // the real one

    QJsonObject saved;
    {
        Engine e;
        e.start();
        if (!ready(e)) {
            std::printf("SKIP: no sound output (build with SECTORRIG_DUMMY_AUDIO)\n");
            return 0;
        }
        CHECK(e.bankPaths().size() == 2);
        int s80 = -1;
        for (int i = 0; i < static_cast<int>(e.sounds().size()); ++i)
            if (e.sounds()[i].name == "Juno Pad") s80 = i;
        CHECK(s80 >= 0);
        e.selectSound(s80);
        e.setLevel(Engine::KeysVolume, 70);
        e.setLevel(Engine::KeysPan, 40);
        e.setSoundControl(Synth::Brightness, 30);
        e.setSoundControl(Synth::WahDepth, 50);
        e.startTake();
        // A free loop of about 0.5 s, then two more blocks of it.
        e.loopRecord();
        e.keyNote(60, 100);
        wait(200);
        e.keyNote(60, 0);
        wait(300);
        e.loopRecord();
        wait(100);
        CHECK(e.looper().state() == Looper::State::Playing);
        CHECK(e.looper().layers().size() == 1);
        CHECK(e.loopDuplicate(0, 0, 2) == 2);
        CHECK(e.loopMoveClip(0, 2, 4) == 2);
        e.loopSetMix(0, 90, 20);
        wait(300);
        e.stopTake();
        CHECK(!e.lastTake().empty());
        saved = e.projectData();
        CHECK(e.looper().layers()[0].volume == 90);
        CHECK(e.looper().layers()[0].sound.sfont == Sound::kSynth80Bank);
    }
    // Through text, as in the file.
    const QByteArray text = QJsonDocument(saved).toJson(QJsonDocument::Compact);
    std::printf("project: %lld bytes\n", static_cast<long long>(text.size()));
    const QJsonObject read = QJsonDocument::fromJson(text).object();
    {
        Engine e;
        QString error;
        CHECK(e.loadProject(read, error));          // before the sounds: waits for them
        CHECK(e.projectPending());
        e.start();
        CHECK(ready(e));
        CHECK(!e.projectPending());
        CHECK(e.currentSound() >= 0 && e.sounds()[e.currentSound()].name == "Juno Pad");
        CHECK(e.level(Engine::KeysVolume) == 70 && e.level(Engine::KeysPan) == 40);
        CHECK(e.soundControl(Synth::Brightness) == 30 && e.soundControl(Synth::WahDepth) == 50);
        CHECK(e.looper().state() == Looper::State::Stopped);
        CHECK(e.looper().layers().size() == 1);
        if (!e.looper().layers().empty()) {
            const LoopLayer& l = e.looper().layers()[0];
            CHECK(l.clips == std::vector<int>({0, 1, 4}));
            CHECK(l.volume == 90 && l.pan == 20);
            CHECK(l.sound.name == "Juno Pad");
        }
        CHECK(!e.lastTake().empty());
        // Saved again: the same project.
        QJsonObject again = e.projectData();
        CHECK(again == saved);
        if (again != saved) std::printf("%s\n---\n%s\n", text.constData(), QJsonDocument(again).toJson(QJsonDocument::Compact).constData());
        // Not a project.
        QJsonObject other;
        other.insert(QStringLiteral("app"), QStringLiteral("Something"));
        CHECK(!e.loadProject(other, error));
        // A score played with the sound of the keys, on its own channel, recorded in a take; then silently.
        {
            rt::score::Score s;
            std::string err;
            CHECK(rt::score::parseText("tempo: 240\ntime: 4/4\nright: c5/8 d5 e5 f5 g5/2\nleft: c3/1", s, err));
            e.startTake();
            e.scorePlay(s, 0, 2.0, true);   // 480 quarter notes a minute: 0.5 s
            CHECK(e.scorePlaying());
            QElapsedTimer t;
            t.start();
            bool finished = false;
            QObject::connect(&e, &Engine::scoreFinished, [&finished] { finished = true; });
            while (!finished && t.elapsed() < 3000) wait(10);
            CHECK(finished && !e.scorePlaying());
            e.stopTake();
            int ons = 0, offs = 0;
            for (const PerfEvent& ev : e.lastTake().events) {
                if (ev.kind != PerfEvent::Midi) continue;
                if (ev.status == 0x9E && ev.d2 > 0) ++ons;
                if (ev.status == 0x8E) ++offs;
            }
            std::printf("score: %d notes played, %d released, in %lld ms\n", ons, offs, static_cast<long long>(t.elapsed()));
            CHECK(ons == 6 && offs == 6);
            CHECK(e.scoreBeat() == 0.0);   // back to the start
            e.startTake();
            e.scorePlay(s, 2.0, 2.0, false);   // from the middle, silently
            wait(100);
            e.scoreStop();
            CHECK(e.scoreBeat() > 2.0 && e.scoreBeat() < 4.0);   // where it stopped
            e.stopTake();
            int heard = 0;
            for (const PerfEvent& ev : e.lastTake().events) heard += (ev.status == 0x9E && ev.d2 > 0) ? 1 : 0;
            CHECK(heard == 0);
            // With a count-in: a bar of 4 clicks (0.5 s at 480 a minute) first, the piece waiting at its start,
            // the clicks not recorded.
            e.startTake();
            e.scorePlay(s, 0, 2.0, true, true);
            wait(150);
            CHECK(e.scoreCountIn() >= 1 && e.scoreCountIn() <= 3);
            CHECK(e.scoreCountInLength() == 4);
            CHECK(e.scoreBeat() == 0.0);
            QElapsedTimer t2;
            t2.start();
            bool done = false;
            QObject::connect(&e, &Engine::scoreFinished, [&done] { done = true; });
            while (!done && t2.elapsed() < 3000) wait(10);
            e.stopTake();
            int ons2 = 0, clicks = 0;
            for (const PerfEvent& ev : e.lastTake().events) {
                ons2 += (ev.kind == PerfEvent::Midi && ev.status == 0x9E && ev.d2 > 0) ? 1 : 0;
                clicks += (ev.kind == PerfEvent::Midi && ev.status == 0x9F) ? 1 : 0;
            }
            std::printf("count-in: piece ended %lld ms after the first click\n", static_cast<long long>(t2.elapsed() + 150));
            CHECK(done && ons2 == 6 && clicks == 0);
            CHECK(t2.elapsed() + 150 >= 950);   // 0.5 s of count-in + 0.5 s of piece
            e.scoreStop();
        }
        // A new project: loop and recording gone, controls back.
        e.newProject();
        CHECK(e.looper().layers().empty() && e.lastTake().empty());
        CHECK(e.soundControl(Synth::Brightness) == 64);
    }
    sfzTests(dir.path());
    listTests();
    kitTests(dir.path(), argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString());
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
