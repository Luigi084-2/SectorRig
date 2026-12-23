// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/AlbumStudio.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonValue>
#include <QMetaObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "arrange/AlbumFiles.h"

namespace rt::audio {

using arrange::Album;
using arrange::Mastered;
using arrange::Song;
using arrange::Wave;

// ---------------------------------------------------------------- effects as JSON

QJsonArray fxData(const arrange::Track& t) {
    QJsonArray fx;
    for (const arrange::Fx& f : t.fx) {
        const rig::Spec& s = f.block->spec();
        QJsonObject values;
        for (size_t i = 0; i < s.params.size(); ++i) values.insert(QString::fromLatin1(s.params[i].key), std::round(f.block->value(i) * 1000.0) / 1000.0);
        QJsonObject b{{QStringLiteral("id"), QString::fromLatin1(s.id)}, {QStringLiteral("knobs"), values}};
        if (f.block->bypass.load()) b.insert(QStringLiteral("off"), true);
        if (!f.block->file().empty()) b.insert(QStringLiteral("file"), QString::fromStdString(f.block->file()));
        fx.append(b);
    }
    return fx;
}

std::vector<int> loadFx(arrange::Arrange& a, int track, const QJsonArray& fx, QStringList& missing) {
    std::vector<int> ids;
    for (const QJsonValue& w : fx) {
        const QJsonObject b = w.toObject();
        const int id = a.addFx(track, b.value(QStringLiteral("id")).toString().toStdString());
        ids.push_back(id);
        std::shared_ptr<rig::Block> block;
        for (const arrange::Track& t : a.tracks()) if (t.id == track) for (const arrange::Fx& f : t.fx) if (id && f.id == id) block = f.block;
        if (!block) continue;
        const QJsonObject values = b.value(QStringLiteral("knobs")).toObject();
        for (auto i = values.begin(); i != values.end(); ++i)
            if (const int p = block->indexOf(i.key().toStdString()); p >= 0) a.setKnob(track, id, p, static_cast<float>(i.value().toDouble()));
        block->bypass.store(b.value(QStringLiteral("off")).toBool());
        const QString file = b.value(QStringLiteral("file")).toString();
        std::string error;
        if (!file.isEmpty() && !a.loadFx(track, id, file.toStdString(), error) && !missing.contains(file)) missing << file;
    }
    return ids;
}

// ---------------------------------------------------------------- the album

AlbumStudio::AlbumStudio(QObject* parent) : QObject(parent) {
    m_other.master().knob[arrange::Master::Glue].store(0);
    m_soon.setSingleShot(true);
    m_soon.setInterval(450);
    connect(&m_soon, &QTimer::timeout, this, &AlbumStudio::measure);
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(800);
    connect(&m_saveSoon, &QTimer::timeout, this, &AlbumStudio::save);
}
AlbumStudio::~AlbumStudio() {
    m_quit.store(true);
    m_cancel.store(true);
    if (m_reader.joinable()) m_reader.join();
    if (m_meter.joinable()) m_meter.join();
    if (m_saveSoon.isActive()) save();
}

QString AlbumStudio::folder() {
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty()) music = QDir::homePath();
    return QDir(music).filePath(QStringLiteral("SectorRig/Albums"));
}

bool AlbumStudio::prepare(const QString& path, const QString& into, Song& s, std::string& error) {
    auto wave = arrange::openMapped(path.toStdString(), error);
    if (!wave) {
        const auto read = Wave::load(path.toStdString(), error);
        if (!read || read->frames < 1) return false;
        QDir().mkpath(into);
        const QString base = QFileInfo(path).completeBaseName();
        QString to = QDir(into).filePath(base + QStringLiteral(".wav"));
        for (int k = 2; QFileInfo::exists(to); ++k) to = QDir(into).filePath(QStringLiteral("%1 (%2).wav").arg(base).arg(k));
        arrange::SoundWriter w;
        if (!w.open(to.toStdString(), arrange::FileKind::Wav24, arrange::kRate, error)) return false;
        std::vector<float> b(2 * 8192);
        for (int64_t at = 0; at < read->frames; at += 8192) {
            const int n = static_cast<int>(std::min<int64_t>(8192, read->frames - at));
            for (int i = 0; i < n; ++i) { b[static_cast<size_t>(2 * i)] = read->at(at + i, 0); b[static_cast<size_t>(2 * i + 1)] = read->at(at + i, 1); }
            if (!w.write(b.data(), n)) { error = "the disk is full"; return false; }
        }
        if (!w.close(error)) return false;
        wave = arrange::openMapped(to.toStdString(), error);
        if (!wave) return false;
    }
    s.wave = wave;
    s.lufs = arrange::loudnessOf(*wave);
    s.spectrum = arrange::spectrum(*wave, s.lufs);
    return true;
}

