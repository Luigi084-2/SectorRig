// SPDX-License-Identifier: GPL-3.0-or-later
#include <filesystem>
#include "Engine.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QDateTime>
#include <QSettings>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/AlbumStudio.h"
#include "audio/VinylStudio.h"
#include "audio/AudioOutput.h"
#include "audio/SfzCatalog.h"
#include "audio/SfzLibrary.h"
#include "audio/Synth.h"

namespace rt::audio {
namespace {

constexpr int kKeys = 0;     // MIDI channel 1
constexpr int kDrums = 9;    // MIDI channel 10
constexpr int kRetryMs = 3000;
const char* kBankFile = "GeneralUser-GS.sf2";
const char* kSynth80File = "Ritournelle-80s.sf2";

const std::vector<Sound>& none() {
    static const std::vector<Sound> empty;
    return empty;
}

// A file, or the best .sf2 of a folder (GeneralUser GS first).
QString bankIn(const QString& path) {
    const QFileInfo fi(path);
    if (fi.isFile()) return fi.absoluteFilePath();
    if (!fi.isDir()) return QString();
    const QDir dir(path);
    if (dir.exists(QString::fromLatin1(kBankFile))) return dir.absoluteFilePath(QString::fromLatin1(kBankFile));
    QStringList sf2 = dir.entryList({QStringLiteral("*.sf2"), QStringLiteral("*.SF2")}, QDir::Files, QDir::Name);
    sf2.removeAll(QString::fromLatin1(kSynth80File));   // an extra bank, not a General MIDI one
    return sf2.isEmpty() ? QString() : dir.absoluteFilePath(sf2.first());
}

} // namespace

Engine::Engine(QObject* parent) : QObject(parent), m_album(new AlbumStudio(this)), m_vinyl(new VinylStudio(this)) {
    const auto alone = [this] {
        m_arrange.stop();
        m_preview.stop();
        m_audioLoop.stop();
        loopStop();
    };
    connect(m_album, &AlbumStudio::aboutToPlay, this, alone);
    connect(m_vinyl, &VinylStudio::aboutToPlay, this, alone);
    m_scoreTimer.setTimerType(Qt::PreciseTimer);
    m_scoreTimer.setInterval(2);
    connect(&m_scoreTimer, &QTimer::timeout, this, &Engine::scoreTick);
    std::fill(std::begin(m_keySent), std::end(m_keySent), -1);
    m_retry.setSingleShot(true);
    m_retry.setInterval(kRetryMs);
    connect(&m_retry, &QTimer::timeout, this, &Engine::openOutput);
    m_watch.setInterval(1000);
    connect(&m_watch, &QTimer::timeout, this, [this] {
        if (!asio()) return;
        const auto n = m_output->stats().buffers;
        m_stalled = n == m_watched ? m_stalled + 1 : 0;
        m_watched = n;
        if (m_stalled >= 3) { m_stalled = 0; streamProblem(QStringLiteral("The ASIO driver stopped (card unplugged?)")); }
    });
    m_watch.start();
    m_tap.recorder = &m_recorder;
    loadSfzList();
    loadSoundLists();
    m_sfzWatch.setInterval(100);
    connect(&m_sfzWatch, &QTimer::timeout, this, [this] {
        const int s = keysSfzStatus();
        if (s != m_sfzStatus) {
            m_sfzStatus = s;
            emit keysSfzStatusChanged(s);
        }
        if (s != static_cast<int>(SfzSynth::Status::Loading)) m_sfzWatch.stop();
    });
    m_takeDrain.setInterval(100);
    connect(&m_takeDrain, &QTimer::timeout, this, [this] { m_recorder.drain(); });
    m_loopPoll.setInterval(10);
    connect(&m_loopPoll, &QTimer::timeout, this, [this] {
        // The end of a loop's first recording in bars, and the end of a count-in, are told like any change.
        const bool counting = m_looper.countingIn();
        if (m_looper.poll() || counting != m_wasCountingIn) {
            m_wasCountingIn = counting;
            emit loopChanged();
        }
    });
    m_loopPoll.start();
    m_together.store(QSettings().value(QStringLiteral("loop/together"), true).toBool());
    QSettings s;
    s.beginGroup(QStringLiteral("sound"));
    static const char* keys[LevelCount] = {"master", "reverb", "chorus", "drums", "keysVolume", "keysPan"};
    for (int i = 0; i < LevelCount; ++i)
        m_levels[i] = std::clamp(s.value(QString::fromLatin1(keys[i]), m_levels[i]).toInt(), 0, 127);
    s.endGroup();
    m_looper.setKeysMix(m_levels[KeysVolume], m_levels[KeysPan]);
    controlsToLooper();
    m_fixedVelocity = QSettings().value(QStringLiteral("keys/fixedVelocity"), false).toBool();
    s.beginGroup(QStringLiteral("loop"));
    LoopGrid g;
    g.bars = s.value(QStringLiteral("bars"), false).toBool();
    g.bpm = s.value(QStringLiteral("bpm"), 100).toInt();
    g.barCount = s.value(QStringLiteral("barCount"), 2).toInt();
    m_looper.setGrid(g);
    m_looper.setMetronome(s.value(QStringLiteral("metronome"), true).toBool());
}

Engine::~Engine() {
    stopRigRecording();
    m_vinyl->stopRecording();
    m_renderCancel.store(true);
    if (m_renderer.joinable()) m_renderer.join();
    // The audio thread stops before the synthesizer it reads goes away.
    m_live.store(nullptr);
    m_output.reset();
    m_synth.reset();
}

QStringList Engine::bankCandidates() {
    QStringList out;
    const QString env = qEnvironmentVariable("SECTORRIG_SOUNDS");
    if (!env.isEmpty()) out << env;
    const QString app = QCoreApplication::applicationDirPath();
    out << app + QStringLiteral("/sounds")                          // Windows, and the build folders
        << app + QStringLiteral("/../share/sectorrig/sounds")     // AppImage, Linux installation
        << app + QStringLiteral("/../Resources/sounds");            // macOS application bundle
#if defined(Q_OS_LINUX)
    // Banks of the distribution, if SectorRig's own is missing.
    out << QStringLiteral("/usr/share/sectorrig/sounds") << QStringLiteral("/usr/share/soundfonts/default.sf2")
        << QStringLiteral("/usr/share/soundfonts/FluidR3_GM.sf2") << QStringLiteral("/usr/share/sounds/sf2/FluidR3_GM.sf2")
        << QStringLiteral("/usr/share/sounds/sf2/default-GM.sf2");
#endif
    return out;
}

QString Engine::findBank() {
    for (const QString& c : bankCandidates()) {
        const QString f = bankIn(c);
        if (!f.isEmpty()) return QDir::cleanPath(f);
    }
    return QString();
}

QStringList Engine::compiledAudioSystems() {
    QStringList out;
    for (const std::string& a : AudioOutput::compiledApis()) out << QString::fromStdString(a);
    return out;
}

const std::vector<Sound>& Engine::sounds() const { return m_synth && m_synth->loaded() ? m_synth->sounds() : none(); }
const std::vector<Sound>& Engine::drumKits() const { return m_synth && m_synth->loaded() ? m_synth->drumKits() : none(); }

QString Engine::deviceName() const { return m_output ? QString::fromStdString(m_output->deviceName()) : QString(); }
QString Engine::apiName() const { return m_output ? QString::fromStdString(m_output->apiName()) : QString(); }
unsigned Engine::sampleRate() const { return m_output && m_output->isOpen() ? m_output->sampleRate() : 0; }
QString Engine::roundTripKey() const {
    const QByteArray who = QStringLiteral("%1|%2|%3|%4|%5").arg(deviceName(), inputName()).arg(sampleRate()).arg(periodFrames()).arg(periods()).toUtf8();
    return QStringLiteral("latency/") + QString::fromLatin1(QCryptographicHash::hash(who, QCryptographicHash::Sha1).toHex().left(16));
}
bool Engine::roundTripMeasured() const { return m_output && QSettings().contains(roundTripKey()); }
int Engine::roundTrip() const {
    const int estimate = static_cast<int>(2 * latencyMs() * arrange::kRate / 1000);
    return m_output ? std::clamp(QSettings().value(roundTripKey(), estimate).toInt(), 0, arrange::kRate) : estimate;
}
void Engine::setRoundTrip(double frames) {
    if (frames < 0 || !sampleRate()) QSettings().remove(roundTripKey());
    else QSettings().setValue(roundTripKey(), static_cast<int>(std::lround(frames * arrange::kRate / sampleRate())));
}
void Engine::startMeasure() {
    m_arrange.stop();
    m_audioLoop.stop();
    m_preview.stop();
    m_probe.start(sampleRate());
}

double Engine::latencyMs() const { return m_output ? m_output->latencyMs() : 0.0; }
unsigned Engine::periodFrames() const { return m_output ? m_output->periodFrames() : 0; }
unsigned Engine::periods() const { return m_output ? m_output->periods() : 0; }
bool Engine::exclusiveOutput() const { return m_output && m_output->isOpen() && m_output->exclusive(); }
double Engine::measuredPeriodMs() const { return m_output && m_output->isOpen() ? m_output->stats().meanGapMs : 0.0; }

void Engine::setOutputChoice(const AudioOutput::Choice& c) {
    if (rigRecording()) emit rigRecordingStopped(stopRigRecording() > 0 ? QString() : QStringLiteral("no sound"));
    m_vinyl->interrupt(VinylStudio::Why::Input);
    m_choice = c;
    m_choice.input = m_inputChoice.on;       // chosen in the rig, not with the output
    m_choice.inputId = m_inputChoice.deviceId;
    // Opened again now if the sound was started (or tried); otherwise at start.
    if (m_state != State::Off && m_state != State::NoBank && m_state != State::BankError && !m_bankPath.isEmpty()) openOutput();
}

QString Engine::audioReport() {
    if (!m_output || !m_output->isOpen()) return QStringLiteral("Audio: not running (%1)").arg(m_detail.isEmpty() ? QStringLiteral("-") : m_detail);
    const AudioOutput::Stats st = m_output->stats();
    m_output->resetStats();
    return QStringLiteral("Audio: %1%2, \"%3\", %4 Hz, %5 x %6 frames = latency %7 ms (measured period %8 ms); %9 buffers "
                          "(last %10 frames), longest render %11 ms, longest gap %12 ms%13")
        .arg(apiName(), m_output->exclusive() ? QStringLiteral(" exclusive") : QString(), deviceName())
        .arg(m_output->sampleRate())
        .arg(m_output->periods())
        .arg(m_output->periodFrames())
        .arg(m_output->latencyMs(), 0, 'f', 1)
        .arg(st.meanGapMs, 0, 'f', 2)
        .arg(st.buffers)
        .arg(st.lastFrames)
        .arg(st.maxRenderMs, 0, 'f', 2)
        .arg(st.maxGapMs, 0, 'f', 1)
        .arg(m_outputNotes.isEmpty() ? QString() : QStringLiteral(" (") + m_outputNotes + QLatin1Char(')'));
}

void Engine::setState(State s, const QString& detail) {
    if (s == m_state && detail == m_detail) return;   // the same failure again at each retry: said once
    m_detail = detail;
    m_state = s;
    emit stateChanged(s);
}

void Engine::start() {
    m_bankPath = findBank();
    if (m_bankPath.isEmpty()) {
        setState(State::NoBank);
        return;
    }
    openOutput();
}

void Engine::openOutput() {
    // No stream runs here (first start, or after a failure that closed it): the audio thread will see no
    // synthesizer until the end, so the synthesizer can be made again safely.
    if (rigRecording()) emit rigRecordingStopped(stopRigRecording() > 0 ? QString() : QStringLiteral("no sound"));
    m_vinyl->interrupt(VinylStudio::Why::Input);
    stopTake();   // a take is made on one output, at one rate
    if (m_output) m_output->close();
    m_live.store(nullptr, std::memory_order_release);
    if (!m_output) {
        m_output = std::make_unique<AudioOutput>(
            [this](float* out, unsigned frames) {
                Synth* s = m_live.load(std::memory_order_acquire);
                if (s) {
                    m_tap.synth = s;
                    m_looper.setLead(m_together.load(std::memory_order_relaxed) ? m_audioLoop.framesTo(m_looper.wantedLength()) : -1);
                    m_looper.render(m_tap, out, frames);   // the loop's messages, then the synthesizer
                } else {
                    std::memset(out, 0, sizeof(float) * frames * 2);
                    m_tap.render(nullptr, frames);         // the clock goes on
                }
                if (m_wetFrames == frames) {   // the rig over the rest, held under full scale without a hard edge
                    for (unsigned i = 0; i < 2 * frames; ++i) {
                        const float x = out[i] + m_wet[i], a = std::fabs(x);
                        out[i] = a <= .8f ? x : std::copysign(.8f + .2f * std::tanh((a - .8f) / .2f), x);
                    }
                }
                const bool played = m_wetFrames == frames;
                m_wetFrames = 0;
                if (m_probe.running()) {                       // alone, or it would not be recognized
                    std::memset(out, 0, sizeof(float) * frames * 2);
                    m_probe.render(out, frames);
                } else if (2 * frames <= m_tracks.size()) {
                    m_arrange.render(m_tracks.data(), frames);
                    m_album->render(m_tracks.data(), frames, m_aside.data());
                    m_vinyl->render(m_tracks.data(), frames, m_aside.data());
                    if (m_preview.playing() || m_previewTail > 0) {
                        m_previewTail = m_preview.playing() ? 9600 : m_previewTail - static_cast<int>(frames);
                        m_preview.render(m_aside.data(), frames);
                        for (unsigned i = 0; i < 2 * frames; ++i) m_tracks[i] += m_aside[i];
                    }
                    arrange::AudioLoop::Pace pace;
                    if (s && m_looper.sampleRate() == static_cast<unsigned>(arrange::kRate)) {
                        const Looper::Pace p = m_looper.pace();
                        pace.on = m_together.load(std::memory_order_relaxed);
                        pace.playing = p.playing; pace.at = p.at; pace.length = p.length; pace.units = p.units; pace.started = p.started;
                    }
                    m_audioLoop.process(played ? m_wet.data() : nullptr, played ? m_dry.data() : nullptr, m_tracks.data(), frames, m_loopLate.load(std::memory_order_relaxed), pace);
                    if (m_album->heard() || m_vinyl->heard()) for (unsigned i = 0; i < 2 * frames; ++i) out[i] = std::clamp(out[i] + m_tracks[i], -1.0f, 1.0f);   // a master is heard as it is
                    else for (unsigned i = 0; i < 2 * frames; ++i) {
                        const float x = out[i] + m_tracks[i], a = std::fabs(x);
                        out[i] = a <= .9f ? x : std::copysign(.9f + .1f * std::tanh((a - .9f) / .1f), x);
                    }
                }
                // Peaks for the meter (the GUI takes them, see takePeaks).
                float l = 0.0f, r = 0.0f;
                for (unsigned i = 0; i < frames; ++i) {
                    l = std::max(l, std::fabs(out[2 * i]));
                    r = std::max(r, std::fabs(out[2 * i + 1]));
                }
                float cur = m_peakL.load(std::memory_order_relaxed);
                while (l > cur && !m_peakL.compare_exchange_weak(cur, l, std::memory_order_relaxed)) {}
                cur = m_peakR.load(std::memory_order_relaxed);
                while (r > cur && !m_peakR.compare_exchange_weak(cur, r, std::memory_order_relaxed)) {}
            },
            [this](const std::string& text) {
                const QString t = QString::fromStdString(text);
                QMetaObject::invokeMethod(this, [this, t] { streamProblem(t); }, Qt::QueuedConnection);
            });
        m_output->setInput([this](const float* in, unsigned frames) { onInput(in, frames); });
    }
    m_dry.resize(8192);
    m_wet.resize(2 * m_dry.size());
    m_tracks.resize(2 * m_dry.size());
    m_aside.resize(m_tracks.size());
    m_wetFrames = 0;
    std::string error, notes;
    // A driver runs inside the program and can bring it down: known at the next start, which then does without it.
    const bool risky = AudioOutput::isAsio(m_choice.deviceId);
    if (risky) { QSettings s; s.setValue(QStringLiteral("audio/asioOpening"), true); s.sync(); }
    const bool opened = m_output->open(error, m_choice, notes);
    if (risky) QSettings().remove(QStringLiteral("audio/asioOpening"));
    m_stalled = 0;
    m_outputNotes = QString::fromStdString(notes).trimmed();
    if (!opened) {
        setState(m_output->noDevice() ? State::NoDevice : State::DeviceError, QString::fromStdString(error));
        m_retry.start();
        return;
    }
    const unsigned rate = m_output->sampleRate();
    // What is played over the loop is placed where it was heard: the output's delay is taken off. A loop
    // made at another rate (another output) is converted.
    const bool convert = rate != m_looper.sampleRate() && !m_looper.layers().empty();
    const LoopState kept = convert ? m_looper.saved() : LoopState();
    m_looper.setTiming(rate, static_cast<unsigned>(m_output->latencyMs() * rate / 1000.0 + 0.5));
    if (convert) m_looper.restore(kept);
    if (!m_synth || m_synth->sampleRate() != rate) {
        // First start, or a device with another sample rate: the synthesizer is made for it.
        if (!loadBank(rate)) {
            m_output->close();
            return;
        }
    }
    if (!m_pendingProject.isEmpty()) {
        // A project opened before the sounds were there (at start): now.
        const QJsonObject p = m_pendingProject;
        m_pendingProject = QJsonObject();
        applyProject(p);
    }
    applyAll();
    m_live.store(m_synth.get(), std::memory_order_release);
    setState(State::Ready);
}

QString Engine::synth80Bank(const QString& mainBank) {
    if (mainBank.isEmpty()) return QString();
    const QString f = QFileInfo(mainBank).absoluteDir().filePath(QString::fromLatin1(kSynth80File));
    return QFileInfo::exists(f) ? f : QString();
}

QStringList Engine::bankPaths() const {
    QStringList list;
    if (m_bankPath.isEmpty()) return list;
    list << m_bankPath;
    const QString extra = synth80Bank(m_bankPath);
    // Only what the synthesizer really loaded (an unreadable extra bank is left out).
    if (!extra.isEmpty() && (!m_synth || m_synth->bankCount() > 1)) list << extra;
    return list;
}

bool Engine::loadBank(unsigned rate) {
    auto synth = std::make_unique<Synth>(rate);
    std::string error;
    std::vector<std::string> files{QFile::encodeName(m_bankPath).toStdString()};
    const QString extra = synth80Bank(m_bankPath);
    if (!extra.isEmpty()) files.push_back(QFile::encodeName(extra).toStdString());
    if (!synth->load(files, error)) {
        setState(State::BankError, QString::fromStdString(error));
        return false;
    }
    // The choices of the last session, found again by bank and program (the list may change with the bank).
    QSettings st;
    st.beginGroup(QStringLiteral("sound"));
    const int keep = m_sound >= 0 && m_synth ? m_sound : -1;
    Sound wanted, wantedKit;
    if (keep >= 0 && m_synth && keep < static_cast<int>(m_synth->sounds().size())) wanted = m_synth->sounds()[keep];
    else {
        wanted.bank = st.value(QStringLiteral("bank"), 0).toInt();
        wanted.program = st.value(QStringLiteral("program"), 0).toInt();
        wanted.sfont = st.value(QStringLiteral("sfont"), 0).toInt();
        wanted.sfz = QFile::encodeName(st.value(QStringLiteral("sfz")).toString()).toStdString();
        wanted.family = st.value(QStringLiteral("family"), -1).toInt();
    }
    synth->setSfzInstruments(m_sfzList);
    if (m_kit >= 0 && m_synth && m_kit < static_cast<int>(m_synth->drumKits().size())) wantedKit = m_synth->drumKits()[m_kit];
    else {
        wantedKit.bank = st.value(QStringLiteral("kitBank"), 128).toInt();
        wantedKit.program = st.value(QStringLiteral("kitProgram"), 0).toInt();
        wantedKit.sfz = QFile::encodeName(st.value(QStringLiteral("kitSfz")).toString()).toStdString();
        if (wantedKit.isSfz()) wantedKit.family = Sound::kDrumKitCategory;
    }
    m_synth = std::move(synth);
    m_sound = findSound(m_synth->sounds(), wanted);
    m_kit = findKit(m_synth->drumKits(), wantedKit);
    emit soundsLoaded();
    emit soundChanged(m_sound);
    emit kitChanged(m_kit);
    return true;
}

void Engine::applyAll() {
    if (!m_synth) return;
    if (m_sound >= 0) doSelect(kKeys, m_synth->sounds()[m_sound]);
    if (m_kit >= 0) doSelect(kDrums, m_synth->drumKits()[m_kit]);
    for (int i = 0; i < LevelCount; ++i) setLevel(static_cast<Level>(i), m_levels[i]);
    for (int c = 0; c < Synth::ControlCount; ++c) doCC(kKeys, Synth::controlCC(static_cast<Synth::Control>(c)), m_controls[c]);
    applyLayers();
}

int Engine::soundControl(int control) const {
    return control >= 0 && control < Synth::ControlCount ? m_controls[control] : 0;
}

void Engine::controlsToLooper() {
    std::vector<std::pair<uint8_t, uint8_t>> cc;
    for (int c = 0; c < Synth::ControlCount; ++c)
        cc.emplace_back(static_cast<uint8_t>(Synth::controlCC(static_cast<Synth::Control>(c))), static_cast<uint8_t>(m_controls[c]));
    m_looper.setKeysControllers(cc);
}

void Engine::setSoundControl(int control, int value) {
    if (control < 0 || control >= Synth::ControlCount) return;
    value = std::clamp(value, 0, 127);
    m_controls[control] = value;
    controlsToLooper();
    const int cc = Synth::controlCC(static_cast<Synth::Control>(control));
    doCC(kKeys, cc, value);
    toLoop(0xB0, static_cast<uint8_t>(cc), static_cast<uint8_t>(value));   // recorded in the layer being made
    emit soundControlChanged(control, value);
}

void Engine::resetSoundControls() {
    for (int c = 0; c < Synth::ControlCount; ++c) setSoundControl(c, Synth::controlDefault(static_cast<Synth::Control>(c)));
}

void Engine::Tap::send(uint8_t status, uint8_t d1, uint8_t d2) {
    synth->send(status, d1, d2);
    if (recorder->recording()) {
        PerfEvent e;
        e.frame = frame;
        e.status = status;
        e.d1 = d1;
        e.d2 = d2;
        recorder->logAudio(e);
    }
}

void Engine::Tap::channelOff(int channel) {
    synth->channelOff(channel);
    if (recorder->recording()) {
        PerfEvent e;
        e.frame = frame;
        e.kind = PerfEvent::ChannelOff;
        e.d1 = static_cast<uint8_t>(channel);
        recorder->logAudio(e);
    }
}

void Engine::Tap::render(float* out, unsigned frames) {
    if (out && synth) synth->render(out, frames);
    frame += frames;
    rendered.store(frame, std::memory_order_release);
}

void Engine::logTake(const PerfEvent& e) {
    if (m_recorder.recording() || m_recorder.capturingSetup()) m_recorder.log(e, m_tap.rendered.load(std::memory_order_acquire));
}

void Engine::doMidi(uint8_t status, uint8_t d1, uint8_t d2) {
    if (!m_synth) return;
    m_synth->send(status, d1, d2);
    PerfEvent e;
    e.status = status;
    e.d1 = d1;
    e.d2 = d2;
    logTake(e);
}

void Engine::doCC(int channel, int controller, int value) {
    doMidi(static_cast<uint8_t>(0xB0 | (channel & 0x0F)), static_cast<uint8_t>(controller), static_cast<uint8_t>(value));
}

void Engine::doSelect(int channel, const Sound& snd) {
    if (!m_synth) return;
    m_synth->select(channel, snd);
    PerfEvent e;
    e.kind = PerfEvent::Select;
    e.d1 = static_cast<uint8_t>(channel);
    e.bank = snd.bank;
    e.sfont = snd.sfont;
    e.program = snd.program;
    e.sfz = sfzId(snd.sfz);
    logTake(e);
    if (channel == kKeys && snd.isSfz()) {
        m_sfzStatus = -1;
        m_sfzWatch.start();
    } else if (channel == kKeys && m_sfzStatus != 0) {
        m_sfzStatus = 0;
        m_sfzWatch.stop();
        emit keysSfzStatusChanged(0);
    }
}

void Engine::doGain(float gain) {
    if (!m_synth) return;
    m_synth->setGain(gain);
    PerfEvent e;
    e.kind = PerfEvent::Gain;
    e.gain = gain;
    logTake(e);
}

void Engine::doAllNotesOff() {
    if (!m_synth) return;
    m_synth->allNotesOff();
    PerfEvent e;
    e.kind = PerfEvent::AllNotesOff;
    logTake(e);
}

void Engine::doAllSoundsOff() {
    if (!m_synth) return;
    m_synth->allSoundsOff();
    PerfEvent e;
    e.kind = PerfEvent::AllSoundsOff;
    logTake(e);
}

void Engine::startTake() {
    if (m_recorder.recording() || !m_synth || !m_output || !m_output->isOpen()) return;
    // The state at the start: the same calls as when the synthesizer is set up, logged as the setup.
    m_recorder.beginSetup();
    applyAll();
    // Played along the tracks: what was heard had left the computer one buffer before.
    m_takeStart = m_arrange.position() - (m_arrange.playing() ? static_cast<qint64>(latencyMs() * arrange::kRate / 1000) : 0);
    m_lastTakeId = 0;
    m_recorder.start(m_output->sampleRate(), m_tap.rendered.load(std::memory_order_acquire));
    m_takeDrain.start();
    emit takeChanged();
}

void Engine::stopTake() {
    if (!m_recorder.recording()) return;
    m_takeDrain.stop();
    m_lastTake = m_recorder.stop(m_tap.rendered.load(std::memory_order_acquire));
    // Found again among the takes, like those of the other instruments.
    if (!m_lastTake.empty() && !bankPaths().isEmpty()) { m_jobs.push_back({m_lastTake, 0, QString(), m_takeStart, false, true}); nextJob(); }
    emit takeChanged();
}

double Engine::takeSeconds() const { return m_recorder.seconds(m_tap.rendered.load(std::memory_order_acquire)); }

Performance Engine::loopTake(int turns, uint64_t& skip) {
    Performance p;
    skip = 0;
    const uint32_t len = m_looper.length();
    if (!m_synth || len == 0 || m_looper.layers().empty()) return p;
    // The starting state, captured as for a take (nothing is recorded meanwhile: no take is running).
    const bool taking = m_recorder.recording();
    if (taking) return p;
    m_recorder.beginSetup();
    applyAll();
    p.setup = m_recorder.endSetup();
    p.rate = m_looper.sampleRate();
    turns = std::clamp(turns, 1, 64);
    // One turn more at the start, not written: its echoes and held notes are there from the first frame.
    const int total = turns + 1;
    std::vector<std::vector<LoopEvent>> arranged;
    for (int i = 0; i < static_cast<int>(m_looper.layers().size()); ++i)
        arranged.push_back(m_looper.layers()[i].muted ? std::vector<LoopEvent>() : m_looper.arranged(i));
    for (int t = 0; t < total; ++t)
        for (const auto& events : arranged) {
            for (const LoopEvent& ev : events) {
                PerfEvent e;
                e.frame = static_cast<uint64_t>(t) * len + ev.frame;
                e.status = ev.status;
                e.d1 = ev.d1;
                e.d2 = ev.d2;
                p.events.push_back(e);
            }
        }
    std::stable_sort(p.events.begin(), p.events.end(), [](const PerfEvent& a, const PerfEvent& b) { return a.frame < b.frame; });
    PerfEvent off;
    off.kind = PerfEvent::AllNotesOff;
    off.frame = static_cast<uint64_t>(total) * len;
    p.events.push_back(off);
    p.length = static_cast<uint64_t>(total) * len;
    skip = len;
    return p;
}

void Engine::takePeaks(float& left, float& right) {
    left = m_peakL.exchange(0.0f, std::memory_order_relaxed);
    right = m_peakR.exchange(0.0f, std::memory_order_relaxed);
}

Looper::PadAction Engine::loopPadPress(int slot) {
    const auto& list = sounds();
    const Sound keys = m_sound >= 0 && m_sound < static_cast<int>(list.size()) ? list[m_sound] : Sound();
    prepareKeysLoop(m_looper.state() == Looper::State::Empty);
    const Looper::PadAction a = m_looper.padPress(slot, keys);
    applyLayers();
    emit loopChanged();
    return a;
}

Looper::PadAction Engine::loopPadRelease(int slot, int heldMs) {
    prepareKeysLoop(false);
    const Looper::PadAction a = m_looper.padRelease(slot, heldMs);
    if (a != Looper::PadAction::None) emit loopChanged();
    return a;
}

void Engine::loopRemove(int layer) {
    m_looper.remove(layer);
    emit loopChanged();
}

void Engine::setLoopGrid(const LoopGrid& grid) {
    m_looper.setGrid(grid);
    QSettings s;
    s.beginGroup(QStringLiteral("loop"));
    s.setValue(QStringLiteral("bars"), m_looper.grid().bars);
    s.setValue(QStringLiteral("bpm"), m_looper.grid().bpm);
    s.setValue(QStringLiteral("barCount"), m_looper.grid().barCount);
    emit loopChanged();
}

void Engine::setMetronome(bool on) {
    m_looper.setMetronome(on);
    QSettings().setValue(QStringLiteral("loop/metronome"), on);
    emit loopChanged();
}

int Engine::tapTempo() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_taps.empty() && now - m_taps.back() > 2000) m_taps.clear();   // a new series
    m_taps.push_back(now);
    if (m_taps.size() > 5) m_taps.erase(m_taps.begin());
    if (m_taps.size() < 2) return 0;
    const double avg = static_cast<double>(m_taps.back() - m_taps.front()) / static_cast<double>(m_taps.size() - 1);
    if (avg < 250 || avg > 1500) return 0;       // 40 to 240 BPM
    LoopGrid g = m_looper.grid();
    g.bpm = static_cast<int>(std::lround(60000.0 / avg));
    setLoopGrid(g);
    return m_looper.grid().bpm;
}

