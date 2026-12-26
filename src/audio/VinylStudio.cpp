// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/VinylStudio.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QMetaObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "arrange/Album.h"
#include "arrange/AlbumFiles.h"
#include "audio/AlbumStudio.h"
#include "rig/Dsp.h"

namespace rt::audio {

using arrange::VinylTrack;
using arrange::Wave;

namespace {
QString cacheFolder() { return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("vinyl")); }
// Only what was made here: never a recording.
void forget(const QString& copy) { if (!copy.isEmpty() && QFileInfo(copy).absolutePath() == QFileInfo(cacheFolder() + QStringLiteral("/x")).absolutePath()) QFile::remove(copy); }
bool nothingToClean(const arrange::Cleaning& c) { return c.clicks == 0 && !c.rumble; }
}

VinylStudio::VinylStudio(QObject* parent) : QObject(parent), m_ring(size_t{1} << 19) {      // 5 s
    m_player.master().knob[arrange::Master::Glue].store(0);
    m_trackClean = m_player.addTrack("clean", arrange::Source::File);
    m_trackRaw = m_player.addTrack("raw", arrange::Source::File);
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(800);
    connect(&m_saveSoon, &QTimer::timeout, this, &VinylStudio::save);
    // Cleaned copies a crash left behind.
    for (const QFileInfo& f : QDir(cacheFolder()).entryInfoList({QStringLiteral("*.wav")}, QDir::Files))
        if (f.lastModified().daysTo(QDateTime::currentDateTime()) > 1) QFile::remove(f.filePath());
}
VinylStudio::~VinylStudio() {
    stopRecording();
    m_cancel.store(true);
    if (m_worker.joinable()) m_worker.join();
    if (m_saveSoon.isActive()) save();
    std::vector<QString> copies;
    for (const Side& s : m_sides) if (s.clean) copies.push_back(QString::fromStdString(s.clean->path));
    m_player.clear();
    m_onClean = m_onRaw = nullptr;
    m_sides.clear();
    for (const QString& c : copies) forget(c);
}

const VinylStudio::Side* VinylStudio::side(int id) const { for (const Side& s : m_sides) if (s.id == id) return &s; return nullptr; }
VinylStudio::Side* VinylStudio::find(int id) { for (Side& s : m_sides) if (s.id == id) return &s; return nullptr; }

void VinylStudio::setCurrent(int id) {
    if (id == m_current || !side(id)) return;
    m_player.stop();
    m_current = id;
    m_player.seek(0);
    refreshPlayer();
    emit changed();
    work();
}

QString VinylStudio::folder() {
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty()) music = QDir::homePath();
    return QDir(music).filePath(QStringLiteral("SectorRig/Vinyl"));
}

void VinylStudio::needFile() {
    if (!m_file.isEmpty()) return;
    const QString base = QDir(folder()).filePath(QStringLiteral("Disc %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd"))));
    QString dir = base;
    for (int k = 2; QFileInfo::exists(dir); ++k) dir = QStringLiteral("%1 (%2)").arg(base).arg(k);
    QDir().mkpath(dir);
    m_file = QDir(dir).filePath(QStringLiteral("disc.srigvinyl"));
    QSettings().setValue(QStringLiteral("vinyl/file"), m_file);
}

void VinylStudio::touched() {
    if (!m_sides.empty()) needFile();
    if (!m_file.isEmpty()) m_saveSoon.start();
    refreshPlayer();
    emit changed();
    work();
}
void VinylStudio::setCleaning(const arrange::Cleaning& c) {
    if (c == m_cleaning) return;
    m_cleaning = c;
    touched();
}
void VinylStudio::setFullLevel(bool on) {
    if (on == m_full) return;
    m_full = on;
    touched();
}

// From the drawing: close enough to listen. The files are measured precisely.
float VinylStudio::gainDb() const {
    if (!m_full) return 0;
    float top = 0;
    for (const Side& s : m_sides) {
        const Wave* w = s.clean ? s.clean.get() : s.wave.get();
        if (w) for (const VinylTrack& t : s.tracks)
            for (int64_t g = t.start / Wave::kPeak; g * Wave::kPeak < t.end && g < static_cast<int64_t>(w->peaks.size()); ++g) top = std::max(top, w->peaks[static_cast<size_t>(g)]);
    }
    return top < 1e-3f ? 0 : std::clamp(-1 - 20 * std::log10(top), -12.0f, 30.0f);
}

