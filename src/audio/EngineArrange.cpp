// SPDX-License-Identifier: GPL-3.0-or-later
// The arrangement seen by the engine: what the instruments send to it, and its place in projects.
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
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

static const char* const kSources[] = {"guitar", "bass", "voice", "keys", "file"};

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

bool Engine::correctPitch(int track, int clip, const rig::PitchCorrector::Settings& settings, QString& error) {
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
        emit arrangementChanged();
        return true;
    }
    error = QStringLiteral("no clip");
    return false;
}

void Engine::takeToArrangement(const Performance& p, uint64_t skip, const QString& name) {
    if (m_rendering || p.empty()) return;
    if (m_renderer.joinable()) m_renderer.join();
    QDir().mkpath(recordingsFolder());
    const QString path = QDir(recordingsFolder()).filePath(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")) + QStringLiteral(" keys.flac"));
    ExportOptions o;
    o.format = ExportOptions::Flac;
    o.rate = arrange::kRate;
    o.bits = 24;
    o.skip = skip;
    o.tail = skip == 0;   // a loop is cut on its bar, to be repeated
    const std::u8string u8 = [&] { const QByteArray b = path.toUtf8(); return std::u8string(b.begin(), b.end()); }();
    o.path = std::filesystem::path(u8);
    std::vector<std::string> banks;
    for (const QString& b : bankPaths()) banks.push_back(QFile::encodeName(b).toStdString());
    const qint64 at = m_arrange.position();
    m_rendering = true;
    emit arrangementChanged();
    m_renderer = std::thread([this, p, o, banks, path, name, at] {
        std::string error;
        const bool ok = Exporter::write(p, banks, o, nullptr, &m_renderCancel, error);
        if (m_renderCancel.load()) return;   // the engine is going away
        QMetaObject::invokeMethod(this, [this, ok, error, path, name, at] {
            m_rendering = false;
            QString e = QString::fromStdString(error);
            if (!ok || !addFile(path, Source::Keys, name, at, e)) emit arrangementProblem(e);
            emit arrangementChanged();
        }, Qt::QueuedConnection);
    });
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
        tracks.append(QJsonObject{{QStringLiteral("name"), QString::fromStdString(t.name)}, {QStringLiteral("source"), QString::fromLatin1(kSources[static_cast<int>(t.source)])},
                                  {QStringLiteral("knobs"), knobs}, {QStringLiteral("mute"), t.strip->mute.load()}, {QStringLiteral("solo"), t.strip->solo.load()},
                                  {QStringLiteral("clips"), clips}});
    }
    QJsonObject master;
    for (int k = 0; k < Master::KnobCount; ++k) master.insert(QString::fromLatin1(Master::kKeys[k]), std::round(m_arrange.master().knob[k].load() * 100.0) / 100.0);
    return {{QStringLiteral("tracks"), tracks}, {QStringLiteral("master"), master}, {QStringLiteral("tempo"), m_arrange.bpm()}, {QStringLiteral("beats"), m_arrange.beats()}};
}

void Engine::loadArrange(const QJsonObject& o) {
    m_arrange.clear();
    std::map<QString, std::shared_ptr<const Wave>> waves;
    QStringList missing;
    for (const QJsonValue& v : o.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject t = v.toObject();
        int source = 4;
        for (int i = 0; i < 5; ++i) if (t.value(QStringLiteral("source")).toString() == QLatin1String(kSources[i])) source = i;
        const int id = m_arrange.addTrack(t.value(QStringLiteral("name")).toString().toStdString(), static_cast<Source>(source));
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
    }
    const QJsonObject master = o.value(QStringLiteral("master")).toObject();
    for (int k = 0; k < Master::KnobCount; ++k)
        m_arrange.master().knob[k].store(std::clamp(static_cast<float>(master.value(QString::fromLatin1(Master::kKeys[k])).toDouble(Master::kDefault[k])), Master::kMin[k], Master::kMax[k]));
    m_arrange.setClick(m_arrange.click(), o.value(QStringLiteral("tempo")).toDouble(100), std::clamp(o.value(QStringLiteral("beats")).toInt(4), 1, 12));
    emit arrangementChanged();
    if (!missing.isEmpty()) emit arrangementProblem(QStringLiteral("not found: ") + missing.join(QStringLiteral(", ")));
}

} // namespace rt::audio
