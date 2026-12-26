// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtGlobal>
#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "arrange/Arrange.h"
#include "arrange/AudioLoop.h"
#include "rig/Delay.h"
#include "rig/Tune.h"
#include "audio/AudioOutput.h"
#include "audio/Looper.h"
#include "audio/Performance.h"
#include "audio/Sounds.h"
#include "audio/Synth.h"
#include "rig/Rig.h"
#include "score/Score.h"

namespace rt::audio {

class AlbumStudio;
class VinylStudio;
class AudioOutput;
class Synth;

// A sound as JSON (projects, lists of sounds): bank and program, or an SFZ instrument's file, family and gain.
QJsonObject soundJson(const Sound& s);
Sound soundFrom(const QJsonObject& o);

// A list of sounds the person made ("Favourites", "Song A"...): the sounds, in their order. When one is chosen,
// the keyboard's encoder and the Previous / Next buttons go through its sounds only.
struct SoundList {
    QString name;
    std::vector<Sound> sounds;   // found in sounds() by Sound::operator== (bank, program, file)
};

// The instrument: the synthesizer on the default sound output, with the sound chosen for the keys
// (channel 1) and the drum kit of the pads (channel 10). The interface and the MiniLab drive it; it
// remembers the choices and levels between sessions (QSettings, group "sound").
//
// Every method is called on the thread that owns the object (the GUI thread); the audio thread only
// renders.
class Engine : public QObject {
    Q_OBJECT
public:
    enum class State {
        Off,          // not started
        NoBank,       // no SoundFont bank found
        BankError,    // the bank could not be read (detail())
        NoDevice,     // no sound output on this computer (retried every few seconds)
        DeviceError,  // the output could not be opened, or was lost (detail(); retried)
        Ready,
    };
    Q_ENUM(State)

    // Levels the faders and knobs set, 0..127.
    enum Level { Master, Reverb, Chorus, Drums, KeysVolume, KeysPan, LevelCount };

    explicit Engine(QObject* parent = nullptr);
    ~Engine() override;