void Engine::applyLayers() {
    if (!m_synth) return;
    // The metronome: wood blocks of the first drum kit, on a channel of its own.
    if (!m_synth->drumKits().empty()) {
        doSelect(Looper::kClickChannel, m_synth->drumKits().front());
        doCC(Looper::kClickChannel, 7, 100);
        doCC(Looper::kClickChannel, 91, 0);
    }
    for (const LoopLayer& l : m_looper.layers()) {
        doSelect(l.channel, l.sound);
        doCC(l.channel, 7, l.volume);
        doCC(l.channel, 10, l.pan);
        doCC(l.channel, 91, m_levels[Reverb]);
        doCC(l.channel, 93, m_levels[Chorus]);
    }
}

void Engine::loopRecord() {
    const auto& list = sounds();
    const Sound keys = m_sound >= 0 && m_sound < static_cast<int>(list.size()) ? list[m_sound] : Sound();
    prepareKeysLoop(true);
    m_looper.record(keys);
    applyLayers();
    emit loopChanged();
}

// ---------------------------------------------------------------- one loop with the other

void Engine::setLoopsTogether(bool on) {
    m_together.store(on);
    QSettings().setValue(QStringLiteral("loop/together"), on);
    emit loopChanged();
}
bool Engine::canStep() const { return m_together.load() && m_synth && m_looper.sampleRate() == static_cast<unsigned>(arrange::kRate); }