void AlbumStudio::touched(bool sound) {
    if (sound) m_album.changed();
    if (toMeasure()) m_soon.start();
    levelReference();
    if (m_file.isEmpty() && !m_album.songs().empty() && !m_opening) {
        const QString base = QDir(folder()).filePath(QStringLiteral("Album %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd"))));
        m_file = base + QStringLiteral(".srigalbum");
        for (int k = 2; QFileInfo::exists(m_file); ++k) m_file = QStringLiteral("%1 (%2).srigalbum").arg(base).arg(k);
        QSettings().setValue(QStringLiteral("album/file"), m_file);
    }
    if (!m_file.isEmpty() && !m_opening) m_saveSoon.start();
    emit changed();
}

int AlbumStudio::toMeasure() const {
    int n = 0;
    for (const Song& s : m_album.songs()) n += !s.measured;
    return n;
}

// Each song through the chain and the limiter, two at a time, away from the interface. Begun again when anything changes.
void AlbumStudio::measure() {
    if (m_metering.load() && m_metered == m_album.state() && !m_cancel.load()) return;      // these very ones
    if (m_metering.load()) { m_cancel.store(true); m_soon.start(60); return; }
    if (m_meter.joinable()) m_meter.join();
    std::vector<std::pair<int, int>> todo;                 // rank, id
    for (int i = 0; i < static_cast<int>(m_album.songs().size()); ++i) if (!m_album.songs()[static_cast<size_t>(i)].measured) todo.push_back({i, m_album.songs()[static_cast<size_t>(i)].id});
    if (todo.empty()) return;
    const int64_t here = position();                       // the one being heard first
    std::stable_sort(todo.begin(), todo.end(), [&](const auto& a, const auto& b) { const int h = m_album.at(here); return std::abs(a.first - h) < std::abs(b.first - h); });
    m_cancel.store(false);
    m_metering.store(true);
    const auto job = std::make_shared<const Mastered>(m_album);
    const int state = m_metered = m_album.state();
    m_meter = std::thread([this, todo, job, state] {
        std::atomic<size_t> next{0};
        const auto run = [&] {
            for (size_t k; (k = next.fetch_add(1)) < todo.size() && !m_cancel.load();) {
                const auto m = job->measure(todo[k].first, &m_cancel);
                if (m.ok) QMetaObject::invokeMethod(this, [this, m, state, id = todo[k].second] {
                    if (state != m_album.state()) return;
                    const Song* s = m_album.song(id);
                    if (!s) return;
                    Song n = *s;
                    n.measured = n.known = true;
                    n.gain = m.gain;
                    n.aim = m.aim;
                    n.masterLufs = m.lufs;
                    n.peak = m.peak;
                    n.limited = m.limited;
                    m_album.change(n);
                    if (!m_file.isEmpty()) m_saveSoon.start();
                    emit measured();
                }, Qt::QueuedConnection);
            }
        };
        std::thread second;
        if (todo.size() > 1 && std::thread::hardware_concurrency() > 3) second = std::thread(run);
        run();
        if (second.joinable()) second.join();
        m_metering.store(false);
    });
}

// ---------------------------------------------------------------- what is heard