    void start();
    State state() const { return m_state; }
    QString detail() const { return m_detail; }           // English, technical
    QString bankPath() const { return m_bankPath; }
    // Every bank file loaded, in Sound::sfont order: the main one, then Ritournelle 80s when it is there.
    QStringList bankPaths() const;
    static QString synth80Bank(const QString& mainBank);   // next to the main bank, or empty
    QString deviceName() const;
    QString apiName() const;
    unsigned sampleRate() const;
    bool asio() const { return m_output && m_output->asio(); }
    std::vector<AudioOutput::DeviceInfo> asioInputs() const { return m_output ? m_output->asioInputs() : std::vector<AudioOutput::DeviceInfo>(); }
    double latencyMs() const;
    // From the output, out and back in to the input, in frames at 48 kHz: measured for these devices and this buffer,
    // else twice the output's delay, as the system tells it (it often leaves some out).
    int roundTrip() const;
    bool roundTripMeasured() const;
    rig::DelayProbe& delayProbe() { return m_probe; }      // measures it, with the input open
    void startMeasure();
    void setRoundTrip(double frames);                      // below 0: back to the estimate
    // The sound output chosen (device, buffer, exclusive mode): opened again at once when the sound runs.
    void setOutputChoice(const AudioOutput::Choice& c);
    const AudioOutput::Choice& outputChoice() const { return m_choice; }
    // The input (guitar, bass) and its rig: what comes out of it is added to the sound. CHANNEL: 0 the first
    // jack, 1 the second, 2 both. The gain is applied before the rig.
    struct InputChoice { bool on = false; std::string deviceId; int channel = 0; float gainDb = 0; };
    void setInputChoice(const InputChoice& c);
    const InputChoice& inputChoice() const { return m_inputChoice; }
    bool inputOpen() const;
    QString inputName() const;
    // Each instrument has its rig. The input goes through one of them, or none (keyboard, mixing desk, home).
    rig::Rig& rig(rig::Instrument i) { return m_rigs[static_cast<size_t>(i)]; }
    void playRig(int instrument);                          // -1: none
    // The arrangement: what the instruments recorded, its mixing desk.
    arrange::Arrange& arrange() { return m_arrange; }
    AlbumStudio& album() { return *m_album; }
    VinylStudio& vinyl() { return *m_vinyl; }
    // A recording of the rig joins the takes, and is heard on TRACK (0: a new one, named so) from FROM to TO, in place
    // of what was there. AT: where its first sample belongs. Its id, or 0.
    int keepRecording(const QString& path, arrange::Source source, const QString& trackName, qint64 at, int track, qint64 from, qint64 to, QString& error);
    // A take on the timeline: on TRACK in place of what is there, or (0) one of its instrument that is free there. AT: arrange::Take::kNowhere for
    // where it was played (its own track, if it is still there), in place of what is there.
    bool putTake(int take, int track, qint64 at, const QString& trackName, QString& error);
    // The recordings of earlier sessions, found on the disk, that the project does not have: newest first.
    std::vector<arrange::Take> otherRecordings() const;
    int addOtherRecording(const arrange::Take& t);         // now one of the takes of the project
    // A take heard alone, without touching the arrangement.
    bool listen(int take, QString& error);
    bool listenToFile(const QString& path, QString& error);
    void stopListening();
    bool listening() const { return m_preview.playing(); }
    double listenedTo();                                   // 0 to 1; stops at the end
    // Writes a take or the loop (keyboard) as a sound file, then puts it in the arrangement at its playhead.
    void takeToArrangement(const Performance& p, uint64_t skip, const QString& trackName);
    bool rendering() const { return m_rendering; }
    // The whole sound of a clip again with its pitch corrected, in a new file (the first one stays).
    bool correctPitch(int track, int clip, const rig::PitchCorrector::Settings& s, const QString& takeName, QString& error);
    // The loop of the instruments: a layer from the rig that is heard. Its tempo is the arrangement's.
    arrange::AudioLoop& audioLoop() { return m_audioLoop; }
    // The loop of the keyboard and that of the instruments as one: started and stopped together, a new one made on the
    // turns (or the bars) of the other.
    void setLoopsTogether(bool on);
    bool loopsTogether() const { return m_together.load(); }
    void audioLoopPlay();
    void audioLoopStop();
    void recordAudioLoop(const QString& name);
    // Each layer that is heard, TURNS times, on a new track at the playhead.
    bool audioLoopToArrangement(int turns, QString& error);
    static QString recordingsFolder();
    bool addFile(const QString& path, arrange::Source source, const QString& trackName, qint64 at, QString& error);
    // The rig as JSON (projects, presets): blocks, knobs, files, cables. Loading one gives back what could not
    // be found (captures, impulse responses), in FILES.
    QJsonObject rigData(rig::Instrument i) const;
    void loadRig(rig::Instrument i, const QJsonObject& o, QStringList* missing = nullptr);
    float takeInputPeak() { return m_inputPeak.exchange(0.0f); }          // since the last call, 0..1
    // The last samples of the input, before the rig (tuner): copies up to max, returns how many.
    size_t readInput(float* to, size_t max);
    // Records the rig (stereo) and the guitar alone (mono, to change the amplifier later) as 24-bit FLAC.
    bool startRigRecording(const QString& wet, const QString& dry, QString& error);
    double stopRigRecording();                                            // its length (s); 0: nothing or an error
    qint64 rigRecordedAt() const { return m_recordedAt.load(); }          // where it began in the arrangement (frames)
    bool rigRecording() const { return m_rigFile != nullptr; }
    double rigSeconds() const;
    QString outputNotes() const { return m_outputNotes; }   // what could not be granted, last time (English)
    unsigned periodFrames() const;
    unsigned periods() const;
    bool exclusiveOutput() const;
    double measuredPeriodMs() const;   // the real time between two buffers, measured
    // One line on the running output for the diagnostic (English): system, device, rate, buffers, and what
    // the audio thread measured since the last call (longest render, longest gap between two buffers).
    QString audioReport();