// ---------------------------------------------------------------- the songs

void VinylStudio::remember(int id) {
    if (const Side* s = side(id)) m_undo.push_back({id, s->tracks});
    if (m_undo.size() > 100) m_undo.erase(m_undo.begin());
}
void VinylStudio::undo() {
    if (m_undo.empty()) return;
    const Undo u = std::move(m_undo.back());
    m_undo.pop_back();
    if (Side* s = find(u.side)) { s->tracks = u.tracks; s->look = false; }
    touched();
}
void VinylStudio::setTracks(int id, std::vector<VinylTrack> t) {
    Side* s = find(id);
    if (!s) return;
    remember(id);
    s->tracks = std::move(t);
    touched();
}
bool VinylStudio::cut(int id, int64_t at) {
    Side* s = find(id);
    if (!s || !s->wave) return false;
    at = std::clamp<int64_t>(at, 0, s->wave->frames);
    for (size_t i = 0; i < s->tracks.size(); ++i) {
        VinylTrack& t = s->tracks[i];
        if (at < t.start + arrange::kRate || at > t.end - arrange::kRate) continue;       // a second at least
        remember(id);
        VinylTrack second{at, t.end, {}};
        t.end = at;
        s->tracks.insert(s->tracks.begin() + static_cast<std::ptrdiff_t>(i) + 1, second);
        touched();
        return true;
    }
    // Where there is no song: a new one, as far as the next.
    int64_t to = s->wave->frames;
    for (const VinylTrack& t : s->tracks) { if (t.start >= at) to = std::min(to, t.start); if (at > t.start && at < t.end) return false; }
    if (to - at < 2 * arrange::kRate) return false;
    remember(id);
    s->tracks.insert(std::find_if(s->tracks.begin(), s->tracks.end(), [&](const VinylTrack& t) { return t.start >= at; }), VinylTrack{at, to, {}});
    touched();
    return true;
}
void VinylStudio::join(int id, int i) {
    Side* s = find(id);
    if (!s || i < 0 || i + 1 >= static_cast<int>(s->tracks.size())) return;
    remember(id);
    auto& a = s->tracks[static_cast<size_t>(i)];
    const auto& b = s->tracks[static_cast<size_t>(i) + 1];
    a.end = b.end;
    if (a.title.empty()) a.title = b.title;
    s->tracks.erase(s->tracks.begin() + i + 1);
    touched();
}
void VinylStudio::removeTrack(int id, int i) {
    Side* s = find(id);
    if (!s || i < 0 || i >= static_cast<int>(s->tracks.size())) return;
    remember(id);
    s->tracks.erase(s->tracks.begin() + i);
    touched();
}
void VinylStudio::findAgain(int id, int wanted) {
    Side* s = find(id);
    if (!s) return;
    s->look = true;
    s->wanted = wanted;
    touched();
}
int VinylStudio::songs() const { size_t n = 0; for (const Side& s : m_sides) n += s.tracks.size(); return static_cast<int>(n); }
int VinylStudio::setTitles(const std::vector<std::string>& t) {
    size_t k = 0;
    for (Side& s : m_sides) for (VinylTrack& v : s.tracks) if (k < t.size()) v.title = t[k++];
    touched();
    return static_cast<int>(k);
}

// ---------------------------------------------------------------- the sides

bool VinylStudio::addFile(const QString& path) {
    if (Wave::length(path.toStdString()) < arrange::kRate) return false;
    Side s;
    s.id = m_next++;
    s.file = path;
    m_sides.push_back(s);
    m_player.stop();
    m_current = s.id;
    m_player.seek(0);
    touched();
    return true;
}
void VinylStudio::removeSide(int id) {
    const auto i = std::find_if(m_sides.begin(), m_sides.end(), [&](const Side& s) { return s.id == id; });
    if (i == m_sides.end()) return;
    const auto rank = static_cast<size_t>(i - m_sides.begin());
    m_player.stop();
    const QString copy = i->clean ? QString::fromStdString(i->clean->path) : QString();
    m_sides.erase(i);
    m_undo.erase(std::remove_if(m_undo.begin(), m_undo.end(), [&](const Undo& u) { return u.side == id; }), m_undo.end());
    if (m_current == id) m_current = m_sides.empty() ? 0 : m_sides[std::min(rank, m_sides.size() - 1)].id;
    m_player.seek(0);
    touched();
    forget(copy);
}
void VinylStudio::moveSide(int id, int delta) {
    for (int i = 0; i < static_cast<int>(m_sides.size()); ++i) if (m_sides[static_cast<size_t>(i)].id == id) {
        const int to = std::clamp(i + delta, 0, static_cast<int>(m_sides.size()) - 1);
        if (to != i) { std::swap(m_sides[static_cast<size_t>(i)], m_sides[static_cast<size_t>(to)]); touched(); }
        return;
    }
}