void AlbumStudio::setHear(Hear h) {
    if (h == Hear::Reference && !hasReference()) return;
    const bool on = playing();
    if (on) { m_album.desk().stop(); m_other.stop(); }
    m_hear = h;
    if (h != Hear::Reference) m_album.setBare(h == Hear::Before);
    levelReference();
    if (on) play();
    emit changed();
}
bool AlbumStudio::playing() const { return m_album.desk().playing() || m_other.playing(); }
void AlbumStudio::play() {
    auto& a = m_hear == Hear::Reference ? m_other : m_album.desk();
    if (a.length() == 0) return;
    if (a.position() >= a.length()) a.seek(0);
    emit aboutToPlay();
    tick();
    a.play();
}
void AlbumStudio::stop() { m_album.desk().stop(); m_other.stop(); }
void AlbumStudio::seek(int64_t f) { if (m_hear == Hear::Reference) setHear(Hear::Master); m_album.desk().seek(std::clamp<int64_t>(f, 0, m_album.length())); tick(); }

void AlbumStudio::tick() {
    auto& desk = m_album.desk();
    if (m_hear == Hear::Reference) {
        if (m_other.position() >= m_other.length()) m_other.stop();
        if (m_reference.wave) arrange::readAhead(*m_reference.wave, m_other.position(), 3 * arrange::kRate);
        return;
    }
    const int64_t at = desk.position();
    if (desk.playing() && at >= m_album.length() + arrange::kRate / 2) desk.stop();
    for (int i = 0; i < static_cast<int>(m_album.songs().size()); ++i)
        if (m_album.start(i) < at + 3 * arrange::kRate && m_album.end(i) > at) arrange::readAhead(*m_album.songs()[static_cast<size_t>(i)].wave, at - m_album.start(i), 3 * arrange::kRate);
}

void AlbumStudio::render(float* out, unsigned frames, float* aside) {
    const bool on = m_album.desk().playing() || m_other.playing();
    m_heard.store(on, std::memory_order_relaxed);
    if (!on && m_tail <= 0) return;
    m_tail = on ? 9600 : m_tail - static_cast<int>(frames);
    for (arrange::Arrange* a : {&m_album.desk(), &m_other}) {
        a->render(aside, frames);
        for (unsigned i = 0; i < 2 * frames; ++i) out[i] += aside[i];
    }
}

// As loud as the song it is compared with.
void AlbumStudio::levelReference() {
    if (!m_reference.wave || m_other.tracks().empty() || m_other.tracks()[0].clips.empty()) return;
    const int i = m_album.at(m_album.desk().position());
    arrange::Clip c = m_other.tracks()[0].clips[0];
    const auto g = static_cast<float>((i < 0 ? m_album.target() : m_album.wanted(i)) - m_reference.lufs);
    if (std::fabs(c.gainDb - g) < .01f) return;
    c.gainDb = g;
    m_other.setClip(m_other.tracks()[0].id, c);
}
void AlbumStudio::setReference(const Song& s) {
    m_other.stop();
    m_other.clear();
    m_other.master().knob[arrange::Master::Glue].store(0);
    m_reference = s;
    m_other.addClip(m_other.addTrack("reference", arrange::Source::File), s.wave, 0);
    m_other.seek(s.wave->frames / 4);                      // past the quiet beginning
    touched();
}
void AlbumStudio::removeReference() {
    if (m_hear == Hear::Reference) setHear(Hear::Master);
    m_other.clear();
    m_reference = {};
    touched();
}

// ---------------------------------------------------------------- its file

namespace {
QString stampOf(const QString& path) { const QFileInfo f(path); return QStringLiteral("%1 %2").arg(f.size()).arg(f.lastModified().toSecsSinceEpoch()); }
double tidy(double v) { return std::round(v * 1000) / 1000; }
}