// Before the keyboard's loop records or plays: with the instruments' one, when it plays or is there to be followed.
void Engine::prepareKeysLoop(bool recording) {
    using State = Looper::State;
    using Other = arrange::AudioLoop::State;
    const State s = m_looper.state();
    const Other o = m_audioLoop.state();
    const int64_t n = m_audioLoop.length();
    m_looper.join(false);
    m_looper.follow({});
    if (!canStep() || n <= 0 || (s != State::Empty && s != State::Stopped)) return;
    const bool plays = o == Other::Playing || o == Other::Overdub;
    if (s == State::Stopped) return m_looper.join(plays);       // stopped too: it will start with this one
    if (!recording) return;
    const LoopGrid next = m_looper.grid();
    Looper::Follow f;
    const int bars = m_audioLoop.bars();
    f.unit = static_cast<double>(n) / std::max(1, bars);
    f.hasGrid = bars > 0;
    f.units = bars > 0 ? (next.bars ? next.barCount : bars) : 1;
    if (bars > 0) {
        f.grid.bars = true;
        f.grid.beatsPerBar = std::clamp(m_audioLoop.beats(), 1, 12);
        f.grid.barCount = f.units;
        f.grid.beat = f.unit / f.grid.beatsPerBar / arrange::kRate;
        f.grid.bpm = std::clamp(static_cast<int>(std::lround(60 / f.grid.beat)), 40, 240);
    }
    if (!plays) m_audioLoop.play();
    m_looper.follow(f);
}