    // Where SectorRig looks for its sound bank, in order (environment SECTORRIG_SOUNDS first).
    static QStringList bankCandidates();
    static QString findBank();
    static QStringList compiledAudioSystems();

    const std::vector<Sound>& sounds() const;
    const std::vector<Sound>& drumKits() const;
    int currentSound() const { return m_sound; }         // index in sounds(), -1 before the bank is loaded
    int currentKit() const { return m_kit; }
    void selectSound(int index);
    void step(int delta);                                  // next / previous sound (wraps)
    void nextCategory();                                   // first sound of the next family
    void previousCategory();                               // first sound of the family before
    void selectKit(int index);
    void stepKit(int delta);

    // Lists of sounds (kept in the settings). activeList() is -1 for every sound of the bank.
    const std::vector<SoundList>& soundLists() const { return m_lists; }
    int activeList() const { return m_activeList; }
    void setActiveList(int list);
    int addSoundList(const QString& name);                 // its index; becomes the active list
    void renameSoundList(int list, const QString& name);
    void removeSoundList(int list);
    bool addToList(int list, int sound);                   // SOUND: index in sounds(); false if already there
    void removeFromList(int list, int position);
    void moveInList(int list, int position, int delta);
    bool inList(int list, int sound) const;
    // What the encoder and Previous / Next go through: the active list's sounds that are in sounds() (in the
    // list's order), or every sound when no list is chosen or the list has none.
    std::vector<int> browsed() const;                               // next / previous drum kit of the pads (wraps)

    // SFZ instruments added by the user (kept in the settings): each one a sound of sounds(), at the head of its
    // family. Sound::sfz is the file, name its file name, family guessed (guessSfzFamily) or chosen.
    const std::vector<Sound>& sfzInstruments() const { return m_sfzList; }
    // Adds .sfz files (those already there, or not found, left out); returns how many were added.
    int addSfz(const QStringList& files);
    void removeSfz(int index);
    // Instruments named and placed already (the catalogue's): FILE (local encoding, as Sound::sfz), name and
    // family given. One already there keeps its family (it may have been changed). Returns how many were added.
    int addSfzSounds(const std::vector<Sound>& sounds);
    // Takes out every instrument whose file is in FOLDER (an instrument of the library being removed).
    int removeSfzIn(const QString& folder);
    void setSfzFamily(int index, int family);
    void setSfzGain(int index, double db);   // its own gain, heard at once
    // The SFZ instrument of the keys: loading, ready or failed (SfzSynth::Status); its error, in English.
    int keysSfzStatus() const;
    QString keysSfzError() const;
    int level(Level l) const { return m_levels[l]; }
    void setLevel(Level l, int value);
    // Sound controls of the keys (knobs 3 to 8, see Synth::Control): heard at once, recorded in the loop and
    // in takes; each new layer of the loop starts with them.
    int soundControl(int control) const;
    void setSoundControl(int control, int value);
    void resetSoundControls();

    // Playing. Keys: channel 1; pads: drum kit on channel 10 (see padDrumNote).
    void keyNote(int note, int velocity);                  // velocity 0: released
    // For beginners: every key and pad at the same loudness, however hard it is struck (kept in the settings).
    bool fixedVelocity() const { return m_fixedVelocity; }
    void setFixedVelocity(bool on);
    void pad(int pad, int velocity);
    void pitchBend(int value);
    void control(int controller, int value);              // modulation (1) and sustain (64) of the keys
    void allNotesOff();                                    // every note released (keyboard unplugged...)

