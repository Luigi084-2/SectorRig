// SPDX-License-Identifier: GPL-3.0-or-later
// The arrangement seen by the engine: what the instruments send to it, and its place in projects.
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QMetaObject>
#include <QStandardPaths>
#include <map>

#include "Engine.h"
#include "audio/Exporter.h"

namespace rt::audio {

using arrange::Clip;
using arrange::Master;
using arrange::Source;
using arrange::Strip;
using arrange::Track;
using arrange::Wave;

static const char* const kSources[] = {"guitar", "bass", "voice", "keys", "file", "group"};

QString Engine::recordingsFolder() {
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty()) music = QDir::homePath();
    return QDir(music).filePath(QStringLiteral("SectorRig"));
}

bool Engine::addFile(const QString& path, Source source, const QString& name, qint64 at, QString& error) {
    std::string e;
    const auto wave = Wave::load(path.toStdString(), e);
    if (!wave) { error = QString::fromStdString(e); return false; }
    m_arrange.remember();
    m_arrange.addClip(m_arrange.trackFor(source, name.toStdString(), at, wave->frames), wave, at);
    emit arrangementChanged();
    return true;
}

bool Engine::correctPitch(int track, int clip, const rig::PitchCorrector::Settings& settings, const QString& takeName, QString& error) {
    for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Clip& c : t.clips) if (c.id == clip) {
        rig::PitchCorrector p;
        p.prepare(arrange::kRate, settings.range);
        p.set(settings);
        // Its delay is taken off: the clip does not move.
        const int64_t late = p.latency(), n = c.wave->frames;
        std::vector<float> in(2 * rig::kMaxFrames), out(2 * rig::kMaxFrames), all;
        all.reserve(static_cast<size_t>(2 * (n + rig::kMaxFrames)));
        for (int64_t at = 0; at < n + late; at += rig::kMaxFrames) {
            for (int i = 0; i < rig::kMaxFrames; ++i)
                for (int k = 0; k < 2; ++k) in[static_cast<size_t>(2 * i + k)] = at + i < n ? c.wave->at(at + i, k) : 0.0f;
            p.process(in.data(), out.data(), rig::kMaxFrames);
            for (int i = 0; i < rig::kMaxFrames; ++i)
                if (at + i >= late && at + i < n + late) { all.push_back(out[static_cast<size_t>(2 * i)]); all.push_back(out[static_cast<size_t>(2 * i + 1)]); }
        }
        QDir().mkpath(recordingsFolder());
        const QString base = QDir(recordingsFolder()).filePath(QFileInfo(QString::fromStdString(c.wave->path)).completeBaseName() + QStringLiteral(" tuned"));
        QString path = base + QStringLiteral(".flac");
        for (int k = 2; QFileInfo::exists(path); ++k) path = base + QStringLiteral(" %1.flac").arg(k);
        std::string e;
        if (!arrange::saveStereo(path.toStdString(), all, e)) { error = QString::fromStdString(e); return false; }
        Clip changed = c;
        changed.wave = Wave::make(all, 2, path.toStdString());
        m_arrange.remember();
        m_arrange.setClip(track, changed);
        arrange::Take t;
        const arrange::Take* first = m_arrange.takeOf(c);
        t.source = Source::Voice;
        for (const Track& k : m_arrange.tracks()) if (k.id == track) t.source = k.source;
        t.name = takeName.toStdString();
        t.file = changed.wave->path;
        t.at = first ? first->at : c.start - c.from;
        t.track = track;
        m_arrange.addTake(t, changed.wave);
        emit arrangementChanged();
        return true;
    }
    error = QStringLiteral("no clip");
    return false;
}

void Engine::takeToArrangement(const Performance& p, uint64_t skip, const QString& name) {
    if (p.empty()) return;
    const bool last = skip == 0;
    QString e;
    if (last && m_lastTakeId && m_arrange.take(m_lastTakeId)) {   // written already
        if (!putTake(m_lastTakeId, 0, m_arrange.position(), name, e)) emit arrangementProblem(e);
        return;
    }
    m_jobs.push_back({p, skip, name, m_arrange.position(), true, last});
    nextJob();
}