void Engine::audioLoopPlay() {
    using State = Looper::State;
    using Other = arrange::AudioLoop::State;
    const Other o = m_audioLoop.state();
    if (!canStep() || o == Other::First || o == Other::Overdub) return m_audioLoop.play();
    if (o == Other::Playing) return audioLoopStop();
    // Both are there: the keyboard's gives the start.
    if (m_looper.state() == State::Stopped && m_looper.length() > 0) {
        m_looper.play();
        emit loopChanged();
        return;
    }
    m_audioLoop.play();
}
void Engine::audioLoopStop() {
    m_audioLoop.stop();
    if (!canStep() || m_looper.state() != Looper::State::Playing) return;
    m_looper.stop();
    emit loopChanged();
}

void Engine::loopSetMix(int layer, int volume, int pan) {
    const auto& layers = m_looper.layers();
    if (layer < 0 || layer >= static_cast<int>(layers.size())) return;
    m_looper.setMix(layer, volume, pan);
    doCC(layers[layer].channel, 7, layers[layer].volume);
    doCC(layers[layer].channel, 10, layers[layer].pan);
    emit loopChanged();
}

int Engine::loopDuplicate(int layer, int clip, int times) {
    const int made = m_looper.duplicate(layer, clip, times);
    if (made) emit loopChanged();
    return made;
}