    // The loop (see Looper): the Rec, Play/Stop and Undo buttons, clear, and the layers heard or not.
    const Looper& looper() const { return m_looper; }
    void loopRecord();
    void loopTogglePlay();
    void loopStop();
    bool loopUndo();
    bool loopRedo();       // the last layer undone back (Looper::redo)
    int loopQuantize();    // the last layer on the grid, or back as played (Looper::quantizeLast)
    void loopClear();
    void loopMute(int layer, bool muted);
    void loopRemove(int layer);
    // Projects: what is needed to go on later where one left off (sounds, levels, sound controls, the loop
    // with its blocks, the tempo, the last recording), as JSON. Loading waits for the sounds when they are
    // not there yet. False with a reason (English) for a file that is not a SectorRig project.
    QJsonObject projectData() const;
    bool loadProject(const QJsonObject& data, QString& error);
    void newProject();                         // the loop and the last recording dropped, controls reset
    bool projectPending() const { return !m_pendingProject.isEmpty(); }

    // Scores: a piece played with the sound of the keys (or silently, to be followed on the keys drawn), from a
    // beat, at a share of its tempo (1 = as written). Stops by itself at the end (scoreFinished). countIn: a bar of
    // metronome first (wood blocks, not recorded), to be ready to play along.
    void scorePlay(const score::Score& s, double fromBeat, double tempoFactor, bool audible, bool countIn = false);
    void scoreStop();
    bool scorePlaying() const { return m_scoreTimer.isActive(); }
    double scoreBeat() const;                  // where the piece is (beats); during the count-in, where it will start
    int scoreCountIn() const;                  // during the count-in: the click being heard (1, 2, 3...), else 0
    int scoreCountInLength() const { return m_scoreClicks; }
    void setScoreAudible(bool on);             // heard or not, while it plays
    // A MIDI file of the loop (once round), for other music software.
    bool exportLoopMidi(const QString& path, QString& error) const;

    // Volume (CC 7) and pan (CC 10) of a layer, kept by the layer.
    void loopSetMix(int layer, int volume, int pan);
    // Blocks of a layer along the loop (see Looper::duplicate, moveClip, removeClip).
    int loopDuplicate(int layer, int clip, int times);
    int loopMoveClip(int layer, int clip, int toUnit);
    bool loopRemoveClip(int layer, int clip);
    bool loopSetTrim(int layer, uint32_t start, uint32_t end);   // see Looper::setTrim
    // Pads 9 to 16 (bank B): one pad per layer (see Looper::padPress).
    Looper::PadAction loopPadPress(int slot);
    Looper::PadAction loopPadRelease(int slot, int heldMs);
    // Free loops or bars (tempo, bars), and the metronome; kept between sessions (QSettings, group "loop").
    void setLoopGrid(const LoopGrid& grid);
    void setMetronome(bool on);
    // Tap tempo (Shift + Pad 8): the tempo of the next loop from the last taps. Returns the tempo set, or 0.
    int tapTempo();

    // Takes: everything played (keys, pads, loop, sounds, levels) from start to stop, to be written as a file
    // later in any format (Exporter). The last take stays until the next one.
    void startTake();
    void stopTake();
    bool takeRecording() const { return m_recorder.recording(); }
    double takeSeconds() const;
    const Performance& lastTake() const { return m_lastTake; }
    // The loop as a take: turns times round, from the current state; skip: a turn before, for its echoes
    // (to give to ExportOptions::skip for a seamless loop).
    Performance loopTake(int turns, uint64_t& skip);