static QString freeName(const QString& folder, const QString& base, const QString& end) {
    QString path = QDir(folder).filePath(base + end);
    for (int k = 2; QFileInfo::exists(path); ++k) path = QDir(folder).filePath(QStringLiteral("%1 (%2)%3").arg(base).arg(k).arg(end));
    return path;
}

void Engine::nextJob() {
    if (m_rendering || m_jobs.empty()) return;
    const KeysJob job = std::move(m_jobs.front());
    m_jobs.erase(m_jobs.begin());
    if (m_renderer.joinable()) m_renderer.join();
    QDir().mkpath(recordingsFolder());
    const QString path = freeName(recordingsFolder(), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")) + QStringLiteral(" keys"), QStringLiteral(".flac"));
    ExportOptions o;
    o.format = ExportOptions::Flac;
    o.rate = arrange::kRate;
    o.bits = 24;
    o.skip = job.skip;
    o.tail = job.skip == 0;   // a loop is cut on its bar, to be repeated
    const std::u8string u8 = [&] { const QByteArray b = path.toUtf8(); return std::u8string(b.begin(), b.end()); }();
    o.path = std::filesystem::path(u8);
    std::vector<std::string> banks;
    for (const QString& b : bankPaths()) banks.push_back(QFile::encodeName(b).toStdString());
    m_rendering = true;
    emit arrangementChanged();
    m_renderer = std::thread([this, job, o, banks, path, project = m_project] {
        std::string error;
        const bool ok = Exporter::write(job.p, banks, o, nullptr, &m_renderCancel, error);
        if (m_renderCancel.load()) return;   // the engine is going away
        std::string e;
        const auto wave = ok ? Wave::load(path.toStdString(), e) : nullptr;
        if (error.empty()) error = e;
        QMetaObject::invokeMethod(this, [this, wave, error, path, job, project] {
            m_rendering = false;
            if (!wave) { if (project == m_project && (job.place || !error.empty())) emit arrangementProblem(QString::fromStdString(error)); }
            else if (project == m_project) {        // else the project was changed meanwhile: the file stays on the disk
                arrange::Take t;
                t.source = Source::Keys;
                t.file = path.toStdString();
                if (job.skip == 0) t.at = job.last && !job.place ? job.at : arrange::Take::kNowhere;
                const int id = m_arrange.addTake(t, wave);
                if (job.last) m_lastTakeId = id;
                QString why;
                if (job.place && !putTake(id, 0, job.at, job.name, why)) emit arrangementProblem(why);
            }
            emit arrangementChanged();
            nextJob();
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------- takes

int Engine::keepRecording(const QString& path, Source source, const QString& trackName, qint64 at, int track, qint64 from, qint64 to, QString& error) {
    std::string e;
    const auto wave = Wave::load(path.toStdString(), e);
    if (!wave) { error = QString::fromStdString(e); return 0; }
    m_arrange.remember();
    if (std::none_of(m_arrange.tracks().begin(), m_arrange.tracks().end(), [track](const Track& t) { return t.id == track; })) {
        // A new one, with a name of its own.
        std::string name = trackName.toStdString();
        for (int k = 2; std::any_of(m_arrange.tracks().begin(), m_arrange.tracks().end(), [&name](const Track& t) { return t.name == name; }); ++k) name = trackName.toStdString() + " " + std::to_string(k);
        track = m_arrange.addTrack(name, source);
    }
    arrange::Take t;
    t.source = source;
    t.file = path.toStdString();
    t.at = at;
    t.track = track;
    const int id = m_arrange.addTake(t, wave);
    if (!m_arrange.useTake(track, id, from, to, e)) error = QString::fromStdString(e);   // kept all the same
    emit arrangementChanged();
    return id;
}

bool Engine::putTake(int id, int track, qint64 at, const QString& trackName, QString& error) {
    std::string e;
    const auto wave = m_arrange.waveOf(id, e);
    if (!wave) { error = QString::fromStdString(e); return false; }
    arrange::Take t = *m_arrange.take(id);
    const auto exists = [this](int k) { return std::any_of(m_arrange.tracks().begin(), m_arrange.tracks().end(), [k](const Track& x) { return x.id == k; }); };
    m_arrange.remember();
    if (at == arrange::Take::kNowhere) {
        at = t.at == arrange::Take::kNowhere ? m_arrange.position() : t.at;
        if (exists(t.track) && t.at != arrange::Take::kNowhere) {
            if (!m_arrange.useTake(t.track, id, 0, INT64_MAX, e)) { error = QString::fromStdString(e); return false; }
            emit arrangementChanged();
            return true;
        }
    }
    if (!exists(track)) track = m_arrange.trackFor(t.source, trackName.toStdString(), at, wave->frames);
    else m_arrange.carve(track, std::max<qint64>(0, at), at + wave->frames);   // dropped on a track: in place of what is there
    m_arrange.addClip(track, wave, at);
    if (!exists(t.track)) {   // its place, from now on
        t.track = track;
        t.at = at;
        m_arrange.changeTake(t);
    }
    emit arrangementChanged();
    return true;
}

std::vector<arrange::Take> Engine::otherRecordings() const {
    std::vector<arrange::Take> all;
    const QDir dir(recordingsFolder());
    for (const QFileInfo& f : dir.entryInfoList({QStringLiteral("*.flac")}, QDir::Files, QDir::Name | QDir::Reversed)) {
        const QString base = f.completeBaseName();
        if (base.endsWith(QStringLiteral(" dry"))) continue;     // the instrument without its amplifier
        arrange::Take t;
        for (int i = 0; i < 4; ++i) if (base.section(QLatin1Char(' '), 2).contains(QLatin1String(kSources[i]))) t.source = static_cast<Source>(i);
        if (t.source == Source::File) continue;                   // a mix, or something else
        t.file = f.absoluteFilePath().toStdString();
        t.name = base.toStdString();
        if (std::any_of(m_arrange.takes().begin(), m_arrange.takes().end(), [&](const arrange::Take& o) { return QFileInfo(QString::fromStdString(o.file)) == f; })) continue;
        t.frames = Wave::length(t.file);
        if (t.frames > 0) all.push_back(std::move(t));
    }
    return all;
}

int Engine::addOtherRecording(const arrange::Take& t) {
    for (const arrange::Take& o : m_arrange.takes()) if (o.file == t.file) return o.id;
    return m_arrange.addTake(t);
}

bool Engine::listen(int id, QString& error) {
    std::string e;
    const auto wave = m_arrange.waveOf(id, e);
    if (!wave) { error = QString::fromStdString(e); return false; }
    listenTo(wave);
    return true;
}
bool Engine::listenToFile(const QString& path, QString& error) {
    std::string e;
    const auto wave = Wave::load(path.toStdString(), e);
    if (!wave) { error = QString::fromStdString(e); return false; }
    listenTo(wave);
    return true;
}
void Engine::listenTo(std::shared_ptr<const Wave> wave) {
    m_arrange.stop();
    m_preview.stop();
    m_preview.clear();
    m_preview.master().knob[Master::Glue].store(0);
    m_preview.addClip(m_preview.addTrack("", Source::File), std::move(wave), 0);
    m_preview.seek(0);
    m_preview.play();
}
void Engine::stopListening() { m_preview.stop(); }
double Engine::listenedTo() {
    const int64_t n = m_preview.length();
    if (!m_preview.playing() || n <= 0) return 0;
    if (m_preview.position() >= n || m_arrange.playing()) { m_preview.stop(); return 0; }
    return static_cast<double>(m_preview.position()) / static_cast<double>(n);
}

QJsonObject Engine::arrangeData() const {
    QJsonArray tracks;
    for (const Track& t : m_arrange.tracks()) {
        QJsonArray clips;
        for (const Clip& c : t.clips)
            clips.append(QJsonObject{{QStringLiteral("file"), QString::fromStdString(c.wave->path)}, {QStringLiteral("start"), static_cast<qint64>(c.start)},
                                     {QStringLiteral("from"), static_cast<qint64>(c.from)}, {QStringLiteral("length"), static_cast<qint64>(c.length)},
                                     {QStringLiteral("fadeIn"), static_cast<qint64>(c.fadeIn)}, {QStringLiteral("fadeOut"), static_cast<qint64>(c.fadeOut)},
                                     {QStringLiteral("gain"), std::round(c.gainDb * 100.0) / 100.0}});
        QJsonObject knobs;
        for (int k = 0; k < Strip::KnobCount; ++k) knobs.insert(QString::fromLatin1(Strip::kKeys[k]), std::round(t.strip->knob[k].load() * 100.0) / 100.0);
        // The effects, then the knobs that move by themselves: those of the strip by name, those of an effect by its rank.
        QJsonArray fx, curves;
        for (const arrange::Fx& f : t.fx) {
            const rig::Spec& s = f.block->spec();
            QJsonObject values;
            for (size_t i = 0; i < s.params.size(); ++i) values.insert(QString::fromLatin1(s.params[i].key), std::round(f.block->value(i) * 1000.0) / 1000.0);
            QJsonObject b{{QStringLiteral("id"), QString::fromLatin1(s.id)}, {QStringLiteral("knobs"), values}};
            if (f.block->bypass.load()) b.insert(QStringLiteral("off"), true);
            if (!f.block->file().empty()) b.insert(QStringLiteral("file"), QString::fromStdString(f.block->file()));
            fx.append(b);
        }
        for (const arrange::Curve& c : t.curves) {
            QJsonArray points;
            for (const arrange::Point& p : c.points) points.append(QJsonArray{static_cast<qint64>(p.at), std::round(p.value * 1000.0) / 1000.0});
            QJsonObject k{{QStringLiteral("points"), points}};
            if (c.fx == 0) k.insert(QStringLiteral("knob"), QString::fromLatin1(Strip::kKeys[c.param]));
            for (size_t i = 0; i < t.fx.size(); ++i) if (t.fx[i].id == c.fx) {
                k.insert(QStringLiteral("fx"), static_cast<int>(i));
                k.insert(QStringLiteral("knob"), QString::fromLatin1(t.fx[i].block->spec().params[static_cast<size_t>(c.param)].key));
            }
            curves.append(k);
        }
        int into = -1;
        for (size_t i = 0; i < m_arrange.tracks().size(); ++i) if (t.into && m_arrange.tracks()[i].id == t.into) into = static_cast<int>(i);
        tracks.append(QJsonObject{{QStringLiteral("fx"), fx}, {QStringLiteral("curves"), curves}, {QStringLiteral("group"), into}, {QStringLiteral("name"), QString::fromStdString(t.name)}, {QStringLiteral("source"), QString::fromLatin1(kSources[static_cast<int>(t.source)])},
                                  {QStringLiteral("knobs"), knobs}, {QStringLiteral("mute"), t.strip->mute.load()}, {QStringLiteral("solo"), t.strip->solo.load()},
                                  {QStringLiteral("clips"), clips}});
    }
    QJsonArray takes;
    for (const arrange::Take& t : m_arrange.takes()) {
        int track = -1;
        for (size_t i = 0; i < m_arrange.tracks().size(); ++i) if (m_arrange.tracks()[i].id == t.track) track = static_cast<int>(i);
        QJsonObject k{{QStringLiteral("file"), QString::fromStdString(t.file)}, {QStringLiteral("source"), QString::fromLatin1(kSources[static_cast<int>(t.source)])}, {QStringLiteral("number"), t.number},
                      {QStringLiteral("name"), QString::fromStdString(t.name)}, {QStringLiteral("frames"), static_cast<qint64>(t.frames)}, {QStringLiteral("track"), track}, {QStringLiteral("star"), t.star}};
        if (t.at != arrange::Take::kNowhere) k.insert(QStringLiteral("at"), static_cast<qint64>(t.at));
        takes.append(k);
    }
    QJsonObject master;
    for (int k = 0; k < Master::KnobCount; ++k) master.insert(QString::fromLatin1(Master::kKeys[k]), std::round(m_arrange.master().knob[k].load() * 100.0) / 100.0);
    return {{QStringLiteral("tracks"), tracks}, {QStringLiteral("takes"), takes}, {QStringLiteral("part"), QJsonArray{static_cast<qint64>(m_arrange.partFrom()), static_cast<qint64>(m_arrange.partTo())}},
            {QStringLiteral("master"), master}, {QStringLiteral("tempo"), m_arrange.bpm()}, {QStringLiteral("beats"), m_arrange.beats()}};
}

void Engine::loadArrange(const QJsonObject& o) {
    m_arrange.clear();
    ++m_project;
    m_jobs.clear();
    m_lastTakeId = 0;
    std::vector<int> ids;
    std::map<QString, std::shared_ptr<const Wave>> waves;
    QStringList missing;
    for (const QJsonValue& v : o.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject t = v.toObject();
        int source = 4;
        for (int i = 0; i < arrange::kSourceCount; ++i) if (t.value(QStringLiteral("source")).toString() == QLatin1String(kSources[i])) source = i;
        const int id = m_arrange.addTrack(t.value(QStringLiteral("name")).toString().toStdString(), static_cast<Source>(source));
        ids.push_back(id);
        const auto strip = m_arrange.tracks().back().strip;
        const QJsonObject knobs = t.value(QStringLiteral("knobs")).toObject();
        for (int k = 0; k < Strip::KnobCount; ++k)
            strip->knob[k].store(std::clamp(static_cast<float>(knobs.value(QString::fromLatin1(Strip::kKeys[k])).toDouble()), Strip::kMin[k], Strip::kMax[k]));
        strip->mute.store(t.value(QStringLiteral("mute")).toBool());
        strip->solo.store(t.value(QStringLiteral("solo")).toBool());
        for (const QJsonValue& w : t.value(QStringLiteral("clips")).toArray()) {
            const QJsonObject c = w.toObject();
            const QString file = c.value(QStringLiteral("file")).toString();
            auto& wave = waves[file];
            if (!wave) {
                std::string error;
                wave = Wave::load(file.toStdString(), error);
                // Moved with the project, or recorded on another computer: looked for among the recordings.
                if (!wave) wave = Wave::load(QDir(recordingsFolder()).filePath(QFileInfo(file).fileName()).toStdString(), error);
                if (!wave) { if (!missing.contains(file)) missing << file; continue; }
            }
            Clip n;
            n.id = m_arrange.addClip(id, wave, c.value(QStringLiteral("start")).toInteger());
            n.wave = wave;
            n.start = c.value(QStringLiteral("start")).toInteger();
            n.from = c.value(QStringLiteral("from")).toInteger();
            n.length = c.value(QStringLiteral("length")).toInteger();
            n.fadeIn = c.value(QStringLiteral("fadeIn")).toInteger();
            n.fadeOut = c.value(QStringLiteral("fadeOut")).toInteger();
            n.gainDb = std::clamp(static_cast<float>(c.value(QStringLiteral("gain")).toDouble()), -60.0f, 24.0f);
            m_arrange.setClip(id, n);
        }
        std::vector<int> effects;          // 0: unknown here (a later version, perhaps)
        for (const QJsonValue& w : t.value(QStringLiteral("fx")).toArray()) {
            const QJsonObject b = w.toObject();
            const int k = m_arrange.addFx(id, b.value(QStringLiteral("id")).toString().toStdString());
            effects.push_back(k);
            if (!k) continue;
            const QJsonObject values = b.value(QStringLiteral("knobs")).toObject();
            const rig::Block& block = *m_arrange.tracks().back().fx.back().block;
            for (auto i = values.begin(); i != values.end(); ++i)
                if (const int p = block.indexOf(i.key().toStdString()); p >= 0) m_arrange.setKnob(id, k, p, static_cast<float>(i.value().toDouble()));
            m_arrange.tracks().back().fx.back().block->bypass.store(b.value(QStringLiteral("off")).toBool());
            const QString file = b.value(QStringLiteral("file")).toString();
            std::string error;
            if (!file.isEmpty() && !m_arrange.loadFx(id, k, file.toStdString(), error) && !missing.contains(file)) missing << file;
        }
        for (const QJsonValue& w : t.value(QStringLiteral("curves")).toArray()) {
            const QJsonObject k = w.toObject();
            arrange::Curve c;
            c.param = -1;
            const std::string key = k.value(QStringLiteral("knob")).toString().toStdString();
            if (k.contains(QStringLiteral("fx"))) {
                const int i = k.value(QStringLiteral("fx")).toInt(-1);
                if (i < 0 || i >= static_cast<int>(effects.size()) || !effects[static_cast<size_t>(i)]) continue;
                c.fx = effects[static_cast<size_t>(i)];
                for (const arrange::Fx& f : m_arrange.tracks().back().fx) if (f.id == c.fx) c.param = f.block->indexOf(key);
            } else for (int i = 0; i < Strip::KnobCount; ++i) if (key == Strip::kKeys[i]) c.param = i;
            for (const QJsonValue& q : k.value(QStringLiteral("points")).toArray()) c.points.push_back({q.toArray().at(0).toInteger(), static_cast<float>(q.toArray().at(1).toDouble())});
            if (c.param >= 0) m_arrange.setCurve(id, c);
        }
    }
    {   // The groups, once every track is there.
        const QJsonArray tracks = o.value(QStringLiteral("tracks")).toArray();
        for (qsizetype i = 0; i < tracks.size(); ++i) {
            const int g = tracks[i].toObject().value(QStringLiteral("group")).toInt(-1);
            if (g >= 0 && g < static_cast<int>(ids.size())) m_arrange.setGroup(ids[static_cast<size_t>(i)], ids[static_cast<size_t>(g)]);
        }
    }
    if (o.contains(QStringLiteral("takes")))
        for (const QJsonValue& v : o.value(QStringLiteral("takes")).toArray()) {
            const QJsonObject k = v.toObject();
            arrange::Take t;
            for (int i = 0; i < 5; ++i) if (k.value(QStringLiteral("source")).toString() == QLatin1String(kSources[i])) t.source = static_cast<Source>(i);
            QString file = k.value(QStringLiteral("file")).toString();
            const auto known = waves.find(file);
            if (known == waves.end() || !known->second) {
                const QString near = QDir(recordingsFolder()).filePath(QFileInfo(file).fileName());
                if (!QFileInfo::exists(file) && QFileInfo::exists(near)) file = near;
            }
            t.file = known != waves.end() && known->second ? known->second->path : file.toStdString();
            t.number = std::max(1, k.value(QStringLiteral("number")).toInt(1));
            t.name = k.value(QStringLiteral("name")).toString().toStdString();
            t.frames = std::max<qint64>(0, k.value(QStringLiteral("frames")).toInteger());
            const int track = k.value(QStringLiteral("track")).toInt(-1);
            if (track >= 0 && track < static_cast<int>(ids.size())) t.track = ids[static_cast<size_t>(track)];
            t.star = k.value(QStringLiteral("star")).toBool();
            if (k.contains(QStringLiteral("at"))) t.at = k.value(QStringLiteral("at")).toInteger();
            m_arrange.addTake(t, known != waves.end() ? known->second : nullptr);
        }
    else   // before beta 0.5: what the tracks have
        for (const Track& t : m_arrange.tracks()) for (const Clip& c : t.clips) if (t.source != Source::File && !m_arrange.takeOf(c)) {
            arrange::Take k;
            k.source = t.source;
            k.file = c.wave->path;
            k.at = c.start - c.from;
            k.track = t.id;
            m_arrange.addTake(k, c.wave);
        }
    const QJsonArray part = o.value(QStringLiteral("part")).toArray();
    if (part.size() == 2) m_arrange.setPart(std::max<qint64>(0, part[0].toInteger()), std::max<qint64>(0, part[1].toInteger()));
    const QJsonObject master = o.value(QStringLiteral("master")).toObject();
    for (int k = 0; k < Master::KnobCount; ++k)
        m_arrange.master().knob[k].store(std::clamp(static_cast<float>(master.value(QString::fromLatin1(Master::kKeys[k])).toDouble(Master::kDefault[k])), Master::kMin[k], Master::kMax[k]));
    m_arrange.setClick(m_arrange.click(), o.value(QStringLiteral("tempo")).toDouble(100), std::clamp(o.value(QStringLiteral("beats")).toInt(4), 1, 12));
    emit arrangementChanged();
    if (!missing.isEmpty()) emit arrangementProblem(QStringLiteral("not found: ") + missing.join(QStringLiteral(", ")));
}

// ---------------------------------------------------------------- the loop of the instruments

static QByteArray stamp() { return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")).toUtf8(); }
static float highest(const std::vector<float>& x) { float p = 0; for (float v : x) p = std::max(p, std::fabs(v)); return p; }

void Engine::recordAudioLoop(const QString& name) {
    const int live = m_rigLive.load();
    if (live < 0) return;
    // There and back through the card, and what the rig holds back.
    m_loopLate.store(roundTrip() + m_rigs[static_cast<size_t>(live)].latency());
    auto g = m_audioLoop.grid();
    g.bpm = m_arrange.bpm();
    g.beats = m_arrange.beats();
    m_audioLoop.setGrid(g);
    static const Source sources[] = {Source::Guitar, Source::Bass, Source::Voice};
    m_audioLoop.record(sources[live], name.toStdString());
}

bool Engine::audioLoopToArrangement(int turns, QString& error) {
    m_audioLoop.finish();
    if (m_audioLoop.length() <= 0 || m_audioLoop.busy()) { error = QStringLiteral("the loop is still being recorded"); return false; }
    QDir().mkpath(recordingsFolder());
    const QString when = QString::fromUtf8(stamp());
    m_arrange.remember();
    const int64_t at = m_arrange.position();
    int n = 0;
    for (const auto& l : m_audioLoop.layers()) {
        ++n;
        if (l.sound->mute.load()) continue;
        std::vector<float> x = m_audioLoop.render(l, turns);
        const float peak = highest(x), k = peak > .999f ? .999f / peak : 1.0f;
        if (k < 1) for (float& v : x) v *= k;
        const QString path = QDir(recordingsFolder()).filePath(QStringLiteral("%1 loop %2 %3.flac").arg(when).arg(n).arg(QString::fromLatin1(kSources[static_cast<int>(l.source)])));
        std::string e;
        if (!arrange::saveStereo(path.toStdString(), x, e)) { error = QString::fromStdString(e); emit arrangementChanged(); return false; }
        const int track = m_arrange.addTrack(l.name + " " + std::to_string(n), l.source);
        const float volume = l.sound->volume.load() / k;
        m_arrange.tracks().back().strip->knob[Strip::Volume].store(std::clamp(20 * std::log10(volume + 1e-6f), Strip::kMin[Strip::Volume], Strip::kMax[Strip::Volume]));
        const auto wave = Wave::make(x, 2, path.toStdString());
        m_arrange.addClip(track, wave, at);
        arrange::Take t;
        t.source = l.source;
        t.file = wave->path;
        t.at = at;
        t.track = track;
        m_arrange.addTake(t, wave);
    }
    emit arrangementChanged();
    return true;
}

QJsonObject Engine::audioLoopData() const {
    const int64_t n = m_audioLoop.length();
    QJsonArray layers;
    const auto state = m_audioLoop.state();
    const bool writing = m_audioLoop.busy() || state == arrange::AudioLoop::State::Overdub;
    for (const auto& l : std::vector<arrange::AudioLoop::Layer>(m_audioLoop.layers())) {
        if (n <= 0) break;
        QString file = QString::fromStdString(l.file);
        float scale = l.scale;
        if (file.isEmpty()) {
            if (writing && l.id == m_audioLoop.layers().back().id) continue;   // not finished: the next time
            std::vector<float> x = m_audioLoop.render(l, 1);
            const float peak = highest(x);
            scale = peak > .999f ? peak / .999f : 1.0f;
            if (scale > 1) for (float& v : x) v /= scale;
            const QString folder = QDir(recordingsFolder()).filePath(QStringLiteral("loops"));
            QDir().mkpath(folder);
            const QString base = QString::fromUtf8(stamp()) + QLatin1Char(' ') + QString::fromLatin1(kSources[static_cast<int>(l.source)]);
            file = QDir(folder).filePath(base + QStringLiteral(".flac"));
            for (int k = 2; QFileInfo::exists(file); ++k) file = QDir(folder).filePath(base + QStringLiteral(" %1.flac").arg(k));
            std::string e;
            if (!arrange::saveStereo(file.toStdString(), x, e)) continue;
            m_audioLoop.setFile(l.id, file.toStdString(), scale);
        }
        layers.append(QJsonObject{{QStringLiteral("file"), file}, {QStringLiteral("scale"), static_cast<double>(scale)}, {QStringLiteral("name"), QString::fromStdString(l.name)},
                                  {QStringLiteral("source"), QString::fromLatin1(kSources[static_cast<int>(l.source)])},
                                  {QStringLiteral("volume"), std::round(l.sound->volume.load() * 1000.0) / 1000.0}, {QStringLiteral("mute"), l.sound->mute.load()}});
    }
    if (layers.isEmpty()) return {};
    return {{QStringLiteral("length"), static_cast<qint64>(n)}, {QStringLiteral("layers"), layers}};
}

void Engine::loadAudioLoop(const QJsonObject& o) {
    m_audioLoop.clear();
    const int64_t n = o.value(QStringLiteral("length")).toInteger();
    if (n <= 0 || n > arrange::AudioLoop::kLongest + arrange::kRate) return;
    std::vector<arrange::AudioLoop::Layer> layers;
    QStringList missing;
    for (const QJsonValue& v : o.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject d = v.toObject();
        const QString file = d.value(QStringLiteral("file")).toString();
        std::string error;
        auto wave = Wave::load(file.toStdString(), error);
        if (!wave) wave = Wave::load(QDir(recordingsFolder()).filePath(QStringLiteral("loops/") + QFileInfo(file).fileName()).toStdString(), error);
        if (!wave) { missing << file; continue; }
        arrange::AudioLoop::Layer l;
        for (int i = 0; i < 3; ++i) if (d.value(QStringLiteral("source")).toString() == QLatin1String(kSources[i])) l.source = static_cast<Source>(i);
        l.name = d.value(QStringLiteral("name")).toString().toStdString();
        l.file = file.toStdString();
        l.scale = std::clamp(static_cast<float>(d.value(QStringLiteral("scale")).toDouble(1)), 0.0f, 100.0f);
        l.sound = std::make_shared<arrange::AudioLoop::Sound>(n);
        if (!l.sound->room) return;
        for (int64_t i = 0; i < std::min(n, wave->frames); ++i) {
            const float a = wave->at(i, 0) * l.scale, b = wave->at(i, 1) * l.scale;
            l.sound->data[static_cast<size_t>(2 * i)] = a;
            l.sound->data[static_cast<size_t>(2 * i + 1)] = b;
            auto& p = l.sound->peaks[static_cast<size_t>(i / arrange::AudioLoop::kPeak)];
            p.store(std::max({p.load(), std::fabs(a), std::fabs(b)}));
        }
        l.sound->volume.store(std::clamp(static_cast<float>(d.value(QStringLiteral("volume")).toDouble(1)), 0.0f, 2.0f));
        l.sound->mute.store(d.value(QStringLiteral("mute")).toBool());
        layers.push_back(std::move(l));
    }
    m_audioLoop.restore(n, std::move(layers));
    if (!missing.isEmpty()) emit arrangementProblem(QStringLiteral("not found: ") + missing.join(QStringLiteral(", ")));
}

} // namespace rt::audio