int Engine::loopMoveClip(int layer, int clip, int toUnit) {
    const int at = m_looper.moveClip(layer, clip, toUnit);
    emit loopChanged();
    return at;
}

bool Engine::loopSetTrim(int layer, uint32_t start, uint32_t end) {
    const bool done = m_looper.setTrim(layer, start, end);
    emit loopChanged();
    return done;
}

bool Engine::loopRemoveClip(int layer, int clip) {
    const bool done = m_looper.removeClip(layer, clip);
    if (done) emit loopChanged();
    return done;
}

void Engine::loopTogglePlay() {
    using State = Looper::State;
    const State s = m_looper.state();
    if (canStep() && s == State::Playing) return loopStop();
    if (canStep() && s == State::Empty && m_audioLoop.length() > 0) return audioLoopPlay();   // the only one there is
    prepareKeysLoop(false);
    m_looper.togglePlay();
    emit loopChanged();
}

void Engine::loopStop() {
    m_looper.stop();
    if (canStep()) m_audioLoop.stop();
    emit loopChanged();
}

bool Engine::loopUndo() {
    const bool done = m_looper.undo();
    emit loopChanged();
    return done;
}

bool Engine::loopRedo() {
    const bool done = m_looper.redo();
    emit loopChanged();
    return done;
}

int Engine::loopQuantize() {
    const int r = m_looper.quantizeLast();
    emit loopChanged();
    return r;
}

void Engine::loopClear() {
    m_looper.clear();
    emit loopChanged();
}

void Engine::loopMute(int layer, bool muted) {
    m_looper.setMuted(layer, muted);
    emit loopChanged();
}

void Engine::streamProblem(const QString& text) {
    // The output was lost (device unplugged, driver error): every note stops, and the default output is
    // opened again in a moment.
    doAllSoundsOff();
    stopTake();
    if (m_output) m_output->close();
    setState(State::DeviceError, text);
    m_retry.start();
}