    // Output level since the last call (audio thread measures, the meter reads): peak of each side, 0..1.
    void takePeaks(float& left, float& right);

signals:
    void arrangementChanged();                             // tracks or clips
    void arrangementProblem(const QString& text);
    void rigLoaded(int instrument);                                      // another rig: a project, a preset
    void rigRecordingStopped(const QString& error);        // by itself: the output changed, disk full
    void takeChanged();                                    // a take started or stopped
    void stateChanged(State state);
    void soundChanged(int index);
    void kitChanged(int index);
    void levelChanged(Level level, int value);
    void soundControlChanged(int control, int value);
    void scoreFinished();
    void soundsLoaded();
    void sfzChanged();                                     // instruments added, removed or moved
    void soundListsChanged();                              // lists made, renamed, removed, chosen, or their sounds
    void keysSfzStatusChanged(int status);                 // the keys' SFZ instrument: loading, ready, failed
    void loopChanged();                                    // state or layers of the loop

private:
    void openOutput();
    bool loadBank(unsigned rate);
    void applyAll();
    void applyLayers();     // each layer's sound and the shared levels on its channel
    void toLoop(uint8_t status, uint8_t d1, uint8_t d2);
    // Every change of the sound goes through these: the synthesizer, and the take being recorded.
    void doMidi(uint8_t status, uint8_t d1, uint8_t d2);
    void doCC(int channel, int controller, int value);
    void doSelect(int channel, const Sound& s);
    void doGain(float gain);
    void doAllNotesOff();
    void doAllSoundsOff();
    void logTake(const PerfEvent& e);
    void setState(State s, const QString& detail = QString());
    void streamProblem(const QString& text);
    void save() const;
    void loadSfzList();
    void saveSfzList() const;
    void sfzListChanged();  // the synthesizer's list again, the current sound kept (or one of its family)
    void applySfzTables();  // gains and note maps of the SFZ instruments (sfzGainDb, sfzNoteMap)
    void loadSoundLists();
    void saveSoundLists() const;