QJsonObject AlbumStudio::data() const {
    QJsonArray songs;
    for (const Song& s : m_album.songs()) {
        const QString path = QString::fromStdString(s.wave->path);
        QJsonObject o{{QStringLiteral("file"), path}, {QStringLiteral("stamp"), stampOf(path)}, {QStringLiteral("title"), QString::fromStdString(s.title)}, {QStringLiteral("gap"), tidy(s.gap)},
                      {QStringLiteral("level"), tidy(s.offset)}, {QStringLiteral("lufs"), tidy(s.lufs)}, {QStringLiteral("fadeIn"), static_cast<qint64>(s.fadeIn)}, {QStringLiteral("fadeOut"), static_cast<qint64>(s.fadeOut)}};
        if (!s.artist.empty()) o.insert(QStringLiteral("artist"), QString::fromStdString(s.artist));
        if (!s.isrc.empty()) o.insert(QStringLiteral("isrc"), QString::fromStdString(s.isrc));
        if (!s.project.empty()) o.insert(QStringLiteral("project"), QString::fromStdString(s.project));
        if (s.measured) o.insert(QStringLiteral("master"), QJsonArray{tidy(s.gain), tidy(s.aim), tidy(s.masterLufs), tidy(s.peak), tidy(s.limited)});
        songs.append(o);
    }
    for (const QJsonObject& o : m_lost) songs.append(o);
    QJsonObject o{{QStringLiteral("app"), QStringLiteral("SectorRig")}, {QStringLiteral("kind"), QStringLiteral("album")}, {QStringLiteral("version"), 1}, {QStringLiteral("songs"), songs},
                  {QStringLiteral("title"), QString::fromStdString(m_album.title)}, {QStringLiteral("artist"), QString::fromStdString(m_album.artist)}, {QStringLiteral("year"), QString::fromStdString(m_album.year)},
                  {QStringLiteral("genre"), QString::fromStdString(m_album.genre)}, {QStringLiteral("cover"), QString::fromStdString(m_album.cover)},
                  {QStringLiteral("loudness"), tidy(m_album.target())}, {QStringLiteral("keep"), tidy(m_album.keep())}, {QStringLiteral("ceiling"), tidy(m_album.ceiling())},
                  {QStringLiteral("fx"), fxData(m_album.desk().tracks().front())}};
    if (m_reference.wave) o.insert(QStringLiteral("reference"), QString::fromStdString(m_reference.wave->path));
    return o;
}

void AlbumStudio::save() {
    m_saveSoon.stop();
    if (m_opening || m_file.isEmpty()) return;
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(data()).toJson(QJsonDocument::Compact));
    f.commit();
}
bool AlbumStudio::saveAs(const QString& path, QString& error) {
    finishOpening();
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(data()).toJson(QJsonDocument::Compact)) < 0 || !f.commit()) { error = f.errorString(); return false; }
    m_file = path;
    QSettings().setValue(QStringLiteral("album/file"), path);
    emit changed();
    return true;
}

void AlbumStudio::open() {
    if (m_tried) return;
    m_tried = true;
    const QString path = QSettings().value(QStringLiteral("album/file")).toString();
    if (!path.isEmpty() && QFileInfo::exists(path)) openFile(path);
}
void AlbumStudio::startNew() {
    m_tried = true;
    finishOpening();
    if (m_saveSoon.isActive()) save();
    stop();
    m_hear = Hear::Master;
    m_other.clear();
    m_reference = {};
    m_lost.clear();
    m_file.clear();
    QSettings().remove(QStringLiteral("album/file"));
    m_album.clear();
    QStringList none;                                      // the mastering back to nothing
    auto& desk = m_album.desk();
    while (!desk.tracks().front().fx.empty()) desk.removeFx(m_album.track(), desk.tracks().front().fx.front().id);
    for (const char* id : {"studio.eq", "studio.bands", "studio.width"}) desk.addFx(m_album.track(), id);
    m_album.setLevels(-14, .4, -1);
    emit changed();
}
void AlbumStudio::openFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { emit opened({path}); return; }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value(QStringLiteral("kind")).toString() != QStringLiteral("album")) { emit opened({path}); return; }
    startNew();
    m_file = path;
    QSettings().setValue(QStringLiteral("album/file"), path);
    read(o);
}