void Engine::save() const {
    QSettings s;
    s.beginGroup(QStringLiteral("sound"));
    if (m_synth && m_sound >= 0) {
        s.setValue(QStringLiteral("bank"), m_synth->sounds()[m_sound].bank);
        s.setValue(QStringLiteral("program"), m_synth->sounds()[m_sound].program);
        s.setValue(QStringLiteral("sfont"), m_synth->sounds()[m_sound].sfont);
        const Sound& snd = m_synth->sounds()[m_sound];
        s.setValue(QStringLiteral("sfz"), QFile::decodeName(snd.sfz.c_str()));
        s.setValue(QStringLiteral("family"), snd.family);
    }
    if (m_synth && m_kit >= 0) {
        s.setValue(QStringLiteral("kitBank"), m_synth->drumKits()[m_kit].bank);
        s.setValue(QStringLiteral("kitProgram"), m_synth->drumKits()[m_kit].program);
        s.setValue(QStringLiteral("kitSfz"), QFile::decodeName(m_synth->drumKits()[m_kit].sfz.c_str()));
    }
}

// ------------------------------------------------------------------------------------------------ SFZ

void Engine::loadSfzList() {
    QSettings st;
    const int n = st.beginReadArray(QStringLiteral("sfz"));
    m_sfzList.clear();
    for (int i = 0; i < n; ++i) {
        st.setArrayIndex(i);
        Sound s;
        s.sfz = QFile::encodeName(st.value(QStringLiteral("file")).toString()).toStdString();
        s.name = st.value(QStringLiteral("name")).toString().toStdString();
        s.family = std::clamp(st.value(QStringLiteral("family"), 0).toInt(), 0, Sound::kDrumKitCategory);
        // Before 1.0 there was no gain: a catalogue instrument gets the catalogue's.
        double gain = 0;
        if (st.contains(QStringLiteral("gain"))) gain = st.value(QStringLiteral("gain")).toDouble();
        else sfzCatalogGain(st.value(QStringLiteral("file")).toString(), &gain);
        s.gainDb = static_cast<float>(std::clamp(gain, -24.0, 24.0));
        // 1.0: the catalogue's drum kits are kits for the pads (they were percussion of the keys before).
        const SfzProgram* p = sfzCatalogProgram(st.value(QStringLiteral("file")).toString());
        if (p && p->family == Sound::kDrumKitCategory && s.family == 14 && !st.contains(QStringLiteral("kits1"))) s.family = p->family;
        if (!s.sfz.empty()) m_sfzList.push_back(s);
    }
    st.endArray();
    applySfzTables();
}

// Each instrument's gain and note map, read wherever it plays (SfzSynth: keys, loop, exports).
void Engine::applySfzTables() {
    for (const Sound& s : m_sfzList) {
        setSfzGainDb(s.sfz, s.gainDb);
        const SfzProgram* p = sfzCatalogProgram(QFile::decodeName(s.sfz.c_str()));
        setSfzNoteMap(s.sfz, p ? p->drumMap : std::vector<int>());
    }
}

void Engine::saveSfzList() const {
    QSettings st;
    st.remove(QStringLiteral("sfz"));   // the array alone: nothing else is kept under "sfz"
    st.beginWriteArray(QStringLiteral("sfz"), static_cast<int>(m_sfzList.size()));
    for (int i = 0; i < static_cast<int>(m_sfzList.size()); ++i) {
        st.setArrayIndex(i);
        const Sound& s = m_sfzList[static_cast<size_t>(i)];
        st.setValue(QStringLiteral("file"), QFile::decodeName(s.sfz.c_str()));
        st.setValue(QStringLiteral("name"), QString::fromStdString(s.name));
        st.setValue(QStringLiteral("family"), s.family);
        st.setValue(QStringLiteral("gain"), static_cast<double>(s.gainDb));
        st.setValue(QStringLiteral("kits1"), true);   // the families of 1.0 (drum kits for the pads)
    }
    st.endArray();
}

int Engine::addSfz(const QStringList& files) {
    int added = 0;
    for (const QString& f : files) {
        const QFileInfo info(f);
        if (!info.isFile() || info.suffix().compare(QStringLiteral("sfz"), Qt::CaseInsensitive) != 0) continue;
        Sound s;
        s.sfz = QFile::encodeName(info.absoluteFilePath()).toStdString();
        if (std::any_of(m_sfzList.begin(), m_sfzList.end(), [&s](const Sound& o) { return o.sfz == s.sfz; })) continue;
        const std::string utf8 = info.absoluteFilePath().toStdString();
        s.name = sfzDisplayName(utf8);
        const int f2 = guessSfzFamily(utf8);
        s.family = f2 >= 0 ? f2 : 0;
        double gain = 0;
        if (sfzCatalogGain(info.absoluteFilePath(), &gain)) s.gainDb = static_cast<float>(gain);   // one of the library's
        m_sfzList.push_back(s);
        ++added;
    }
    if (added) sfzListChanged();
    return added;
}

int Engine::addSfzSounds(const std::vector<Sound>& sounds) {
    int added = 0;
    bool changed = false;
    for (Sound s : sounds) {
        if (s.sfz.empty()) continue;
        s.family = std::clamp(s.family, 0, Sound::kDrumKitCategory);
        const auto it = std::find_if(m_sfzList.begin(), m_sfzList.end(), [&s](const Sound& o) { return o.sfz == s.sfz; });
        if (it != m_sfzList.end()) {
            if (it->name != s.name) {
                it->name = s.name;
                changed = true;
            }
            continue;
        }
        m_sfzList.push_back(s);
        ++added;
    }
    if (added || changed) sfzListChanged();
    return added;
}

int Engine::removeSfzIn(const QString& folder) {
    QString dir = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    if (!dir.endsWith(QLatin1Char('/'))) dir += QLatin1Char('/');
    const auto before = m_sfzList.size();
    m_sfzList.erase(std::remove_if(m_sfzList.begin(), m_sfzList.end(),
                                   [&dir](const Sound& s) {
                                       const QString f = QDir::cleanPath(QFile::decodeName(QByteArray::fromStdString(s.sfz)));
                                       return f.startsWith(dir);
                                   }),
                    m_sfzList.end());
    const int removed = static_cast<int>(before - m_sfzList.size());
    if (removed) sfzListChanged();
    return removed;
}

void Engine::removeSfz(int index) {
    if (index < 0 || index >= static_cast<int>(m_sfzList.size())) return;
    m_sfzList.erase(m_sfzList.begin() + index);
    sfzListChanged();
}

void Engine::setSfzGain(int index, double db) {
    if (index < 0 || index >= static_cast<int>(m_sfzList.size())) return;
    Sound& s = m_sfzList[static_cast<size_t>(index)];
    const float g = static_cast<float>(std::clamp(db, -24.0, 24.0));
    if (s.gainDb == g) return;
    s.gainDb = g;
    saveSfzList();
    setSfzGainDb(s.sfz, g);
    if (m_synth) m_synth->sfz().updateGains();
    emit sfzChanged();
}

void Engine::setSfzFamily(int index, int family) {
    if (index < 0 || index >= static_cast<int>(m_sfzList.size())) return;
    family = std::clamp(family, 0, Sound::kDrumKitCategory);
    if (m_sfzList[static_cast<size_t>(index)].family == family) return;
    m_sfzList[static_cast<size_t>(index)].family = family;
    sfzListChanged();
}