    // Single reader, single writer, without any wait.
    struct Ring {
        std::vector<float> d;
        std::atomic<size_t> w{0}, r{0};
        explicit Ring(size_t n) : d(n) {}
        bool write(const float* x, size_t n) {
            const size_t at = w.load(std::memory_order_relaxed);
            if (d.size() - (at - r.load(std::memory_order_acquire)) < n) return false;
            for (size_t i = 0; i < n; ++i) d[(at + i) % d.size()] = x[i];
            w.store(at + n, std::memory_order_release);
            return true;
        }
        size_t read(float* x, size_t n) {
            const size_t at = r.load(std::memory_order_relaxed);
            n = std::min(n, w.load(std::memory_order_acquire) - at);
            for (size_t i = 0; i < n; ++i) x[i] = d[(at + i) % d.size()];
            r.store(at + n, std::memory_order_release);
            return n;
        }
    };
    void onInput(const float* in, unsigned frames);        // audio thread
    void drainRig();
    struct RigFile;
    std::array<rig::Rig, rig::kInstruments> m_rigs;
    std::atomic<int> m_rigLive{-1};
    arrange::Arrange m_arrange, m_preview;                 // the second: a take listened to
    // What the keyboard played, being written as sound: in turn.
    struct KeysJob { Performance p; uint64_t skip = 0; QString name; qint64 at = 0; bool place = false, last = false; };
    std::vector<KeysJob> m_jobs;
    void nextJob();
    void listenTo(std::shared_ptr<const arrange::Wave> wave);
    int m_project = 0;                                     // another number once the project is another one
    int m_lastTakeId = 0;                                  // the last recording of the keyboard among the takes
    qint64 m_takeStart = 0;                                // where the arrangement was when it began
    std::vector<float> m_tracks, m_aside;                  // audio thread: what the arrangement and the take listened to give
    rig::DelayProbe m_probe;
    AlbumStudio* m_album;                                  // children; gone once the output is closed
    VinylStudio* m_vinyl;
    QString roundTripKey() const;
    int m_previewTail = 0;                                 // audio thread
    static constexpr qint64 kNotYet = INT64_MIN;
    std::atomic<qint64> m_recordedAt{kNotYet};             // may be below 0: before the first bar
    bool m_rendering = false;
    std::thread m_renderer;
    std::atomic<bool> m_renderCancel{false};
    mutable arrange::AudioLoop m_audioLoop;                // its layers get their files when a project is written
    std::atomic<bool> m_together{true};
    bool canStep() const;
    void prepareKeysLoop(bool recording);
    std::atomic<int> m_loopLate{1};
    QJsonObject audioLoopData() const;
    void loadAudioLoop(const QJsonObject& o);
    QJsonObject arrangeData() const;
    void loadArrange(const QJsonObject& o);
    InputChoice m_inputChoice;
    std::atomic<int> m_inputChannel{0};
    std::atomic<float> m_inputGain{1.0f}, m_inputPeak{0.0f};
    std::vector<float> m_dry, m_wet;                       // audio thread
    unsigned m_wetFrames = 0;                              // audio thread: what the rig made for this buffer
    Ring m_tunerRing{1 << 14}, m_rigRing{3 << 18};         // the second: left, right, guitar alone (5 s)
    std::atomic<bool> m_rigRec{false}, m_rigLost{false};
    std::shared_ptr<RigFile> m_rigFile;
    QTimer m_rigDrain;
    std::unique_ptr<AudioOutput> m_output;
    AudioOutput::Choice m_choice;
    QString m_outputNotes;
    QTimer m_watch;                       // an ASIO card that is unplugged says nothing: its buffers just stop
    unsigned long long m_watched = 0;
    int m_stalled = 0;
    std::unique_ptr<Synth> m_synth;
    std::vector<Sound> m_sfzList;
    std::vector<SoundList> m_lists;
    int m_activeList = -1;
    QTimer m_sfzWatch;                        // follows the loading of the keys' SFZ instrument
    int m_sfzStatus = 0;
    std::atomic<Synth*> m_live{nullptr};      // read by the audio thread
    std::atomic<float> m_peakL{0.0f};
    std::atomic<float> m_peakR{0.0f};
    QTimer m_loopPoll;                        // closes loops in bars on time
    bool m_wasCountingIn = false;
    std::vector<qint64> m_taps;               // tap tempo: when (ms)
    Looper m_looper;                          // render() on the audio thread, the rest here
    PerformanceRecorder m_recorder;
    Performance m_lastTake;
    QTimer m_takeDrain;
    // Between the looper and the synthesizer on the audio thread: counts the frames rendered and logs, during
    // a take, what the loop plays.
    struct Tap : MidiTarget {
        Synth* synth = nullptr;
        PerformanceRecorder* recorder = nullptr;
        uint64_t frame = 0;                       // audio thread
        std::atomic<uint64_t> rendered{0};        // read by the GUI
        void send(uint8_t status, uint8_t d1, uint8_t d2) override;
        void channelOff(int channel) override;
        void render(float* out, unsigned frames) override;
    } m_tap;
    QTimer m_retry;
    State m_state = State::Off;
    QString m_detail;
    QString m_bankPath;
    int m_sound = -1;
    int m_kit = -1;
    int m_levels[LevelCount] = {90, 40, 0, 100, 100, 64};
    int m_controls[Synth::ControlCount] = {64, 64, 64, 64, 64, 0};
    bool m_fixedVelocity = false;
    int m_keySent[128];                       // the note each key held sent (a kit transposes), or -1
    static constexpr int kFixedVelocity = 100;
    void controlsToLooper();
    void applyProject(const QJsonObject& data);
    QJsonObject m_pendingProject;
    // Score playback (GUI thread, a precise timer).
    struct ScoreEvent {
        double beat;
        bool on;
        uint8_t key, velocity;
        bool click = false;   // a count-in click
    };
    void scoreTick();
    QTimer m_scoreTimer;
    QElapsedTimer m_scoreClock;
    std::vector<ScoreEvent> m_scoreEvents;
    size_t m_scoreNext = 0;
    double m_scoreFrom = 0, m_scoreBpm = 100, m_scoreEnd = 0;
    double m_scoreStart = 0;     // the beat the piece starts from (after the count-in)
    double m_scoreClickStep = 1; // beats between two count-in clicks
    int m_scoreClicks = 0;       // count-in clicks
    bool m_scoreAudible = true;
    static constexpr int kScoreChannel = 14;
};

} // namespace rt::audio
