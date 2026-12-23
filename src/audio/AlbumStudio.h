// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "arrange/Album.h"

namespace rt::audio {

// The effects of a track as JSON (projects, albums), and back. MISSING: files that could not be read. Gives the id of
// each, 0 for those unknown here.
QJsonArray fxData(const arrange::Track& t);
std::vector<int> loadFx(arrange::Arrange& a, int track, const QJsonArray& fx, QStringList& missing);

// The album under way: its songs, how each is measured in the background, the reference disc, what is heard, and its
// file, which is kept up to date by itself. Lives in the thread of the interface; render() is for the audio thread.
class AlbumStudio : public QObject {
    Q_OBJECT
public:
    explicit AlbumStudio(QObject* parent = nullptr);
    ~AlbumStudio() override;
    arrange::Album& album() { return m_album; }

    // The album of last time, read when the page is first shown (on another thread; opened() at the end).
    void open();
    bool opening() const { return m_opening; }
    void finishOpening();                                  // waits for it
    QString file() const { return m_file; }                // empty: nothing in the album yet
    static QString folder();                               // Music/SectorRig/Albums
    void startNew();
    void openFile(const QString& path);
    bool saveAs(const QString& path, QString& error);      // from now on it is kept there

    // A sound file made ready to be a song, on any thread: a WAV of 24 bits at 48 kHz is played where it is, anything
    // else is written so in INTO.
    static bool prepare(const QString& path, const QString& into, arrange::Song& s, std::string& error);
    int add(const arrange::Song& s) { const int id = m_album.add(s); touched(); return id; }
    // Something was changed in album() (SOUND: that the measures depend on, effects included).
    void touched(bool sound = false);
    int toMeasure() const;                                 // how many songs are not measured yet
    void measureNow(const std::vector<int>& order) { m_order = order; }

    enum class Hear { Master, Before, Reference };
    Hear hear() const { return m_hear; }
    void setHear(Hear h);
    bool playing() const;
    void play();
    void stop();
    void seek(int64_t frame);
    int64_t position() const { return m_album.desk().position(); }
    void tick();                                           // while the page shows: what is about to be played is read
    void render(float* out, unsigned frames, float* aside); // added
    bool heard() const { return m_heard.load(std::memory_order_relaxed); }

    void setReference(const arrange::Song& s);             // prepared as a song is
    void removeReference();
    bool hasReference() const { return m_reference.wave != nullptr; }
    const arrange::Song& reference() const { return m_reference; }

signals:
    void changed();
    void measured();
    void opened(const QStringList& missing);
    void aboutToPlay();

private:
    struct Found { std::vector<arrange::Song> songs; std::vector<QJsonObject> lost; arrange::Song reference; QStringList missing; QJsonObject from; };
    QJsonObject data() const;
    void read(const QJsonObject& o);
    void install();
    void save();
    void measure();
    void levelReference();
    arrange::Album m_album;
    arrange::Arrange m_other;                              // plays the reference
    arrange::Song m_reference;
    Hear m_hear = Hear::Master;
    QString m_file;
    bool m_opening = false, m_tried = false;
    std::unique_ptr<Found> m_found;
    std::vector<QJsonObject> m_lost;                       // songs whose file is not there now: kept in the album's file
    std::vector<int> m_order;
    std::thread m_reader, m_meter;
    std::atomic<bool> m_quit{false}, m_cancel{false}, m_metering{false}, m_heard{false};
    QTimer m_soon, m_saveSoon;
    int m_metered = -1;                                    // the state of the album being measured
    int m_tail = 0;                                        // audio thread
};

} // namespace rt::audio