// ---------------------------------------------------------------- in the background

VinylStudio::Busy VinylStudio::busy(double& progress) const {
    progress = m_progress.load();
    return m_working.load() ? m_doing : Busy::No;
}

VinylStudio::Busy VinylStudio::todo(const Side& s) const {
    if (s.lost) return Busy::No;
    if (!s.wave) return Busy::Reading;
    if (s.look) return Busy::Finding;
    return !nothingToClean(m_cleaning) && (!s.clean || !(s.cleaned == m_cleaning)) ? Busy::Cleaning : Busy::No;
}
bool VinylStudio::ready() const { return std::all_of(m_sides.begin(), m_sides.end(), [this](const Side& s) { return todo(s) == Busy::No; }); }

// One thing at a time, the side shown first: its sound read, its songs found, its clicks taken out.
void VinylStudio::work() {
    if (m_working.load()) {                                // still wanted?
        const Side* s = side(m_job);
        const bool good = s && (m_doing != Busy::Cleaning || (m_jobCleaning == m_cleaning && !s->look)) && (m_doing != Busy::Finding || m_jobWanted == s->wanted);
        if (!good) m_cancel.store(true);
        return;                                            // it calls again when it is over
    }
    if (m_worker.joinable()) m_worker.join();
    const Side* s = nullptr;
    for (const Busy what : {Busy::Reading, Busy::Finding, Busy::Cleaning}) {
        if (const Side* c = side(m_current); c && todo(*c) == what) s = c;
        for (const Side& o : m_sides) if (!s && todo(o) == what) s = &o;
        if (s) break;
    }
    if (!s) return;
    m_doing = todo(*s);
    m_job = s->id;
    m_jobCleaning = m_cleaning;
    m_jobWanted = s->wanted;
    m_progress.store(0);
    m_cancel.store(false);
    m_working.store(true);
    m_worker = std::thread([this, what = m_doing, id = s->id, file = s->file, wave = s->wave, wanted = s->wanted, cleaning = m_cleaning, beside = m_file.isEmpty() ? cacheFolder() : QFileInfo(m_file).absolutePath()] {
        std::shared_ptr<const Wave> made;
        std::vector<VinylTrack> tracks;
        int64_t repaired = 0;
        std::string error;
        bool ok = false;
        if (what == Busy::Reading) {
            arrange::Song song;
            made = arrange::openMapped(file.toStdString(), error);
            if (!made && AlbumStudio::prepare(file, beside, song, error)) made = song.wave;       // another kind of file: written so
            ok = made != nullptr;
        } else if (what == Busy::Finding) {
            tracks = arrange::findTracks(*wave, wanted, &m_cancel);
            ok = !m_cancel.load();
        } else {
            QDir().mkpath(cacheFolder());
            const QString to = QDir(cacheFolder()).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".wav"));
            arrange::SoundWriter w;
            ok = w.open(to.toStdString(), arrange::FileKind::Wav24, arrange::kRate, error) &&
                 arrange::cleanSide(*wave, cleaning, [&](const float* x, int n) { return w.write(x, n); }, repaired, &m_progress, &m_cancel);
            ok = w.close(error) && ok;
            if (ok) { made = arrange::openMapped(to.toStdString(), error); ok = made != nullptr; }
            if (!ok) QFile::remove(to);
        }
        const bool cancelled = m_cancel.load();
        QMetaObject::invokeMethod(this, [=, this] {
            m_working.store(false);
            Side* s = find(id);
            const bool wantedStill = s && !cancelled;
            QString old;
            if (wantedStill && what == Busy::Reading) {
                s->wave = made;
                s->lost = !ok;
                if (ok) {
                    s->file = QString::fromStdString(made->path);
                    // Songs of a file that is shorter now.
                    std::erase_if(s->tracks, [&](const VinylTrack& t) { return t.start >= made->frames; });
                    for (VinylTrack& t : s->tracks) t.end = std::min(t.end, made->frames);
                }
            } else if (wantedStill && what == Busy::Finding && ok) {
                if (!s->tracks.empty()) remember(id);
                std::vector<VinylTrack> t = tracks;
                if (t.empty() && s->wave) t.push_back({0, s->wave->frames, {}});
                for (size_t i = 0; i < std::min(t.size(), s->tracks.size()); ++i) t[i].title = s->tracks[i].title;
                s->tracks = std::move(t);
                s->look = false;
            } else if (what == Busy::Cleaning) {
                if (wantedStill && ok) {
                    if (s->clean) old = QString::fromStdString(s->clean->path);
                    s->clean = made;
                    s->cleaned = cleaning;
                    s->repaired = repaired;
                } else if (wantedStill) {                  // no room on the disk: heard as it was recorded
                    s->clean = s->wave;
                    s->cleaned = cleaning;
                    s->repaired = -1;
                } else if (made) old = QString::fromStdString(made->path);
            }
            touched();
            forget(old);        // on Windows only once nothing plays it: else at the next start
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------- what is heard

void VinylStudio::refreshPlayer() {
    const Side* s = side(m_current);
    const std::shared_ptr<const Wave> raw = s ? s->wave : nullptr, clean = s && !nothingToClean(m_cleaning) && s->clean ? s->clean : raw;
    const float gain = gainDb();
    const auto set = [&](int track, const std::shared_ptr<const Wave>& w, std::shared_ptr<const Wave>& on) {
        const arrange::Track* t = nullptr;
        for (const arrange::Track& q : m_player.tracks()) if (q.id == track) t = &q;
        if (!t) return;
        if (w != on) {
            if (!t->clips.empty()) m_player.removeClip(track, t->clips.front().id);
            if (w) m_player.addClip(track, w, 0);
            on = w;
        } else if (std::fabs(gain - m_onGain) < .01f) return;
        for (const arrange::Track& q : m_player.tracks()) if (q.id == track && !q.clips.empty()) { arrange::Clip c = q.clips.front(); c.gainDb = gain; m_player.setClip(track, c); break; }
    };
    set(m_trackClean, clean, m_onClean);
    set(m_trackRaw, raw, m_onRaw);
    m_onGain = gain;
    for (const arrange::Track& t : m_player.tracks()) t.strip->mute.store((t.id == m_trackClean) != m_hearClean);
}
void VinylStudio::setHearClean(bool on) {
    m_hearClean = on;
    refreshPlayer();
    emit changed();
}
void VinylStudio::play() {
    if (m_player.length() == 0 || recording()) return;
    if (m_player.position() >= m_player.length()) m_player.seek(0);
    emit aboutToPlay();
    tick();
    m_player.play();
}
void VinylStudio::seek(int64_t f) { m_player.seek(std::clamp<int64_t>(f, 0, m_player.length())); tick(); }
void VinylStudio::tick() {
    if (m_player.playing() && m_player.position() >= m_player.length()) m_player.stop();
    const int64_t at = m_player.position();
    for (const auto& w : {m_onClean, m_onRaw}) if (w) arrange::readAhead(*w, at, 3 * arrange::kRate);
}
void VinylStudio::render(float* out, unsigned frames, float* aside) {
    const bool on = m_player.playing();
    m_heard.store(on, std::memory_order_relaxed);
    if (!on && m_tail <= 0) return;
    m_tail = on ? 9600 : m_tail - static_cast<int>(frames);
    m_player.render(aside, frames);
    for (unsigned i = 0; i < 2 * frames; ++i) out[i] += aside[i];
}

// ---------------------------------------------------------------- the input

bool VinylStudio::hear(const float* in, unsigned frames, float* out) {
    float top[2] = {0, 0};
    for (unsigned i = 0; i < 2 * frames; ++i) { out[i] = std::isfinite(in[i]) ? in[i] : 0.0f; top[i & 1] = std::max(top[i & 1], std::fabs(out[i])); }
    for (int c = 0; c < 2; ++c) {
        float cur = m_peak[c].load(std::memory_order_relaxed);
        while (top[c] > cur && !m_peak[c].compare_exchange_weak(cur, top[c], std::memory_order_relaxed)) {}
    }
    if (m_taking.load(std::memory_order_acquire)) {
        const size_t at = m_ringIn.load(std::memory_order_relaxed);
        if (m_ring.size() - (at - m_ringOut.load(std::memory_order_acquire)) < 2 * frames) m_missed.store(true);
        else {
            for (size_t i = 0; i < 2 * frames; ++i) m_ring[(at + i) % m_ring.size()] = out[i];
            m_ringIn.store(at + 2 * frames, std::memory_order_release);
        }
    }
    return m_through.load(std::memory_order_relaxed);
}

bool VinylStudio::record(unsigned rate, bool stopAtEnd, QString& error) {
    if (recording()) return false;
    m_player.stop();
    needFile();
    const QDir dir = QFileInfo(m_file).absoluteDir();
    dir.mkpath(QStringLiteral("."));
    int k = 1;
    do m_taken = dir.filePath(QStringLiteral("side %1.wav").arg(k++)); while (QFileInfo::exists(m_taken));
    m_rate = rate ? rate : 48000;
    auto w = std::make_shared<arrange::SoundWriter>();
    std::string why;
    if (!w->open(m_taken.toStdString(), arrange::FileKind::Wav24, static_cast<int>(m_rate), why)) { error = QString::fromStdString(why); return false; }
    m_ringOut.store(m_ringIn.load());
    m_missed.store(false);
    m_quitWriter.store(false);
    m_written.store(0);
    ++m_takeNumber;
    { const std::lock_guard l(m_liveLock); m_live.clear(); }
    m_taking.store(true, std::memory_order_release);
    m_writer = std::thread([this, w, stopAtEnd, number = m_takeNumber, step = static_cast<int>(m_rate / 20)] {
        std::vector<float> x(2 * 4096);
        arrange::RunOut end;
        float top = 0;
        int in = 0;
        int64_t kept = 0;
        const auto stop = [&](Why why2) {
            m_taking.store(false);
            QMetaObject::invokeMethod(this, [this, why2, number] { if (number == m_takeNumber) interrupt(why2); }, Qt::QueuedConnection);
        };
        for (bool told = false;;) {
            const bool last = m_quitWriter.load();
            size_t n;
            while ((n = std::min(x.size(), m_ringIn.load(std::memory_order_acquire) - m_ringOut.load(std::memory_order_relaxed))) > 0) {
                const size_t at = m_ringOut.load(std::memory_order_relaxed);
                for (size_t i = 0; i < n; ++i) x[i] = m_ring[(at + i) % m_ring.size()];
                m_ringOut.store(at + n, std::memory_order_release);
                const int frames = static_cast<int>(n / 2);
                if (told) continue;
                if (!w->write(x.data(), frames)) { stop(Why::Disk); told = true; continue; }
                m_written.fetch_add(frames);
                {
                    const std::lock_guard l(m_liveLock);
                    for (int i = 0; i < frames; ++i) {
                        top = std::max({top, std::fabs(x[static_cast<size_t>(2 * i)]), std::fabs(x[static_cast<size_t>(2 * i + 1)])});
                        if (++in == step) { m_live.push_back(top); top = 0; in = 0; }
                    }
                }
                if (m_missed.load()) { stop(Why::Lost); told = true; }
                else if (stopAtEnd && end.push(x.data(), frames)) { stop(Why::End); told = true; }
                else if (m_written.load() > int64_t{3600} * 2 * m_rate) { stop(Why::End); told = true; }          // two hours: forgotten
            }
            if (last) break;
            if (m_written.load() - kept > 5 * static_cast<int64_t>(m_rate)) { kept = m_written.load(); w->keep(); }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::string none;
        w->close(none);
    });
    emit changed();
    return true;
}
void VinylStudio::interrupt(Why why) {
    if (!recording()) return;
    stopRecording();
    emit recordingStopped(why);
}
void VinylStudio::stopRecording() {
    if (!recording()) return;
    m_taking.store(false);
    m_quitWriter.store(true);
    m_writer.join();
    if (recorded() < 1) { QFile::remove(m_taken); emit changed(); return; }
    Side s;
    s.id = m_next++;
    s.file = m_taken;
    m_sides.push_back(s);
    m_current = s.id;
    m_player.seek(0);
    touched();
    save();
}
void VinylStudio::livePeaks(std::vector<float>& to) const {
    const std::lock_guard l(m_liveLock);
    if (m_live.size() < to.size()) to.clear();
    to.insert(to.end(), m_live.begin() + static_cast<std::ptrdiff_t>(to.size()), m_live.end());
}

// ---------------------------------------------------------------- its file

QJsonObject VinylStudio::data() const {
    const QDir beside = QFileInfo(m_file).absoluteDir();
    QJsonArray sides;
    for (const Side& s : m_sides) {
        QJsonArray tracks;
        for (const VinylTrack& t : s.tracks) tracks.append(QJsonObject{{QStringLiteral("start"), static_cast<qint64>(t.start)}, {QStringLiteral("end"), static_cast<qint64>(t.end)}, {QStringLiteral("title"), QString::fromStdString(t.title)}});
        const QFileInfo f(s.file);
        sides.append(QJsonObject{{QStringLiteral("file"), f.absoluteDir() == beside ? f.fileName() : s.file}, {QStringLiteral("songs"), tracks}, {QStringLiteral("found"), !s.look}});
    }
    return {{QStringLiteral("app"), QStringLiteral("SectorRig")}, {QStringLiteral("kind"), QStringLiteral("vinyl")}, {QStringLiteral("version"), 1}, {QStringLiteral("sides"), sides},
            {QStringLiteral("title"), QString::fromStdString(disc.title)}, {QStringLiteral("artist"), QString::fromStdString(disc.artist)}, {QStringLiteral("year"), QString::fromStdString(disc.year)},
            {QStringLiteral("genre"), QString::fromStdString(disc.genre)}, {QStringLiteral("cover"), QString::fromStdString(disc.cover)},
            {QStringLiteral("clicks"), m_cleaning.clicks}, {QStringLiteral("rumble"), m_cleaning.rumble}, {QStringLiteral("full"), m_full}};
}
void VinylStudio::save() {
    m_saveSoon.stop();
    if (m_file.isEmpty()) return;
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(data()).toJson(QJsonDocument::Compact));
    f.commit();
}
void VinylStudio::open() {
    if (m_tried) return;
    m_tried = true;
    const QString path = QSettings().value(QStringLiteral("vinyl/file")).toString();
    if (!path.isEmpty() && QFileInfo::exists(path)) openFile(path);
}
void VinylStudio::startNew() {
    m_tried = true;
    stopRecording();
    if (m_saveSoon.isActive()) save();
    m_player.stop();
    std::vector<QString> copies;
    for (const Side& s : m_sides) if (s.clean) copies.push_back(QString::fromStdString(s.clean->path));
    m_sides.clear();
    m_undo.clear();
    m_current = 0;
    disc = {};
    m_file.clear();
    QSettings().remove(QStringLiteral("vinyl/file"));
    refreshPlayer();
    for (const QString& c : copies) forget(c);
    work();
    emit changed();
}
bool VinylStudio::openFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value(QStringLiteral("kind")).toString() != QStringLiteral("vinyl")) return false;
    startNew();
    m_file = path;
    QSettings().setValue(QStringLiteral("vinyl/file"), path);
    const auto text = [&](const char* k) { return o.value(QLatin1String(k)).toString().toStdString(); };
    disc = {text("title"), text("artist"), text("year"), text("genre"), text("cover")};
    m_cleaning = {std::clamp(o.value(QStringLiteral("clicks")).toInt(1), 0, 3), o.value(QStringLiteral("rumble")).toBool(true)};
    m_full = o.value(QStringLiteral("full")).toBool(true);
    const QDir beside = QFileInfo(path).absoluteDir();
    for (const QJsonValue& v : o.value(QStringLiteral("sides")).toArray()) {
        const QJsonObject d = v.toObject();
        Side s;
        s.id = m_next++;
        const QString file = d.value(QStringLiteral("file")).toString();
        s.file = beside.absoluteFilePath(file);            // an absolute one stays as it is
        if (!QFileInfo::exists(s.file) && beside.exists(QFileInfo(file).fileName())) s.file = beside.filePath(QFileInfo(file).fileName());
        s.look = !d.value(QStringLiteral("found")).toBool();
        for (const QJsonValue& w : d.value(QStringLiteral("songs")).toArray()) {
            const QJsonObject t = w.toObject();
            const VinylTrack n{std::max<qint64>(0, t.value(QStringLiteral("start")).toInteger()), t.value(QStringLiteral("end")).toInteger(), t.value(QStringLiteral("title")).toString().toStdString()};
            if (n.end > n.start && (s.tracks.empty() || n.start >= s.tracks.back().end)) s.tracks.push_back(n);
        }
        m_sides.push_back(s);
    }
    if (!m_sides.empty()) m_current = m_sides.front().id;
    refreshPlayer();
    emit changed();
    work();
    return true;
}

} // namespace rt::audio