// The songs are looked at on another thread: their drawing takes a moment.
void AlbumStudio::read(const QJsonObject& o) {
    m_opening = true;
    m_reader = std::thread([this, o, beside = QFileInfo(m_file).absolutePath()] {
        auto found = std::make_unique<Found>();
        found->from = o;
        const auto place = [&](const QString& file) {      // moved with the album: beside it
            const QString near1 = QDir(beside).filePath(QFileInfo(file).fileName());
            return QFileInfo::exists(file) || !QFileInfo::exists(near1) ? file : near1;
        };
        for (const QJsonValue& v : o.value(QStringLiteral("songs")).toArray()) {
            if (m_quit.load()) break;
            const QJsonObject d = v.toObject();
            const auto text = [&](const char* k) { return d.value(QLatin1String(k)).toString().toStdString(); };
            const QString file = place(d.value(QStringLiteral("file")).toString());
            Song s;
            std::string error;
            s.wave = arrange::openMapped(file.toStdString(), error);
            if (!s.wave) { found->missing << file; found->lost.push_back(d); continue; }
            s.title = text("title"); s.artist = text("artist"); s.isrc = text("isrc"); s.project = text("project");
            s.gap = std::clamp(d.value(QStringLiteral("gap")).toDouble(2), -30.0, 60.0);
            s.offset = std::clamp(d.value(QStringLiteral("level")).toDouble(), -12.0, 12.0);
            s.fadeIn = std::clamp<qint64>(d.value(QStringLiteral("fadeIn")).toInteger(), 0, s.wave->frames);
            s.fadeOut = std::clamp<qint64>(d.value(QStringLiteral("fadeOut")).toInteger(), 0, s.wave->frames);
            const bool same = d.value(QStringLiteral("stamp")).toString() == stampOf(file) && d.contains(QStringLiteral("lufs"));
            s.lufs = same ? d.value(QStringLiteral("lufs")).toDouble() : arrange::loudnessOf(*s.wave);
            s.spectrum = arrange::spectrum(*s.wave, s.lufs);
            if (const QJsonArray m = d.value(QStringLiteral("master")).toArray(); same && m.size() == 5) {
                s.measured = s.known = true;
                s.gain = m.at(0).toDouble(); s.aim = m.at(1).toDouble(); s.masterLufs = m.at(2).toDouble(); s.peak = m.at(3).toDouble(); s.limited = m.at(4).toDouble();
            }
            found->songs.push_back(std::move(s));
        }
        if (const QString r = o.value(QStringLiteral("reference")).toString(); !r.isEmpty()) {
            std::string error;
            if (const auto w = arrange::openMapped(place(r).toStdString(), error)) {
                found->reference.wave = w;
                found->reference.lufs = arrange::loudnessOf(*w);
                found->reference.spectrum = arrange::spectrum(*w, found->reference.lufs);
            }
        }
        m_found = std::move(found);
        QMetaObject::invokeMethod(this, [this] { finishOpening(); }, Qt::QueuedConnection);
    });
}
void AlbumStudio::finishOpening() {
    if (!m_opening) return;
    m_reader.join();
    install();
}
void AlbumStudio::install() {
    const std::unique_ptr<Found> f = std::move(m_found);
    const QJsonObject& o = f->from;
    const auto text = [&](const char* k) { return o.value(QLatin1String(k)).toString().toStdString(); };
    QStringList missing = f->missing;
    m_album.title = text("title"); m_album.artist = text("artist"); m_album.year = text("year"); m_album.genre = text("genre"); m_album.cover = text("cover");
    if (o.contains(QStringLiteral("fx"))) {
        auto& desk = m_album.desk();
        while (!desk.tracks().front().fx.empty()) desk.removeFx(m_album.track(), desk.tracks().front().fx.front().id);
        loadFx(desk, m_album.track(), o.value(QStringLiteral("fx")).toArray(), missing);
    }
    m_album.setLevels(o.value(QStringLiteral("loudness")).toDouble(-14), o.value(QStringLiteral("keep")).toDouble(.4), o.value(QStringLiteral("ceiling")).toDouble(-1));
    m_lost = f->lost;
    std::vector<std::pair<int, const Song*>> known;
    for (const Song& s : f->songs) if (const int id = m_album.add(s); id && s.measured && f->lost.empty()) known.push_back({id, &s});
    for (const auto& [id, was] : known) { Song s = *was; s.id = id; m_album.change(s); }      // the measures still hold: nothing changed
    m_opening = false;
    if (f->reference.wave) setReference(f->reference);
    touched();
    emit opened(missing);
}

} // namespace rt::audio
