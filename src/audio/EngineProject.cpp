// SPDX-License-Identifier: GPL-3.0-or-later
// Projects: the engine's state written as JSON (a .srig file, and the session kept between two
// launches), and read back.
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonValue>
#include <algorithm>

#include "Engine.h"

namespace rt::audio {

// A sound: bank and program, or an SFZ instrument (its file and family; older SectorRig reads it as the
// General MIDI sound 0 of bank 0, as the fields say).
QJsonObject soundJson(const Sound& s) {
    QJsonObject o{{QStringLiteral("bank"), s.bank}, {QStringLiteral("program"), s.program}, {QStringLiteral("sfont"), s.sfont},
                  {QStringLiteral("name"), QString::fromStdString(s.name)}};
    if (s.isSfz()) {
        o.insert(QStringLiteral("sfz"), QFile::decodeName(s.sfz.c_str()));
        o.insert(QStringLiteral("family"), s.family);
        o.insert(QStringLiteral("gain"), static_cast<double>(s.gainDb));
    }
    return o;
}

Sound soundFrom(const QJsonObject& o) {
    Sound s;
    s.bank = o.value(QStringLiteral("bank")).toInt();
    s.program = o.value(QStringLiteral("program")).toInt();
    s.sfont = o.value(QStringLiteral("sfont")).toInt();
    s.name = o.value(QStringLiteral("name")).toString().toStdString();
    s.sfz = QFile::encodeName(o.value(QStringLiteral("sfz")).toString()).toStdString();
    s.family = o.value(QStringLiteral("family")).toInt(-1);
    s.gainDb = static_cast<float>(std::clamp(o.value(QStringLiteral("gain")).toDouble(), -24.0, 24.0));
    return s;
}

namespace {

constexpr int kFormat = 1;

QJsonObject gridJson(const LoopGrid& g) {
    QJsonObject o{{QStringLiteral("bars"), g.bars}, {QStringLiteral("bpm"), g.bpm}, {QStringLiteral("beatsPerBar"), g.beatsPerBar},
            {QStringLiteral("barCount"), g.barCount}};
    if (g.beat > 0) o.insert(QStringLiteral("beat"), g.beat);
    return o;
}

LoopGrid gridFrom(const QJsonObject& o, const LoopGrid& fallback) {
    LoopGrid g = fallback;
    g.bars = o.value(QStringLiteral("bars")).toBool(g.bars);
    g.bpm = std::clamp(o.value(QStringLiteral("bpm")).toInt(g.bpm), 40, 240);
    g.beatsPerBar = std::clamp(o.value(QStringLiteral("beatsPerBar")).toInt(g.beatsPerBar), 1, 12);
    g.barCount = std::clamp(o.value(QStringLiteral("barCount")).toInt(g.barCount), 1, 16);
    const double beat = o.value(QStringLiteral("beat")).toDouble();
    g.beat = beat >= .1 && beat <= 4 ? beat : 0;
    return g;
}

QJsonArray intsJson(const std::vector<int>& v) {
    QJsonArray a;
    for (int x : v) a.append(x);
    return a;
}

// Loop events: four numbers each (frame, status, data 1, data 2), in one flat list.
QJsonArray loopEventsJson(const std::vector<LoopEvent>& ev) {
    QJsonArray a;
    for (const LoopEvent& e : ev) {
        a.append(static_cast<qint64>(e.frame));
        a.append(e.status);
        a.append(e.d1);
        a.append(e.d2);
    }
    return a;
}

std::vector<LoopEvent> loopEventsFrom(const QJsonArray& a) {
    std::vector<LoopEvent> ev;
    for (qsizetype i = 0; i + 3 < a.size(); i += 4) {
        LoopEvent e;
        e.frame = static_cast<uint32_t>(std::max<qint64>(0, a[i].toInteger()));
        e.status = static_cast<uint8_t>(a[i + 1].toInt());
        e.d1 = static_cast<uint8_t>(a[i + 2].toInt() & 0x7F);
        e.d2 = static_cast<uint8_t>(a[i + 3].toInt() & 0x7F);
        const uint8_t type = e.status & 0xF0;
        if (type != 0x80 && type != 0x90 && type != 0xB0 && type != 0xE0) continue;   // only what the looper records
        ev.push_back(e);
    }
    std::stable_sort(ev.begin(), ev.end(), [](const LoopEvent& x, const LoopEvent& y) { return x.frame < y.frame; });
    return ev;
}

// Take events: nine numbers each (frame, kind, status, d1, d2, bank, program, sfont, gain x 1000). A sound chosen
// that is an SFZ instrument: sfont -1 - n, n its place in the take's "sfz" list of files (older SectorRig
// leaves it out, no bank having that number).
QJsonArray perfJson(const std::vector<PerfEvent>& ev, QJsonArray& sfzFiles) {
    QJsonArray a;
    for (PerfEvent e : ev) {
        if (e.kind == PerfEvent::Select && e.sfz >= 0) {
            const QString file = QFile::decodeName(sfzPath(e.sfz).c_str());
            int n = -1;
            for (qsizetype k = 0; k < sfzFiles.size() && n < 0; ++k)
                if (sfzFiles[k].toString() == file) n = static_cast<int>(k);
            if (n < 0) {
                n = static_cast<int>(sfzFiles.size());
                sfzFiles.append(file);
            }
            e.sfont = -1 - n;
        }
        a.append(static_cast<qint64>(e.frame));
        a.append(static_cast<int>(e.kind));
        a.append(e.status);
        a.append(e.d1);
        a.append(e.d2);
        a.append(e.bank);
        a.append(e.program);
        a.append(e.sfont);
        a.append(static_cast<int>(e.gain * 1000.0f + 0.5f));
    }
    return a;
}

std::vector<PerfEvent> perfFrom(const QJsonArray& a, const QJsonArray& sfzFiles) {
    std::vector<PerfEvent> ev;
    for (qsizetype i = 0; i + 8 < a.size(); i += 9) {
        PerfEvent e;
        e.frame = static_cast<uint64_t>(std::max<qint64>(0, a[i].toInteger()));
        const int kind = a[i + 1].toInt();
        if (kind < PerfEvent::Midi || kind > PerfEvent::AllSoundsOff) continue;
        e.kind = static_cast<PerfEvent::Kind>(kind);
        e.status = static_cast<uint8_t>(a[i + 2].toInt());
        e.d1 = static_cast<uint8_t>(a[i + 3].toInt());
        e.d2 = static_cast<uint8_t>(a[i + 4].toInt());
        e.bank = a[i + 5].toInt();
        e.program = a[i + 6].toInt();
        e.sfont = a[i + 7].toInt();
        if (e.sfont < 0) {
            const int n = -1 - e.sfont;
            e.sfont = 0;
            if (n < sfzFiles.size()) e.sfz = sfzId(QFile::encodeName(sfzFiles[n].toString()).toStdString());
        }
        e.gain = static_cast<float>(a[i + 8].toInt()) / 1000.0f;
        ev.push_back(e);
    }
    return ev;
}

} // namespace

QJsonObject Engine::projectData() const {
    QJsonObject o;
    o.insert(QStringLiteral("app"), QStringLiteral("SectorRig"));
    o.insert(QStringLiteral("format"), kFormat);
    if (m_synth && m_sound >= 0 && m_sound < static_cast<int>(m_synth->sounds().size()))
        o.insert(QStringLiteral("sound"), soundJson(m_synth->sounds()[m_sound]));
    if (m_synth && m_kit >= 0 && m_kit < static_cast<int>(m_synth->drumKits().size()))
        o.insert(QStringLiteral("kit"), soundJson(m_synth->drumKits()[m_kit]));
    o.insert(QStringLiteral("levels"), intsJson(std::vector<int>(std::begin(m_levels), std::end(m_levels))));
    o.insert(QStringLiteral("controls"), intsJson(std::vector<int>(std::begin(m_controls), std::end(m_controls))));

    const LoopState st = m_looper.saved();
    QJsonObject loop;
    loop.insert(QStringLiteral("rate"), static_cast<int>(st.rate));
    loop.insert(QStringLiteral("unit"), st.unit);
    loop.insert(QStringLiteral("hasGrid"), st.hasGrid);
    loop.insert(QStringLiteral("grid"), gridJson(st.grid));
    loop.insert(QStringLiteral("nextGrid"), gridJson(m_looper.grid()));
    loop.insert(QStringLiteral("metronome"), m_looper.metronome());
    QJsonArray layers;
    for (const LoopLayer& l : st.layers) {
        QJsonObject j;
        j.insert(QStringLiteral("channel"), l.channel);
        j.insert(QStringLiteral("sound"), soundJson(l.sound));
        j.insert(QStringLiteral("volume"), l.volume);
        j.insert(QStringLiteral("pan"), l.pan);
        j.insert(QStringLiteral("muted"), l.muted);
        j.insert(QStringLiteral("hasKeys"), l.hasKeys);
        j.insert(QStringLiteral("hasDrums"), l.hasDrums);
        j.insert(QStringLiteral("units"), l.units);
        j.insert(QStringLiteral("clips"), intsJson(l.clips));
        j.insert(QStringLiteral("trimStart"), static_cast<qint64>(l.trimStart));
        j.insert(QStringLiteral("trimEnd"), static_cast<qint64>(l.trimEnd));
        j.insert(QStringLiteral("events"), loopEventsJson(l.events));
        layers.append(j);
    }
    loop.insert(QStringLiteral("layers"), layers);
    o.insert(QStringLiteral("loop"), loop);

    QJsonObject rigs;
    static const char* names[rig::kInstruments] = {"guitar", "bass", "voice"};
    for (int i = 0; i < rig::kInstruments; ++i) rigs.insert(QString::fromLatin1(names[i]), rigData(static_cast<rig::Instrument>(i)));
    o.insert(QStringLiteral("rigs"), rigs);
    o.insert(QStringLiteral("arrangement"), arrangeData());
    o.insert(QStringLiteral("audioLoop"), audioLoopData());

    if (!m_lastTake.empty()) {
        QJsonObject t;
        t.insert(QStringLiteral("rate"), m_lastTake.rate);
        t.insert(QStringLiteral("length"), static_cast<qint64>(m_lastTake.length));
        QJsonArray sfzFiles;
        t.insert(QStringLiteral("setup"), perfJson(m_lastTake.setup, sfzFiles));
        t.insert(QStringLiteral("events"), perfJson(m_lastTake.events, sfzFiles));
        if (!sfzFiles.isEmpty()) t.insert(QStringLiteral("sfz"), sfzFiles);
        o.insert(QStringLiteral("take"), t);
    }
    return o;
}

bool Engine::loadProject(const QJsonObject& data, QString& error) {
    // Ritournelle's projects are read too: the format came from there.
    const QString app = data.value(QStringLiteral("app")).toString();
    if (app != QStringLiteral("SectorRig") && app != QStringLiteral("Ritournelle")) {
        error = QStringLiteral("not a SectorRig project");
        return false;
    }
    if (data.value(QStringLiteral("format")).toInt() > kFormat) {
        error = QStringLiteral("made by a newer version of SectorRig");
        return false;
    }
    if (m_recorder.recording()) stopTake();
    // The rigs and the arrangement need no sound bank. "rig": the only one, in beta 0.1.
    if (data.contains(QStringLiteral("rig"))) loadRig(rig::Instrument::Guitar, data.value(QStringLiteral("rig")).toObject());
    const QJsonObject rigs = data.value(QStringLiteral("rigs")).toObject();
    static const char* names[rig::kInstruments] = {"guitar", "bass", "voice"};
    for (int i = 0; i < rig::kInstruments; ++i)
        if (rigs.contains(QString::fromLatin1(names[i]))) loadRig(static_cast<rig::Instrument>(i), rigs.value(QString::fromLatin1(names[i])).toObject());
    loadArrange(data.value(QStringLiteral("arrangement")).toObject());
    loadAudioLoop(data.value(QStringLiteral("audioLoop")).toObject());
    if (!m_synth) {   // the sounds are not loaded yet: as soon as they are
        m_pendingProject = data;
        return true;
    }
    applyProject(data);
    applyAll();
    return true;
}

void Engine::applyProject(const QJsonObject& o) {
    // Sound and kit, found again by bank and program (or SFZ file).
    // The SFZ instruments of the project: added to the user's list if their files are there (the project may
    // come from another computer), else replaced by a sound of their family.
    QStringList newSfz;
    const auto sfzOf = [&](const Sound& s) {
        if (!s.isSfz() || !QFileInfo::exists(QFile::decodeName(s.sfz.c_str()))) return;
        if (std::none_of(m_sfzList.begin(), m_sfzList.end(), [&s](const Sound& k) { return k.sfz == s.sfz; }))
            newSfz << QFile::decodeName(s.sfz.c_str());
    };
    const Sound projectSound = soundFrom(o.value(QStringLiteral("sound")).toObject());
    const Sound projectKit = soundFrom(o.value(QStringLiteral("kit")).toObject());
    sfzOf(projectSound);
    sfzOf(projectKit);
    for (const QJsonValue& v : o.value(QStringLiteral("loop")).toObject().value(QStringLiteral("layers")).toArray())
        sfzOf(soundFrom(v.toObject().value(QStringLiteral("sound")).toObject()));
    if (!newSfz.isEmpty()) {
        const size_t before = m_sfzList.size();
        addSfz(newSfz);
        // The family and gain the project gave them, rather than the ones guessed.
        for (size_t k = before; k < m_sfzList.size(); ++k) {
            const auto fam = [&](const Sound& s) {
                if (s.sfz != m_sfzList[k].sfz) return;
                if (s.family >= 0) m_sfzList[k].family = std::min(s.family, int(Sound::kDrumKitCategory));
                m_sfzList[k].gainDb = s.gainDb;
            };
            fam(projectSound);
            fam(projectKit);
            for (const QJsonValue& v : o.value(QStringLiteral("loop")).toObject().value(QStringLiteral("layers")).toArray())
                fam(soundFrom(v.toObject().value(QStringLiteral("sound")).toObject()));
        }
        sfzListChanged();
    }
    if (o.contains(QStringLiteral("sound"))) {
        const int i = findSound(sounds(), projectSound);
        if (i >= 0) selectSound(i);
    }
    if (o.contains(QStringLiteral("kit"))) {
        const int i = findKit(drumKits(), projectKit);
        if (i >= 0) selectKit(i);
    }
    const QJsonArray levels = o.value(QStringLiteral("levels")).toArray();
    for (int i = 0; i < LevelCount && i < levels.size(); ++i) setLevel(static_cast<Level>(i), levels[i].toInt(m_levels[i]));
    const QJsonArray controls = o.value(QStringLiteral("controls")).toArray();
    for (int c = 0; c < Synth::ControlCount; ++c)
        setSoundControl(c, c < controls.size() ? controls[c].toInt() : Synth::controlDefault(static_cast<Synth::Control>(c)));

    const QJsonObject loop = o.value(QStringLiteral("loop")).toObject();
    if (loop.contains(QStringLiteral("nextGrid"))) setLoopGrid(gridFrom(loop.value(QStringLiteral("nextGrid")).toObject(), m_looper.grid()));
    if (loop.contains(QStringLiteral("metronome"))) setMetronome(loop.value(QStringLiteral("metronome")).toBool(true));
    LoopState st;
    st.rate = static_cast<unsigned>(std::max(1, loop.value(QStringLiteral("rate")).toInt(48000)));
    st.unit = loop.value(QStringLiteral("unit")).toDouble();
    st.hasGrid = loop.value(QStringLiteral("hasGrid")).toBool();
    st.grid = gridFrom(loop.value(QStringLiteral("grid")).toObject(), LoopGrid());
    for (const QJsonValue& v : loop.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject j = v.toObject();
        LoopLayer l;
        l.channel = j.value(QStringLiteral("channel")).toInt();
        l.sound = soundFrom(j.value(QStringLiteral("sound")).toObject());
        if (l.sound.isSfz() && !QFileInfo::exists(QFile::decodeName(l.sound.sfz.c_str()))) {
            const int k = findSound(sounds(), l.sound);   // its file is gone: a sound of its family
            if (k >= 0) l.sound = sounds()[static_cast<size_t>(k)];
        }
        l.volume = std::clamp(j.value(QStringLiteral("volume")).toInt(100), 0, 127);
        l.pan = std::clamp(j.value(QStringLiteral("pan")).toInt(64), 0, 127);
        l.muted = j.value(QStringLiteral("muted")).toBool();
        l.hasKeys = j.value(QStringLiteral("hasKeys")).toBool();
        l.hasDrums = j.value(QStringLiteral("hasDrums")).toBool();
        l.units = j.value(QStringLiteral("units")).toInt(1);
        l.clips.clear();
        for (const QJsonValue& c : j.value(QStringLiteral("clips")).toArray()) l.clips.push_back(c.toInt());
        l.events = loopEventsFrom(j.value(QStringLiteral("events")).toArray());
        l.trimStart = static_cast<uint32_t>(std::max<qint64>(0, j.value(QStringLiteral("trimStart")).toInteger()));
        l.trimEnd = static_cast<uint32_t>(std::max<qint64>(0, j.value(QStringLiteral("trimEnd")).toInteger()));
        // Events on the channels the layer plays, whatever the file says.
        for (LoopEvent& e : l.events)
            if ((e.status & 0x0F) != Looper::kDrumChannel) e.status = static_cast<uint8_t>((e.status & 0xF0) | (l.channel & 0x0F));
        st.layers.push_back(l);
    }
    if (!m_looper.restore(st)) m_looper.clear();
    applyLayers();
    emit loopChanged();

    m_lastTake = Performance();
    const QJsonObject t = o.value(QStringLiteral("take")).toObject();
    if (!t.isEmpty()) {
        m_lastTake.rate = t.value(QStringLiteral("rate")).toDouble(48000);
        m_lastTake.length = static_cast<uint64_t>(std::max<qint64>(0, t.value(QStringLiteral("length")).toInteger()));
        const QJsonArray sfzFiles = t.value(QStringLiteral("sfz")).toArray();
        m_lastTake.setup = perfFrom(t.value(QStringLiteral("setup")).toArray(), sfzFiles);
        m_lastTake.events = perfFrom(t.value(QStringLiteral("events")).toArray(), sfzFiles);
        if (m_lastTake.rate <= 0) m_lastTake = Performance();
    }
    emit takeChanged();
}

void Engine::newProject() {
    if (m_recorder.recording()) stopTake();
    m_looper.clear();
    m_arrange.clear();
    m_audioLoop.clear();
    ++m_project;
    m_jobs.clear();
    m_lastTakeId = 0;
    m_preview.stop();
    emit arrangementChanged();
    m_lastTake = Performance();
    resetSoundControls();
    emit loopChanged();
    emit takeChanged();
}

} // namespace rt::audio
