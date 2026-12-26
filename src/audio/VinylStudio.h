// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "arrange/Arrange.h"
#include "arrange/Vinyl.h"

namespace rt::audio {

// A record being digitized: its sides recorded from the input as they are (no amplifier, no effect), cut in songs and
// cleaned in the background, and heard. Lives in the thread of the interface; hear() and render() are for the audio thread.
class VinylStudio : public QObject {
    Q_OBJECT
public:
    explicit VinylStudio(QObject* parent = nullptr);
    ~VinylStudio() override;

    struct Side {
        int id = 0;
        QString file;                                      // the recording, never changed
        std::shared_ptr<const arrange::Wave> wave;         // null while it is being read
        std::shared_ptr<const arrange::Wave> clean;        // null: not ready, or nothing to clean
        arrange::Cleaning cleaned;                         // how CLEAN was made
        int64_t repaired = 0;                              // clicks
        std::vector<arrange::VinylTrack> tracks;
        bool look = true;                                  // its songs are still to be found
        int wanted = 0;                                    // how many, 0: as many as are heard
        bool lost = false;                                 // the file is not there
    };
    struct Disc { std::string title, artist, year, genre, cover; };
    const std::vector<Side>& sides() const { return m_sides; }
    const Side* side(int id) const;
    int current() const { return m_current; }              // 0: no side
    void setCurrent(int side);
    static QString letter(int rank) { return QString(QChar(static_cast<char16_t>(u'A' + rank % 26))); }

    Disc disc;                                             // touched() after a change
    void touched();
    const arrange::Cleaning& cleaning() const { return m_cleaning; }
    void setCleaning(const arrange::Cleaning& c);
    bool fullLevel() const { return m_full; }              // the whole disc louder, its highest peak at -1 dB
    void setFullLevel(bool on);
    float gainDb() const;

    // The songs of a side. Every change can be undone.
    void setTracks(int side, std::vector<arrange::VinylTrack> t);
    bool cut(int side, int64_t at);                        // a song in two
    void join(int side, int track);                        // with the next one
    void removeTrack(int side, int track);
    void findAgain(int side, int wanted);
    bool canUndo() const { return !m_undo.empty(); }
    void undo();
    int setTitles(const std::vector<std::string>& t);      // of the whole disc, in order: how many songs got one
    int songs() const;

    // Its file, kept up to date by itself, in a folder with the recordings.
    void open();                                           // the one of last time
    void startNew();
    bool openFile(const QString& path);
    QString file() const { return m_file; }
    static QString folder();                               // Music/SectorRig/Vinyl
    bool addFile(const QString& path);                     // a side recorded elsewhere
    void removeSide(int id);                               // the recording stays on the disk
    void moveSide(int id, int delta);

    // The input. While LISTENING, it comes here and not to the instruments.
    void setListening(bool on) { m_listening.store(on); }
    bool listening() const { return m_listening.load(); }
    void setThrough(bool on) { m_through.store(on); }      // heard through the computer
    void takeInputPeaks(float& l, float& r) { l = m_peak[0].exchange(0); r = m_peak[1].exchange(0); }
    bool record(unsigned rate, bool stopAtEnd, QString& error);
    void stopRecording();
    enum class Why { End, Disk, Lost, Input };             // the end of the side, no room left, sound missed, input closed
    void interrupt(Why why);
    bool recording() const { return m_writer.joinable(); }
    double recorded() const { return static_cast<double>(m_written.load()) / m_rate; }        // seconds
    void livePeaks(std::vector<float>& to) const;          // what came in, a value every 1/20 s

    enum class Busy { No, Reading, Finding, Cleaning };
    Busy busy(double& progress) const;
    bool ready() const;                                    // nothing left to do: the files can be made

    bool hearClean() const { return m_hearClean; }
    void setHearClean(bool on);
    bool playing() const { return m_player.playing(); }
    void play();
    void stop() { m_player.stop(); }
    void seek(int64_t frame);
    int64_t position() const { return m_player.position(); }
    arrange::Master& master() { return m_player.master(); }
    void tick();
    bool heard() const { return m_heard.load(std::memory_order_relaxed); }

    bool hear(const float* stereo, unsigned frames, float* out);     // audio thread: true when OUT is to be heard
    void render(float* out, unsigned frames, float* aside);          // audio thread: added

signals:
    void changed();
    void aboutToPlay();
    void recordingStopped(rt::audio::VinylStudio::Why why);       // by itself

private:
    Side* find(int id);
    void remember(int side);
    void refreshPlayer();
    Busy todo(const Side& s) const;
    void work();                                           // the next thing to do in the background
    void save();
    QJsonObject data() const;
    void needFile();
    struct Undo { int side; std::vector<arrange::VinylTrack> tracks; };
    std::vector<Side> m_sides;
    std::vector<Undo> m_undo;
    int m_current = 0, m_next = 1;
    arrange::Cleaning m_cleaning;
    bool m_full = true, m_tried = false, m_hearClean = true;
    QString m_file;
    QTimer m_saveSoon;
    std::thread m_worker;
    std::atomic<bool> m_working{false}, m_cancel{false};
    std::atomic<double> m_progress{0};
    int m_job = 0;                                         // the side it is about
    arrange::Cleaning m_jobCleaning;
    int m_jobWanted = 0;
    Busy m_doing = Busy::No;

    arrange::Arrange m_player;                             // two tracks: cleaned, and as recorded; one is heard
    int m_trackClean = 0, m_trackRaw = 0;
    std::shared_ptr<const arrange::Wave> m_onClean, m_onRaw;
    float m_onGain = 0;
    int m_tail = 0;                                        // audio thread
    std::atomic<bool> m_heard{false};

    std::atomic<bool> m_listening{false}, m_through{false}, m_taking{false}, m_missed{false}, m_quitWriter{false};
    std::atomic<float> m_peak[2]{};
    std::vector<float> m_ring;                             // stereo; one writer (audio), one reader (m_writer)
    std::atomic<size_t> m_ringIn{0}, m_ringOut{0};
    std::thread m_writer;
    std::atomic<int64_t> m_written{0};
    unsigned m_rate = 48000;
    QString m_taken;                                       // the file being written
    mutable std::mutex m_liveLock;
    std::vector<float> m_live;
    int m_takeNumber = 0;
};

} // namespace rt::audio