void Engine::sfzListChanged() {
    saveSfzList();
    applySfzTables();
    if (m_synth) m_synth->sfz().updateGains();
    if (m_synth) {
        const auto& list = m_synth->sounds();
        Sound current;
        const bool had = m_sound >= 0 && m_sound < static_cast<int>(list.size());
        if (had) current = list[static_cast<size_t>(m_sound)];
        // The current sound moved with its family: it is found again in the new list.
        for (const Sound& s : m_sfzList)
            if (had && s.sfz == current.sfz && current.isSfz()) current.family = s.family;
        // The kit of the pads, found again too (an SFZ kit removed: the first kit of the bank).
        Sound kit;
        const bool hadKit = m_kit >= 0 && m_kit < static_cast<int>(m_synth->drumKits().size());
        if (hadKit) kit = m_synth->drumKits()[static_cast<size_t>(m_kit)];
        m_synth->setSfzInstruments(m_sfzList);
        if (hadKit) {
            m_kit = findKit(m_synth->drumKits(), kit);
            if (m_kit >= 0 && !(m_synth->drumKits()[static_cast<size_t>(m_kit)] == kit)) doSelect(kDrums, m_synth->drumKits()[static_cast<size_t>(m_kit)]);
            emit kitChanged(m_kit);
        }
        const auto& now = m_synth->sounds();
        m_sound = findSound(now, current);
        if (had && m_sound >= 0 && !(now[static_cast<size_t>(m_sound)] == current)) doSelect(kKeys, now[static_cast<size_t>(m_sound)]);
        save();
        emit soundsLoaded();
        emit soundChanged(m_sound);
    }
    emit sfzChanged();
}

int Engine::keysSfzStatus() const {
    return m_synth ? static_cast<int>(m_synth->sfz().status(kKeys)) : 0;
}

QString Engine::keysSfzError() const {
    return m_synth ? QString::fromStdString(m_synth->sfz().error(kKeys)) : QString();
}

void Engine::selectSound(int index) {
    const auto& list = sounds();
    if (index < 0 || index >= static_cast<int>(list.size())) return;
    m_sound = index;
    doSelect(kKeys, list[index]);
    save();
    emit soundChanged(index);
}

// Through what is browsed (every sound, or the active list's): from the current sound, or from outside it.
void Engine::step(int delta) {
    const std::vector<int> order = browsed();
    const int n = static_cast<int>(order.size());
    if (n == 0 || delta == 0) return;
    const auto at = std::find(order.begin(), order.end(), m_sound);
    if (at == order.end()) {   // the current sound is not in the list: its first (or last) one
        selectSound(delta > 0 ? order.front() : order.back());
        return;
    }
    const int pos = static_cast<int>(at - order.begin());
    selectSound(order[static_cast<size_t>(((pos + delta) % n + n) % n)]);
}

namespace {
// The family before or after, within ORDER (indices in ALL), from CURRENT: the index in ALL, or -1.
int familyStep(const std::vector<Sound>& all, const std::vector<int>& order, int current, bool forward) {
    if (order.empty()) return -1;
    std::vector<Sound> sub;
    for (int i : order) sub.push_back(all[static_cast<size_t>(i)]);
    const auto at = std::find(order.begin(), order.end(), current);
    if (at == order.end()) return order.front();
    const int pos = static_cast<int>(at - order.begin());
    const int k = forward ? nextCategoryStart(sub, pos) : previousCategoryStart(sub, pos);
    return k >= 0 ? order[static_cast<size_t>(k)] : -1;
}
} // namespace

void Engine::nextCategory() {
    const int i = familyStep(sounds(), browsed(), m_sound, true);
    if (i >= 0) selectSound(i);
}

void Engine::previousCategory() {
    const int i = familyStep(sounds(), browsed(), m_sound, false);
    if (i >= 0) selectSound(i);
}

void Engine::stepKit(int delta) {
    const int n = static_cast<int>(drumKits().size());
    if (n == 0) return;
    const int from = m_kit < 0 ? 0 : m_kit;
    selectKit(((from + delta) % n + n) % n);
}

void Engine::selectKit(int index) {
    const auto& list = drumKits();
    if (index < 0 || index >= static_cast<int>(list.size())) return;
    m_kit = index;
    doSelect(kDrums, list[index]);
    save();
    emit kitChanged(index);
}

void Engine::setLevel(Level l, int value) {
    if (l < 0 || l >= LevelCount) return;
    value = std::clamp(value, 0, 127);
    const bool changed = m_levels[l] != value;
    m_levels[l] = value;
    if (m_synth) {
        switch (l) {
        case Master:
            doGain(0.9f * static_cast<float>(value) / 127.0f);
            break;
        case Reverb:
            doCC(kKeys, 91, value);
            doCC(kDrums, 91, value);
            for (const LoopLayer& layer : m_looper.layers()) doCC(layer.channel, 91, value);
            break;
        case Chorus:
            doCC(kKeys, 93, value);
            for (const LoopLayer& layer : m_looper.layers()) doCC(layer.channel, 93, value);
            break;
        case Drums:
            doCC(kDrums, 7, value);
            break;
        case KeysVolume:
        case KeysPan: {
            doCC(kKeys, l == KeysVolume ? 7 : 10, value);
            // The layer being recorded sounds like the keys; the next ones will start so.
            const int ch = m_looper.setKeysMix(m_levels[KeysVolume], m_levels[KeysPan]);
            if (ch > 0) doCC(ch, l == KeysVolume ? 7 : 10, value);
            break;
        }
        case LevelCount:
            break;
        }
    }
    if (changed) {
        static const char* keys[LevelCount] = {"master", "reverb", "chorus", "drums", "keysVolume", "keysPan"};
        QSettings s;
        s.setValue(QStringLiteral("sound/") + QString::fromLatin1(keys[l]), value);
        emit levelChanged(l, value);
    }
}

void Engine::setFixedVelocity(bool on) {
    m_fixedVelocity = on;
    QSettings().setValue(QStringLiteral("keys/fixedVelocity"), on);
}

void Engine::keyNote(int note, int velocity) {
    if (!m_synth) return;
    if (m_fixedVelocity && velocity > 0) velocity = kFixedVelocity;
    if (note < 0 || note > 127) return;
    // A drum kit on the keys: one drum per key, the kick on the lowest key. The release goes to the note the
    // key started, even if the sound changed meanwhile.
    const int key = note;
    if (velocity > 0) {
        if (m_sound >= 0 && m_sound < static_cast<int>(m_synth->sounds().size()) && m_synth->sounds()[m_sound].isKit())
            note -= kKitKeyOffset;
        if (note < 0) return;
        m_keySent[key] = note;
    } else {
        if (m_keySent[key] < 0) return;
        note = m_keySent[key];
        m_keySent[key] = -1;
    }
    doMidi(static_cast<uint8_t>((velocity > 0 ? 0x90 : 0x80) | kKeys), static_cast<uint8_t>(note), static_cast<uint8_t>(velocity));
    toLoop(static_cast<uint8_t>(velocity > 0 ? 0x90 : 0x80), static_cast<uint8_t>(note), static_cast<uint8_t>(velocity));
}

void Engine::pad(int pad, int velocity) {
    if (!m_synth) return;
    if (m_fixedVelocity && velocity > 0) velocity = kFixedVelocity;
    const int note = padDrumNote(pad);
    doMidi(static_cast<uint8_t>((velocity > 0 ? 0x90 : 0x80) | kDrums), static_cast<uint8_t>(note), static_cast<uint8_t>(velocity));
    toLoop(static_cast<uint8_t>((velocity > 0 ? 0x90 : 0x80) | kDrums), static_cast<uint8_t>(note), static_cast<uint8_t>(velocity));
}

void Engine::pitchBend(int value) {
    if (!m_synth) return;
    const int v = std::clamp(value + 8192, 0, 16383);
    doMidi(static_cast<uint8_t>(0xE0 | kKeys), static_cast<uint8_t>(v & 0x7F), static_cast<uint8_t>(v >> 7));
    toLoop(0xE0, static_cast<uint8_t>(v & 0x7F), static_cast<uint8_t>(v >> 7));
}

void Engine::control(int controller, int value) {
    if (!m_synth || (controller != 1 && controller != 64)) return;
    doCC(kKeys, controller, value);
    toLoop(0xB0, static_cast<uint8_t>(controller), static_cast<uint8_t>(value));
}

void Engine::toLoop(uint8_t status, uint8_t d1, uint8_t d2) {
    // The first note of an armed loop starts its recording: its layer gets its sound.
    if (m_looper.input(status, d1, d2)) {
        applyLayers();
        emit loopChanged();
    }
}

void Engine::allNotesOff() {
    doAllNotesOff();
}

} // namespace rt::audio

namespace rt::audio {

void Engine::scorePlay(const score::Score& s, double fromBeat, double tempoFactor, bool audible, bool countIn) {
    scoreStop();
    if (!m_synth || s.notes.empty()) return;
    m_scoreEvents.clear();
    // The count-in: a bar of clicks on the beats (6/8, 9/8, 12/8: on the dotted quarters, as they are counted).
    m_scoreClicks = 0;
    m_scoreClickStep = 1;
    if (countIn) {
        if (s.beatUnit == 8 && s.beatsPerBar % 3 == 0 && s.beatsPerBar > 3) {
            m_scoreClickStep = 1.5;
            m_scoreClicks = s.beatsPerBar / 3;
        } else {
            m_scoreClickStep = 4.0 / std::max(1, s.beatUnit);
            m_scoreClicks = std::clamp(s.beatsPerBar, 1, 16);
        }
        for (int k = 0; k < m_scoreClicks; ++k)
            m_scoreEvents.push_back({fromBeat - (m_scoreClicks - k) * m_scoreClickStep, true, static_cast<uint8_t>(k == 0 ? 76 : 77),
                                     static_cast<uint8_t>(k == 0 ? 120 : 85), true});
    }
    for (const score::Note& n : s.notes) {
        if (n.start + n.length <= fromBeat) continue;
        const double on = std::max(n.start, fromBeat);
        m_scoreEvents.push_back({on, true, static_cast<uint8_t>(n.key), static_cast<uint8_t>(std::clamp(n.velocity, 1, 127))});
        // Released a hair before the end: the same note played again right after sounds again.
        m_scoreEvents.push_back({n.start + n.length * 0.97, false, static_cast<uint8_t>(n.key), 0});
    }
    std::stable_sort(m_scoreEvents.begin(), m_scoreEvents.end(), [](const ScoreEvent& a, const ScoreEvent& b) {
        return a.beat != b.beat ? a.beat < b.beat : (!a.on && b.on);   // releases first
    });
    m_scoreNext = 0;
    m_scoreStart = fromBeat;
    m_scoreFrom = fromBeat - m_scoreClicks * m_scoreClickStep;
    m_scoreBpm = s.bpm * std::clamp(tempoFactor, 0.1, 4.0);
    m_scoreEnd = s.endBeat();
    m_scoreAudible = audible;
    // The channel of the score: the sound, volume and controls of the keys.
    if (m_sound >= 0 && m_sound < static_cast<int>(m_synth->sounds().size())) doSelect(kScoreChannel, m_synth->sounds()[m_sound]);
    doCC(kScoreChannel, 7, m_levels[KeysVolume]);
    doCC(kScoreChannel, 10, 64);
    doCC(kScoreChannel, 91, m_levels[Reverb]);
    doCC(kScoreChannel, 93, m_levels[Chorus]);
    for (int c = 0; c < Synth::ControlCount; ++c) doCC(kScoreChannel, Synth::controlCC(static_cast<Synth::Control>(c)), m_controls[c]);
    if (m_scoreClicks > 0 && !m_synth->drumKits().empty()) {   // the metronome's wood blocks
        doSelect(Looper::kClickChannel, m_synth->drumKits().front());
        doCC(Looper::kClickChannel, 7, 100);
        doCC(Looper::kClickChannel, 91, 0);
    }
    m_scoreClock.start();
    m_scoreTimer.start();
}

void Engine::scoreStop() {
    if (!m_scoreTimer.isActive()) return;
    m_scoreFrom = scoreBeat();   // where it stopped
    m_scoreTimer.stop();
    doCC(kScoreChannel, 64, 0);
    doCC(kScoreChannel, 123, 0);   // all notes off
}

double Engine::scoreBeat() const {
    if (!m_scoreTimer.isActive()) return m_scoreFrom;
    return std::max(m_scoreStart, m_scoreFrom + m_scoreClock.nsecsElapsed() / 1e9 * m_scoreBpm / 60.0);
}

int Engine::scoreCountIn() const {
    if (!m_scoreTimer.isActive() || m_scoreClicks == 0) return 0;
    const double into = m_scoreClock.nsecsElapsed() / 1e9 * m_scoreBpm / 60.0;   // beats since Play
    if (into >= m_scoreClicks * m_scoreClickStep) return 0;
    return static_cast<int>(into / m_scoreClickStep) + 1;
}

void Engine::setScoreAudible(bool on) {
    m_scoreAudible = on;
    if (!on && m_scoreTimer.isActive()) doCC(kScoreChannel, 123, 0);
}

void Engine::scoreTick() {
    const double beat = m_scoreFrom + m_scoreClock.nsecsElapsed() / 1e9 * m_scoreBpm / 60.0;   // count-in included
    while (m_scoreNext < m_scoreEvents.size() && m_scoreEvents[m_scoreNext].beat <= beat) {
        const ScoreEvent& e = m_scoreEvents[m_scoreNext++];
        if (e.click) {   // heard even when the piece is silent; not part of a recording
            m_synth->send(static_cast<uint8_t>(0x90 | Looper::kClickChannel), e.key, e.velocity);
            continue;
        }
        if (e.on && !m_scoreAudible) continue;
        doMidi(static_cast<uint8_t>((e.on ? 0x90 : 0x80) | kScoreChannel), e.key, e.velocity);
    }
    if (beat >= m_scoreEnd) {
        scoreStop();
        m_scoreFrom = 0;   // the next play starts at the beginning
        emit scoreFinished();
    }
}

bool Engine::exportLoopMidi(const QString& path, QString& error) const {
    const MidiFileData d = m_looper.toMidi();
    if (d.tracks.empty()) {
        error = QStringLiteral("there is no loop");
        return false;
    }
    std::string e;
#ifdef _WIN32
    const std::filesystem::path p(path.toStdWString());
#else
    const std::filesystem::path p(QFile::encodeName(path).toStdString());
#endif
    if (!MidiFile::write(p, d, e)) {
        error = QString::fromStdString(e);
        return false;
    }
    return true;
}

} // namespace rt::audio
