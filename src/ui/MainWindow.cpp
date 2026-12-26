// SPDX-License-Identifier: GPL-3.0-or-later
#include "MainWindow.h"

#include <cmath>

#include "AudioOutputDialog.h"
#include "SfzDialog.h"
#include "SfzLibraryDialog.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QEvent>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "DiagnosticDialog.h"
#include "Dialogs.h"
#include "LoopPanel.h"
#include "TrackView.h"
#include "AlbumPanel.h"
#include "VinylPanel.h"
#include "ArrangePanel.h"
#include "HomeView.h"
#include "RigPanel.h"
#include "AudioLoopPanel.h"
#include "ScorePanel.h"
#include "SoundPanel.h"
#include "SurfaceView.h"
#include "Translation.h"
#include "Updater.h"
#include "audio/Engine.h"
#include "core/Languages.h"
#include "core/UpdateInfo.h"
#include "core/Version.h"
#include "device/MiniLabDevice.h"
#include "audio/Sounds.h"
#include "device/OledText.h"

using rt::audio::Engine;
using rt::device::MiniLabDevice;

namespace {

// Pad lights: bank A (drums) in the colours of the logo (orange to red). Bank B shows the loop
// (MainWindow::loopPadColor); its blues are only the colours before the window takes over.
QColor padColor(int pad) {
    const bool bankB = pad >= 8;
    const qreal t = (pad % 8) / 7.0;
    const QColor a = bankB ? QColor(0x2f, 0x6b, 0xff) : QColor(0xff, 0xa0, 0x1f);
    const QColor b = bankB ? QColor(0x1f, 0xd0, 0xff) : QColor(0xff, 0x3c, 0x20);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

const char* kIssues = "https://github.com/Luigi084-2/SectorRig/issues";
const char* kSite = "https://github.com/Luigi084-2/SectorRig/releases";   // the download page for everyone
const char* kTranslating = "https://github.com/Luigi084-2/SectorRig/blob/main/docs/TRANSLATING.md";

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    m_device = new MiniLabDevice(this);
    m_engine = new Engine(this);
    m_updater = new Updater(this, [] { return true; });
    m_home = new QTimer(this);
    m_home->setSingleShot(true);
    m_home->setInterval(2500);
    connect(m_home, &QTimer::timeout, this, &MainWindow::showHome);

    auto* whole = new QWidget;
    auto* all = new QVBoxLayout(whole);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    // The head of the pages: back to the instruments, which one it is, what plays.
    m_header = new QWidget;
    auto* hl = new QHBoxLayout(m_header);
    hl->setContentsMargins(14, 8, 14, 4);
    m_back = new QPushButton;
    m_pageIcon = new QLabel;
    m_pageName = new QLabel;
    QFont pf = m_pageName->font();
    if (pf.pointSizeF() > 0) pf.setPointSizeF(pf.pointSizeF() * 1.5);
    pf.setBold(true);
    m_pageName->setFont(pf);
    m_pageInfo = new QLabel;
    m_stopLoop = new QPushButton;
    m_loopToArrange = new QPushButton;
    m_takeToArrange = new QPushButton;
    m_playTracks = new QPushButton;
    m_toArrange = new QPushButton;
    m_toAlbum = new QPushButton;
    hl->addWidget(m_back);
    hl->addSpacing(8);
    hl->addWidget(m_pageIcon);
    hl->addWidget(m_pageName);
    hl->addSpacing(8);
    hl->addWidget(m_pageInfo, 1);
    for (QPushButton* b : {m_stopLoop, m_loopToArrange, m_takeToArrange, m_playTracks, m_toArrange, m_toAlbum}) hl->addWidget(b);
    all->addWidget(m_header);
    m_pages = new QStackedWidget;
    all->addWidget(m_pages, 1);
    m_homeView = new HomeView;
    m_homeView->setCurrent(std::clamp(QSettings().value(QStringLiteral("window/place"), 0).toInt(), 0, kPlaces - 1));
    m_pages->addWidget(m_homeView);
    connect(m_homeView, &HomeView::chosen, this, &MainWindow::goTo);
    for (int i = 0; i < 3; ++i) {
        auto& rig = m_rigs[static_cast<size_t>(i)];
        rig = new RigPanel(m_engine, static_cast<rt::rig::Instrument>(i));
        connect(rig, &RigPanel::changed, this, [this] { projectEdited(); });
        connect(rig, &RigPanel::loopSent, this, [this] { goTo(static_cast<int>(Place::Arrange)); });
        m_pages->addWidget(rig);
    }

    auto* central = new QWidget;   // the page of the keyboard
    auto* lay = new QVBoxLayout(central);
    lay->setContentsMargins(16, 6, 16, 12);
    lay->setSpacing(10);

    // Banner: state of the keyboard, "Reconnect"
    auto* banner = new QFrame;
    banner->setFrameShape(QFrame::StyledPanel);
    auto* bl = new QHBoxLayout(banner);
    bl->setContentsMargins(12, 6, 12, 6);
    auto* texts = new QVBoxLayout;
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    m_title->setFont(tf);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    texts->addWidget(m_title);
    texts->addWidget(m_status);
    bl->addLayout(texts, 1);
    m_reconnect = new QPushButton;
    bl->addWidget(m_reconnect, 0, Qt::AlignVCenter);
    lay->addWidget(banner);

    m_sounds = new SoundPanel(m_engine);
    lay->addWidget(m_sounds, 0);
    // The loop and the drawing of the MiniLab share the rest of the height; the user moves the border.
    auto* split = new QSplitter(Qt::Vertical);
    m_loop = new LoopPanel(m_engine);
    m_scores = new ScorePanel(m_engine);
    setAcceptDrops(true);
    m_tabs = new QTabWidget;
    m_tabs->addTab(m_loop, QString());
    m_tabs->addTab(m_scores, QString());
    m_tabs->setCurrentIndex(std::clamp(QSettings().value(QStringLiteral("window/tab"), 0).toInt(), 0, 1));
    connect(m_tabs, &QTabWidget::currentChanged, this, [](int i) { QSettings().setValue(QStringLiteral("window/tab"), i); });
    m_surface = new SurfaceView;
    {   // drawn as the keyboard plugged in last
        QSettings s;
        m_surface->setKeyboard(s.value(QStringLiteral("device/lastFamily"), 0).toInt(), s.value(QStringLiteral("device/lastKeys"), 25).toInt(),
                               s.value(QStringLiteral("device/lastPads"), 16).toInt());
    }
    connect(m_scores, &ScorePanel::guideChanged, m_surface, &SurfaceView::setGuideNotes);
    split->addWidget(m_tabs);
    split->addWidget(m_surface);
    split->setStretchFactor(0, 4);
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);
    split->setSizes({620, 230});
    {
        // Where the user left the border.
        QSettings s;
        const QByteArray state = s.value(QStringLiteral("window/split")).toByteArray();
        if (!state.isEmpty()) split->restoreState(state);
    }
    connect(split, &QSplitter::splitterMoved, this, [split] { QSettings().setValue(QStringLiteral("window/split"), split->saveState()); });
    lay->addWidget(split, 1);

    m_hint = new QLabel;
    m_hint->setWordWrap(true);
    m_hint->setAlignment(Qt::AlignCenter);
    lay->addWidget(m_hint);
    m_pages->addWidget(central);
    m_arrangePanel = new ArrangePanel(m_engine);
    m_arrangePanel->setContentsMargins(14, 4, 14, 10);
    connect(m_arrangePanel, &ArrangePanel::keyboardLoopWanted, this, [this] { sendToArrangement(true); });
    connect(m_arrangePanel, &ArrangePanel::changed, this, [this] { projectEdited(); });
    connect(m_engine, &Engine::arrangementChanged, this, &MainWindow::projectEdited);
    m_pages->addWidget(m_arrangePanel);
    m_albumPanel = new AlbumPanel(m_engine);
    m_albumPanel->setContentsMargins(14, 4, 14, 10);
    connect(m_albumPanel, &AlbumPanel::mixWanted, this, &MainWindow::mixToAlbum);
    m_pages->addWidget(m_albumPanel);
    m_vinylPanel = new VinylPanel(m_engine);
    m_vinylPanel->setContentsMargins(14, 4, 14, 10);
    m_pages->addWidget(m_vinylPanel);
    setCentralWidget(whole);

    buildMenus();
    connect(m_back, &QPushButton::clicked, this, [this] { goTo(-1); });
    connect(m_toArrange, &QPushButton::clicked, this, [this] { goTo(static_cast<int>(Place::Arrange)); });
    connect(m_toAlbum, &QPushButton::clicked, this, &MainWindow::mixToAlbum);
    connect(m_loopToArrange, &QPushButton::clicked, this, [this] { sendToArrangement(true); });
    connect(m_takeToArrange, &QPushButton::clicked, this, [this] { sendToArrangement(false); });
    connect(m_stopLoop, &QPushButton::clicked, this, [this] { m_engine->loopStop(); m_engine->audioLoopStop(); tickHeader(); });
    connect(m_playTracks, &QPushButton::clicked, this, [this] {
        auto& a = m_engine->arrange();
        a.playing() ? a.stop() : a.play();
        tickHeader();
    });
    auto* head = new QTimer(this);
    head->setInterval(200);
    connect(head, &QTimer::timeout, this, &MainWindow::tickHeader);
    head->start();

    // Keyboard -> view, display and lights
    connect(m_reconnect, &QPushButton::clicked, m_device, &MiniLabDevice::rescan);
    connect(m_device, &MiniLabDevice::connectedChanged, this, [this](bool on) {
        if (on) {
            // The keyboard drawn is the one plugged in, without anything to choose.
            m_surface->setKeyboard(m_device->family(), m_device->keyCount(), m_device->padCount());
            QSettings s;
            s.setValue(QStringLiteral("device/lastFamily"), m_device->family());
            s.setValue(QStringLiteral("device/lastKeys"), m_device->keyCount());
            s.setValue(QStringLiteral("device/lastPads"), m_device->padCount());
        }
        m_surface->setConnected(on);
        refreshHint();
        if (on) {
            m_problem.clear();
            lightPads();
            showHome();
        } else {
            m_engine->allNotesOff();   // a note held while the cable was pulled would sound for ever
        }
        if (m_diagnostic) m_diagnostic->note(on ? QStringLiteral("Connected: %1").arg(m_device->inputPortName()) : QStringLiteral("Disconnected"));
        refreshStatus();
    });
    connect(m_device, &MiniLabDevice::identityReceived, this, &MainWindow::refreshStatus);
    connect(m_device, &MiniLabDevice::wrongModeChanged, this, &MainWindow::refreshStatus);
    connect(m_device, &MiniLabDevice::problem, this, &MainWindow::showProblem);
    connect(m_device, &MiniLabDevice::padChanged, this, [this](int pad, int velocity) {
        m_surface->setPad(pad, velocity);
        if (pad >= 8 && pad < 16) {
            // Bank B: one pad per layer of the loop.
            const int slot = pad - 8;
            using PA = rt::audio::Looper::PadAction;
            PA a;
            if (velocity) {
                m_loopPadDown[slot] = QDateTime::currentMSecsSinceEpoch();
                a = m_engine->loopPadPress(slot);
            } else {
                a = m_engine->loopPadRelease(slot, static_cast<int>(QDateTime::currentMSecsSinceEpoch() - m_loopPadDown[slot]));
            }
            QString line;
            switch (a) {
            case PA::Muted: line = oled(QT_TR_NOOP("Layer %1 muted")).arg(slot + 1); break;
            case PA::Unmuted: line = oled(QT_TR_NOOP("Layer %1 heard")).arg(slot + 1); break;
            case PA::Removed: line = oled(QT_TR_NOOP("Layer %1 removed")).arg(slot + 1); break;
            default: break;
            }
            if (!line.isEmpty()) {
                sendDisplay(oled(QT_TR_NOOP("Loop")), line);
                showBriefly();
            }
            updateLoopPads();
            return;
        }
        m_engine->pad(pad, velocity);
        m_device->setPadColor(pad, velocity ? QColor(Qt::white) : padColor(pad));
        if (velocity) {
            sendDisplay(SoundPanel::drumName(rt::audio::padDrumNote(pad), true), oled(QT_TR_NOOP("Pad %1, velocity %2")).arg(pad + 1).arg(velocity));
            showBriefly();
        }
    });
    connect(m_device, &MiniLabDevice::padBankChanged, this, [this](int bank) {
        m_surface->setBank(bank);   // the drawing shows that bank's pads, in their colours, at once
        sendDisplay(oled(QT_TR_NOOP("Pads")), bank == 0 ? oled(QT_TR_NOOP("Bank A: drums")) : oled(QT_TR_NOOP("Bank B: loop layers")));
        showBriefly();
    });
    connect(m_device, &MiniLabDevice::knobChanged, this, [this](int knob, int value, int delta) {
        // An endless knob (KeyLab mk3) sends steps: they move the value it controls from where it is.
        if (delta != 0) {
            int now = 64;
            if (knob == 0 || knob == 1) now = m_engine->level(knob == 0 ? Engine::KeysVolume : Engine::KeysPan);
            else if (knob - 2 < rt::audio::Synth::ControlCount) now = m_engine->soundControl(knob - 2);
            else if (knob >= 0 && knob < static_cast<int>(m_endlessKnob.size())) now = m_endlessKnob[knob];
            value = std::clamp(now + delta, 0, 127);
            if (knob >= 0 && knob < static_cast<int>(m_endlessKnob.size())) m_endlessKnob[knob] = value;
        }
        m_surface->setKnob(knob, value);
        // Knob 1: volume of the keys, knob 2: their pan; knobs 3 to 8: the sound controls.
        QString l1;
        if (knob == 0 || knob == 1) {
            const Engine::Level level = knob == 0 ? Engine::KeysVolume : Engine::KeysPan;
            m_engine->setLevel(level, value);
            l1 = SoundPanel::levelName(level, true);
        } else if (knob - 2 < rt::audio::Synth::ControlCount) {
            m_engine->setSoundControl(knob - 2, value);
            l1 = SoundPanel::controlName(knob - 2, true);
        } else {
            l1 = oled(QT_TR_NOOP("Knob %1")).arg(knob + 1);
        }
        showValue(false, value, l1);
    });
    connect(m_device, &MiniLabDevice::faderChanged, this, [this](int fader, int value) {
        m_surface->setFader(fader, value);
        // Faders 1-4: master volume, reverb, chorus, drums.
        static const Engine::Level levels[4] = {Engine::Master, Engine::Reverb, Engine::Chorus, Engine::Drums};
        if (fader >= 0 && fader < 4) {
            m_engine->setLevel(levels[fader], value);
            showValue(true, value, SoundPanel::levelName(levels[fader], true));
        } else if (fader >= 4 && fader < 9) {
            // A keyboard with more faders (KeyLab: 9): faders 5-9 are the volumes of loop layers 1-5.
            const int layer = fader - 4;
            const auto& layers = m_engine->looper().layers();
            if (layer < static_cast<int>(layers.size())) m_engine->loopSetMix(layer, value, layers[layer].pan);
            showValue(true, value, oled(QT_TR_NOOP("Layer %1 volume")).arg(layer + 1));
        } else {
            showValue(true, value, oled(QT_TR_NOOP("Fader %1")).arg(fader + 1));
        }
    });
    connect(m_device, &MiniLabDevice::encoderTurned, this, [this](int steps) {
        m_surface->encoderTurned(steps);
        if (m_engine->sounds().empty()) {
            sendDisplay(QStringLiteral("SectorRig"), oled(QT_TR_NOOP("No sounds")));
            showBriefly();
            return;
        }
        m_engine->step(steps);   // the display follows (soundChanged)
    });
    connect(m_device, &MiniLabDevice::encoderClicked, this, [this](bool down) {
        m_surface->setEncoderPressed(down);
        if (down) m_engine->nextCategory();
    });
    // Shift + Pads 4 to 8: Loop (undo), Stop, Play, Rec, Tap.
    connect(m_device, &MiniLabDevice::buttonChanged, this, [this](int button, bool down) {
        if (!down) return;
        m_surface->setTransport(transportName(button));
        if (m_page >= 0 && m_page < 3) {   // on the page of an instrument, its loop
            AudioLoopPanel* loop = m_rigs[static_cast<size_t>(m_page)]->loop();
            if (button == CS_BTN_RECORD) return loop->record();
            if (button == CS_BTN_PLAY) return loop->play();
            if (button == CS_BTN_STOP) return loop->stop();
            if (button == CS_BTN_LOOP) return loop->undo();
        }
        switch (button) {
        case CS_BTN_RECORD: m_engine->loopRecord(); break;
        case CS_BTN_PLAY: m_engine->loopTogglePlay(); break;
        case CS_BTN_STOP: m_engine->loopStop(); break;
        case CS_BTN_LOOP: m_engine->loopUndo(); break;
        case CS_BTN_TAP: {
            const int bpm = m_engine->tapTempo();
            sendDisplay(oled(QT_TR_NOOP("Tap tempo")), bpm ? QStringLiteral("%1 BPM").arg(bpm) : QStringLiteral("..."));
            showBriefly();
            break;
        }
        // The buttons under the KeyLab's display (labels: updateSoftLabels).
        case CS_BTN_SOFT1:
        case CS_BTN_SOFT2:
            if (m_engine->sounds().empty()) break;
            if (button == CS_BTN_SOFT1) m_engine->previousCategory();
            else m_engine->nextCategory();   // the display follows (soundChanged)
            break;
        case CS_BTN_SOFT3:
        case CS_BTN_SOFT4: {
            const auto& kits = m_engine->drumKits();
            if (kits.empty()) break;
            m_engine->stepKit(button == CS_BTN_SOFT3 ? -1 : 1);
            const int k = m_engine->currentKit();
            sendDisplay(oled(QT_TR_NOOP("Kit of the pads")),
                        k >= 0 && k < static_cast<int>(kits.size()) ? QString::fromStdString(kits[k].name) : QString());
            showBriefly();
            break;
        }
        case CS_BTN_SOFT5:
            m_fixedVelocity->toggle();   // the menu follows; the engine through it
            sendDisplay(oled(QT_TR_NOOP("Same loudness")), m_engine->fixedVelocity() ? oled(QT_TR_NOOP("On: velocity off"))
                                                                                       : oled(QT_TR_NOOP("Off: velocity on")));
            showBriefly();
            break;
        default:
            sendDisplay(QStringLiteral("SectorRig"), transportName(button));
            showBriefly();
            break;
        }
    });
    // Buttons of the KeyLab Essential mk3 the MiniLab does not have.
    connect(m_device, &MiniLabDevice::commandButton, this, [this](int command, bool down) {
        if (!down) return;
        QString line;
        switch (command) {
        case MiniLabDevice::Metronome: {
            const bool on = !m_engine->looper().metronome();
            m_engine->setMetronome(on);
            line = on ? oled(QT_TR_NOOP("Metronome on")) : oled(QT_TR_NOOP("Metronome off"));
            break;
        }
        case MiniLabDevice::Undo:
            line = m_engine->loopUndo() ? oled(QT_TR_NOOP("Last layer undone")) : oled(QT_TR_NOOP("Nothing to undo"));
            break;
        case MiniLabDevice::Redo:
            line = m_engine->loopRedo() ? oled(QT_TR_NOOP("Layer back")) : oled(QT_TR_NOOP("Nothing to redo"));
            break;
        case MiniLabDevice::Quantize: {
            const int q = m_engine->loopQuantize();
            line = q > 0 ? oled(QT_TR_NOOP("Layer quantized")) : q < 0 ? oled(QT_TR_NOOP("As played again")) : oled(QT_TR_NOOP("Nothing to quantize"));
            break;
        }
        case MiniLabDevice::Save:
            if (!saveProject(false)) return;
            line = oled(QT_TR_NOOP("Project saved"));
            break;
        default:
            return;   // Bank, Part: no role in SectorRig
        }
        m_surface->setTransport(line);
        sendDisplay(QStringLiteral("SectorRig"), line);
        showBriefly();
    });
    connect(m_device, &MiniLabDevice::noteChanged, this, [this](int note, int velocity, int channel) {
        if (channel == 10) return;   // pads outside the 16 known (decoded as padChanged)
        QElapsedTimer t;
        t.start();
        m_engine->keyNote(note, velocity);
        // A note handed to the synthesizer takes microseconds: more is worth a line in the diagnostic.
        if (m_diagnostic && t.nsecsElapsed() > 2000000)
            m_diagnostic->note(QStringLiteral("Synthesizer slow to take note %1: %2 ms").arg(note).arg(t.nsecsElapsed() / 1e6, 0, 'f', 1));
        m_surface->setNote(note, velocity);
    });
    connect(m_device, &MiniLabDevice::pitchBendChanged, this, [this](int value) {
        m_engine->pitchBend(value);
        m_surface->setPitchBend(value);
    });
    connect(m_device, &MiniLabDevice::controlChanged, this, [this](int, int cc, int value) {
        if (cc == 64 && m_page >= 0 && m_page < 3) {   // both hands on the guitar: the pedal of the keyboard is Rec
            const bool down = value >= 64;
            if (down && !m_pedalDown) m_rigs[static_cast<size_t>(m_page)]->loop()->record();
            m_pedalDown = down;
            return;
        }
        m_engine->control(cc, value);
        if (cc == 1) m_surface->setModulation(value);
        else if (cc == 64) m_surface->setSustain(value >= 64);
    });

    // Sounds -> display of the MiniLab: the sound chosen stays shown (it is the home screen).
    connect(m_engine, &Engine::soundChanged, this, [this](int index) {
        showHome();
        // A drum kit on the keys: each key shows its drum.
        QHash<int, QString> labels;
        const auto& list = m_engine->sounds();
        if (index >= 0 && index < static_cast<int>(list.size()) && list[index].isKit())
            for (int key = 0; key < 128; ++key)
                if (rt::audio::drumNoteName(key - rt::audio::kKitKeyOffset)) labels.insert(key, SoundPanel::drumName(key - rt::audio::kKitKeyOffset));
        m_surface->setKeyLabels(labels);
    });
    connect(m_engine, &Engine::stateChanged, this, [this] { showHome(); });
    connect(m_engine, &Engine::loopChanged, this, &MainWindow::showLoop);
    connect(m_engine, &Engine::loopChanged, this, &MainWindow::updateLoopPads);
    connect(m_engine, &Engine::loopChanged, this, &MainWindow::updateLamps);
    // The lamps of the transport buttons follow the loop; Metro (Tap on a MiniLab) beats with the metronome.
    m_lampTimer = new QTimer(this);
    m_lampTimer->setInterval(25);
    connect(m_lampTimer, &QTimer::timeout, this, &MainWindow::updateLamps);
    m_lampTimer->start();
    // Pads of a layer being recorded (or of the count-in) blink.
    m_blinkTimer = new QTimer(this);
    m_blinkTimer->setInterval(300);
    connect(m_blinkTimer, &QTimer::timeout, this, [this] {
        m_blink = !m_blink;
        updateLoopPads();
    });
    m_blinkTimer->start();
    connect(m_device, &MiniLabDevice::midiLogged, this, [this](bool in, const QByteArray& bytes, const QString& meaning) {
        if (m_diagnostic) m_diagnostic->log(in, bytes, meaning);
    });

    // Every change is kept in the session, 2 s after the last one.
    m_autosave = new QTimer(this);
    m_autosave->setSingleShot(true);
    m_autosave->setInterval(2000);
    connect(m_autosave, &QTimer::timeout, this, &MainWindow::saveSession);
    restoreSession();
    connect(m_engine, &Engine::loopChanged, this, &MainWindow::projectEdited);
    connect(m_engine, &Engine::levelChanged, this, &MainWindow::projectEdited);
    connect(m_engine, &Engine::soundChanged, this, &MainWindow::projectEdited);
    connect(m_engine, &Engine::kitChanged, this, &MainWindow::projectEdited);
    connect(m_engine, &Engine::soundControlChanged, this, &MainWindow::projectEdited);
    connect(m_engine, &Engine::takeChanged, this, &MainWindow::projectEdited);

    retranslate();
    goTo(-1);
    resize(1180, 900);
}

void MainWindow::goTo(int page) {
    if (m_page == static_cast<int>(Place::Vinyl) && page != m_page && !m_vinylPanel->mayLeave()) {
        for (int i = -1; i < kPlaces; ++i) m_places[static_cast<size_t>(i + 1)]->setChecked(i == m_page);
        return;
    }
    if (m_page >= 0 && m_page < 3) {
        m_rigs[static_cast<size_t>(m_page)]->stopRecording();   // it goes to the arrangement
        m_engine->audioLoop().finish();                         // the layer under way is kept, the loop goes on
    }
    m_page = page;
    if (page >= 0) {
        QSettings().setValue(QStringLiteral("window/place"), page);
        m_homeView->setCurrent(page);
    }
    if (page >= 0 && page < 3) m_rigs[static_cast<size_t>(page)]->activate();
    else m_engine->playRig(-1);   // the input is heard on the pages of its instruments only
    m_header->setVisible(page >= 0);
    m_pages->setCurrentIndex(page + 1);
    const bool keys = page == static_cast<int>(Place::Keys), arrange = page == static_cast<int>(Place::Arrange), album = page == static_cast<int>(Place::Album), vinyl = page == static_cast<int>(Place::Vinyl);
    if (page >= 0) {
        const QSize icon(38, 46);
        static std::array<QPixmap, kPlaces> icons;
        QPixmap& p = icons[static_cast<size_t>(page)];
        if (p.isNull()) p = QPixmap::fromImage(models::picture(static_cast<Place>(page), icon * 2));
        p.setDevicePixelRatio(2);
        m_pageIcon->setPixmap(p);
        m_pageName->setText(HomeView::placeName(page));
        m_pageInfo->setText(QString());
    }
    // The menus and the shortcuts belong to the page shown.
    m_loopMenu->menuAction()->setVisible(keys);
    m_keyboardMenu->menuAction()->setVisible(keys);
    m_arrangePanel->menu()->menuAction()->setVisible(arrange);
    m_albumPanel->menu()->menuAction()->setVisible(album);
    m_vinylPanel->menu()->menuAction()->setVisible(vinyl);
    for (QAction* a : m_loopMenu->actions()) a->setEnabled(keys);
    for (QAction* a : m_arrangePanel->menu()->actions()) a->setEnabled(arrange);
    for (QAction* a : m_albumPanel->menu()->actions()) a->setEnabled(album);
    for (QAction* a : m_vinylPanel->menu()->actions()) a->setEnabled(vinyl);
    if (vinyl) m_vinylPanel->refresh();        // some of them wait for a side
    for (QAction* a : {m_takeAction, m_exportTake, m_exportLoop, m_exportMidi, m_importPiece, m_importFolder, m_sfzInstruments, m_sfzLibraryAction}) {
        a->setVisible(keys);
        a->setEnabled(keys);
    }
    for (int i = -1; i < kPlaces; ++i) m_places[static_cast<size_t>(i + 1)]->setChecked(i == page);
    if (page < 0) m_homeView->setFocus();
    else m_pages->currentWidget()->setFocus();
    tickHeader();
}

void MainWindow::tickHeader() {
    if (m_page < 0) return;
    using State = rt::audio::Looper::State;
    const bool keys = m_page == static_cast<int>(Place::Keys), arrange = m_page == static_cast<int>(Place::Arrange), album = m_page == static_cast<int>(Place::Album), vinyl = m_page == static_cast<int>(Place::Vinyl);
    const auto& a = m_engine->arrange();
    const bool rig = m_page < 3;
    auto& audio = m_engine->audioLoop();
    if (!rig) audio.poll();   // its panel does it on the other pages
    m_stopLoop->setVisible((!keys && m_engine->looper().state() == State::Playing) || (!rig && audio.state() == rt::arrange::AudioLoop::State::Playing));
    m_loopToArrange->setVisible(keys);
    m_takeToArrange->setVisible(keys);
    m_loopToArrange->setEnabled(!m_engine->rendering() && !m_engine->looper().layers().empty());
    m_takeToArrange->setEnabled(!m_engine->rendering() && !m_engine->takeRecording() && !m_engine->lastTake().empty());
    m_playTracks->setVisible(!arrange && !album && !vinyl && a.length() > 0);
    m_toAlbum->setVisible(arrange);
    m_toAlbum->setEnabled(a.length() > 0);
    const QString text = a.playing() ? tr("■ Stop the tracks") : tr("▶ Play the tracks");
    if (m_playTracks->text() != text) m_playTracks->setText(text);
    m_toArrange->setVisible(!arrange && !vinyl);
    if (keys) m_pageInfo->setText(m_engine->rendering() ? tr("Writing it for the arrangement...") : QString());
}

void MainWindow::sendToArrangement(bool loop) {
    if (!loop) return m_engine->takeToArrangement(m_engine->lastTake(), 0, HomeView::placeName(static_cast<int>(Place::Keys)));
    int turns = 4;
    if (!Dialogs::askNumber(this, tr("The loop in the arrangement"), tr("How many times in a row?"), turns, 1, 64)) return;
    uint64_t skip = 0;
    const auto take = m_engine->loopTake(turns, skip);
    if (take.empty()) return Dialogs::warning(this, tr("The loop in the arrangement"), tr("The loop cannot be exported now (a recording is running?)."));
    m_engine->takeToArrangement(take, skip, HomeView::placeName(static_cast<int>(Place::Keys)));
}

namespace {

QString sessionFile() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty()) return QString();
    return QDir(dir).filePath(QStringLiteral("session.srig"));
}

QString projectsFolder() {
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty()) music = QDir::homePath();
    return QDir(music).filePath(QStringLiteral("SectorRig"));
}

// Written whole or not at all (a temporary file renamed at the end).
bool writeJson(const QString& path, const QJsonObject& o, QString& error) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        error = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    if (!f.commit()) {
        error = f.errorString();
        return false;
    }
    return true;
}

bool readJson(const QString& path, QJsonObject& o, QString& error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        error = f.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !d.isObject()) {
        error = pe.errorString();
        return false;
    }
    o = d.object();
    return true;
}

} // namespace

void MainWindow::projectEdited() {
    if (m_autosave) m_autosave->start();
}

void MainWindow::saveSession() {
    const QString path = sessionFile();
    // A session not given back yet (no sounds so far) is not overwritten with an empty one.
    if (path.isEmpty() || m_engine->projectPending()) return;
    QString error;
    writeJson(path, m_engine->projectData(), error);   // best effort: nothing to tell
}

void MainWindow::restoreSession() {
    m_projectPath = QSettings().value(QStringLiteral("project/path")).toString();
    QJsonObject o;
    QString error;
    const QString path = sessionFile();
    if (!path.isEmpty() && QFileInfo::exists(path) && readJson(path, o, error)) m_engine->loadProject(o, error);
}

void MainWindow::showTitle() {
    QString title = QStringLiteral("SectorRig %1").arg(QStringLiteral(SECTORRIG_VERSION_LABEL));
    if (!m_projectPath.isEmpty()) title = QFileInfo(m_projectPath).completeBaseName() + QStringLiteral(" - ") + title;
    setWindowTitle(title);
}

void MainWindow::newProject() {
    const bool something = !m_engine->looper().layers().empty() || !m_engine->lastTake().empty() || !m_engine->arrange().tracks().empty() || !m_engine->audioLoop().layers().empty();
    if (something && !Dialogs::confirm(this, tr("New project"),
                                       tr("The arrangement, the loop and the last recording will be cleared (the projects you saved and the "
                                          "sound files stay). Start a new project?"),
                                       tr("New project")))
        return;
    m_engine->newProject();
    m_projectPath.clear();
    QSettings().remove(QStringLiteral("project/path"));
    showTitle();
    saveSession();
}

void MainWindow::openProject() {
    QSettings s;
    const QString start = m_projectPath.isEmpty() ? projectsFolder() : QFileInfo(m_projectPath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Open a project"), start, tr("SectorRig and Ritournelle projects (*.srig *.rit *.ritournelle)"));
    if (path.isEmpty()) return;
    QJsonObject o;
    QString error;
    if (!readJson(path, o, error) || !m_engine->loadProject(o, error)) {
        Dialogs::warning(this, tr("Open a project"), tr("%1 cannot be opened: %2").arg(QDir::toNativeSeparators(path), error));
        return;
    }
    // A project of Ritournelle is imported: Save asks for a new file, so that Ritournelle can still read its own.
    m_projectPath = path.endsWith(QStringLiteral(".srig"), Qt::CaseInsensitive) ? path : QString();
    s.setValue(QStringLiteral("project/path"), m_projectPath);
    showTitle();
    saveSession();
}

bool MainWindow::saveProject(bool choosePath) {
    QString path = m_projectPath;
    if (choosePath || path.isEmpty()) {
        const QString start = path.isEmpty()
                                  ? QDir(projectsFolder()).filePath(tr("Project %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm"))) +
                                                                    QStringLiteral(".srig"))
                                  : path;
        QDir().mkpath(QFileInfo(start).absolutePath());
        path = QFileDialog::getSaveFileName(this, tr("Save the project"), start, tr("SectorRig projects (*.srig)"));
        if (path.isEmpty()) return false;
        if (!path.endsWith(QStringLiteral(".srig"), Qt::CaseInsensitive)) path += QStringLiteral(".srig");
    }
    QString error;
    if (!writeJson(path, m_engine->projectData(), error)) {
        Dialogs::warning(this, tr("Save the project"), tr("%1 cannot be written: %2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    m_projectPath = path;
    QSettings().setValue(QStringLiteral("project/path"), path);
    showTitle();
    m_status->setText(tr("Project saved: %1").arg(QDir::toNativeSeparators(path)));
    QTimer::singleShot(4000, this, &MainWindow::refreshStatus);
    return true;
}

// The mix joins the album, under the name of its project.
void MainWindow::mixToAlbum() {
    if (m_engine->rendering()) return;
    goTo(static_cast<int>(Place::Album));
    m_albumPanel->addMix(m_projectPath);
}

MainWindow::~MainWindow() {
    // What is there now comes back at the next launch.
    if (m_autosave) m_autosave->stop();
    saveSession();
    // The device gives its display back while this window is still whole (its signals reach this window).
    m_device->disconnect(this);
    delete m_device;
    m_device = nullptr;
    // Then the sound stops before the widgets that show it go.
    m_engine->disconnect(this);
    m_engine->disconnect(m_sounds);
    delete m_loop;          // its timer reads the loop
    m_loop = nullptr;
    for (auto& rig : m_rigs) { delete rig; rig = nullptr; }   // their timers read the input
    delete m_arrangePanel;  // its timer reads the arrangement
    m_arrangePanel = nullptr;
    delete m_albumPanel;
    m_albumPanel = nullptr;
    delete m_vinylPanel;
    m_vinylPanel = nullptr;
    delete m_scores;        // its timer reads the score being played
    m_scores = nullptr;
    delete m_sfzLibrary;    // stops what it was installing (it adds to the engine's list)
    m_sfzLibrary = nullptr;
    delete m_engine;
    m_engine = nullptr;
}

void MainWindow::startDevice() {
    AudioOutputDialog::applySaved(m_engine);   // the output chosen, before the sound opens
    m_engine->start();
    m_device->start();
    refreshStatus();
    if (MiniLabDevice::compiledBackends().isEmpty()) showProblem(QStringLiteral("No MIDI system available"));
    QTimer::singleShot(3000, m_updater, &Updater::checkAtStartup);
}

void MainWindow::buildMenus() {
    m_fileMenu = menuBar()->addMenu(QString());
    m_newProject = m_fileMenu->addAction(QString(), this, &MainWindow::newProject);
    m_newProject->setShortcut(QKeySequence::New);
    m_openProject = m_fileMenu->addAction(QString(), this, &MainWindow::openProject);
    m_openProject->setShortcut(QKeySequence::Open);
    m_saveProject = m_fileMenu->addAction(QString(), this, [this] { saveProject(false); });
    m_saveProject->setShortcut(QKeySequence::Save);
    m_saveProjectAs = m_fileMenu->addAction(QString(), this, [this] { saveProject(true); });
    m_saveProjectAs->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    m_fileMenu->addSeparator();
    m_takeAction = m_fileMenu->addAction(QString(), this, [this] { m_loop->toggleTake(); });
    m_takeAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    m_exportTake = m_fileMenu->addAction(QString(), this, [this] { m_loop->exportTake(); });
    m_exportTake->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    m_exportLoop = m_fileMenu->addAction(QString(), this, [this] { m_loop->exportLoop(); });
    m_exportMidi = m_fileMenu->addAction(QString(), this, [this] {
        if (m_engine->looper().layers().empty()) {
            Dialogs::information(this, tr("Export the loop as MIDI"), tr("There is no loop to export."));
            return;
        }
        QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
        if (music.isEmpty()) music = QDir::homePath();
        const QString start = QDir(QDir(music).filePath(QStringLiteral("SectorRig")))
                                  .filePath(tr("Loop %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm"))) + QStringLiteral(".mid"));
        QDir().mkpath(QFileInfo(start).absolutePath());
        QString path = QFileDialog::getSaveFileName(this, tr("Export the loop as MIDI"), start, tr("MIDI files (*.mid)"));
        if (path.isEmpty()) return;
        if (!path.endsWith(QStringLiteral(".mid"), Qt::CaseInsensitive)) path += QStringLiteral(".mid");
        QString error;
        if (!m_engine->exportLoopMidi(path, error))
            Dialogs::warning(this, tr("Export the loop as MIDI"), tr("%1 cannot be written: %2").arg(QDir::toNativeSeparators(path), error));
    });
    m_fileMenu->addSeparator();
    m_importPiece = m_fileMenu->addAction(QString(), this, [this] {
        goTo(static_cast<int>(Place::Keys));
        m_tabs->setCurrentWidget(m_scores);
        m_scores->askImport();
    });
    m_importPiece->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_importFolder = m_fileMenu->addAction(QString(), this, [this] {
        goTo(static_cast<int>(Place::Keys));
        m_tabs->setCurrentWidget(m_scores);
        m_scores->askImportFolder();
    });
    m_importFolder->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
    m_fileMenu->addSeparator();
    m_audioOutput = m_fileMenu->addAction(QString(), this, [this] {
        AudioOutputDialog d(m_engine, this);
        d.exec();
        refreshStatus();
    });
    m_sfzInstruments = m_fileMenu->addAction(QString(), this, [this] {
        SfzDialog d(m_engine, this);
        d.exec();
        if (d.libraryWanted()) showSfzLibrary();
    });
    m_sfzLibraryAction = m_fileMenu->addAction(QString(), this, &MainWindow::showSfzLibrary);
    m_fileMenu->addSeparator();
    m_quit = m_fileMenu->addAction(QString(), this, [] { QApplication::closeAllWindows(); });
    m_quit->setShortcut(QKeySequence::Quit);
    m_quit->setMenuRole(QAction::QuitRole);

    m_placesMenu = menuBar()->addMenu(QString());
    auto* places = new QActionGroup(this);
    for (int i = -1; i < kPlaces; ++i) {
        QAction* a = m_placesMenu->addAction(QString(), this, [this, i] { goTo(i); });
        a->setCheckable(true);
        a->setShortcut(i < 0 ? QKeySequence(Qt::Key_Escape) : QKeySequence(static_cast<int>(Qt::CTRL) | (static_cast<int>(Qt::Key_1) + i)));
        places->addAction(a);
        m_places[static_cast<size_t>(i + 1)] = a;
        if (i < 0) m_placesMenu->addSeparator();
    }
    m_keyboardMenu = menuBar()->addMenu(QString());
    m_reconnectAction = m_keyboardMenu->addAction(QString(), m_device, &MiniLabDevice::rescan);
    m_diagnosticAction = m_keyboardMenu->addAction(QString(), this, &MainWindow::openDiagnostic);
    m_diagnosticAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    // Which keyboard, when several are plugged in (one is found by itself otherwise).
    m_controllerMenu = m_keyboardMenu->addMenu(QString());
    m_controllers = new QActionGroup(this);
    const auto addController = [this](int family) {
        QAction* a = m_controllerMenu->addAction(QString());
        a->setCheckable(true);
        a->setData(family);
        m_controllers->addAction(a);
        connect(a, &QAction::triggered, this, [this, family] {
            QSettings().setValue(QStringLiteral("device/preferred"), family);
            m_device->setPreferredFamily(family);
        });
        return a;
    };
    m_controllerAuto = addController(0);
    m_controllerMenu->addSeparator();
    m_controllerMiniLab = addController(CS_FAMILY_MINILAB3);
    m_controllerMiniLab37 = addController(CS_FAMILY_MINILAB37);
    m_controllerKeyLab = addController(CS_FAMILY_KEYLAB_ESSENTIAL_MK3);
    m_controllerKeyLabMk3 = addController(CS_FAMILY_KEYLAB_MK3);
    {
        const int preferred = QSettings().value(QStringLiteral("device/preferred"), 0).toInt();
        for (QAction* a : m_controllers->actions())
            if (a->data().toInt() == preferred) a->setChecked(true);
        m_device->setPreferredFamily(preferred);
    }
    connect(m_controllerMenu, &QMenu::aboutToShow, this, &MainWindow::refreshControllerMenu);   // "(plugged in)" up to date
    m_keyboardMenu->addSeparator();
    m_showNames = m_keyboardMenu->addAction(QString());
    m_showNames->setCheckable(true);
    m_showNames->setChecked(QSettings().value(QStringLiteral("keys/showNames"), false).toBool());
    m_surface->setShowNoteNames(m_showNames->isChecked());
    m_scores->setShowNames(m_showNames->isChecked());
    connect(m_showNames, &QAction::toggled, this, [this](bool on) {
        m_surface->setShowNoteNames(on);
        m_scores->setShowNames(on);
        QSettings().setValue(QStringLiteral("keys/showNames"), on);
    });
    m_fixedVelocity = m_keyboardMenu->addAction(QString());
    m_fixedVelocity->setCheckable(true);
    m_fixedVelocity->setChecked(m_engine->fixedVelocity());
    connect(m_fixedVelocity, &QAction::toggled, m_engine, &Engine::setFixedVelocity);

    // Loop: the same as its panel and the MiniLab's Shift + Pads, with keys of the computer.
    m_loopMenu = menuBar()->addMenu(QString());
    m_loopRecord = m_loopMenu->addAction(QString(), m_engine, &Engine::loopRecord);
    m_loopRecord->setShortcut(QKeySequence(Qt::Key_R));
    // The space bar: on the Scores tab with a piece, pause and play again; elsewhere the loop.
    m_loopPlay = m_loopMenu->addAction(QString(), this, [this] {
        if (m_tabs->currentWidget() == m_scores && m_scores->hasScore()) m_scores->playOrStop();
        else m_engine->loopTogglePlay();
    });
    m_loopPlay->setShortcut(QKeySequence(Qt::Key_Space));
    m_loopUndo = m_loopMenu->addAction(QString(), m_engine, &Engine::loopUndo);
    m_loopUndo->setShortcut(QKeySequence::Undo);
    m_loopRedo = m_loopMenu->addAction(QString(), m_engine, &Engine::loopRedo);
    m_loopRedo->setShortcut(QKeySequence::Redo);
    m_loopQuantize = m_loopMenu->addAction(QString(), m_engine, &Engine::loopQuantize);
    m_loopQuantize->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    m_loopMenu->addSeparator();
    m_loopClear = m_loopMenu->addAction(QString(), this, [this] { m_loop->askClear(); });
    m_loopMenu->addSeparator();
    m_loopCopy = m_loopMenu->addAction(QString(), this, [this] { m_loop->copySelection(); });
    m_loopCopy->setShortcut(QKeySequence::Copy);
    m_loopPaste = m_loopMenu->addAction(QString(), this, [this] { m_loop->paste(); });
    m_loopPaste->setShortcut(QKeySequence::Paste);
    m_loopDuplicate = m_loopMenu->addAction(QString(), this, [this] { m_loop->duplicateSelection(); });
    m_loopRemoveBlock = m_loopMenu->addAction(QString(), this, [this] { m_loop->removeSelection(); });
    m_loopRemoveBlock->setShortcut(QKeySequence::Delete);

    menuBar()->addMenu(m_arrangePanel->menu());
    menuBar()->addMenu(m_albumPanel->menu());
    menuBar()->addMenu(m_vinylPanel->menu());

    // Language: "Automatic" (the system's) then every language in its own name.
    m_languageMenu = menuBar()->addMenu(QString());
    m_languages = new QActionGroup(this);
    m_languages->setExclusive(true);
    m_systemLanguage = m_languageMenu->addAction(QString());
    m_systemLanguage->setCheckable(true);
    m_systemLanguage->setData(QString());
    m_languages->addAction(m_systemLanguage);
    m_languageMenu->addSeparator();
    const QString saved = Translation::setting();
    m_systemLanguage->setChecked(saved.isEmpty());
    for (const rt::core::Language& l : rt::core::languages()) {
        QAction* a = m_languageMenu->addAction(l.nativeName);
        a->setCheckable(true);
        a->setData(l.code);
        a->setChecked(saved == l.code);
        m_languages->addAction(a);
    }
    connect(m_languages, &QActionGroup::triggered, this, [this](QAction* a) { chooseLanguage(a->data().toString()); });
    m_languageMenu->addSeparator();
    m_translate = m_languageMenu->addAction(QString(), this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kTranslating))); });

    m_helpMenu = menuBar()->addMenu(QString());
    m_checkUpdates = m_helpMenu->addAction(QString(), this, [this] { m_updater->check(false); });
    m_autoUpdates = m_helpMenu->addAction(QString());
    m_autoUpdates->setCheckable(true);
    m_autoUpdates->setChecked(Updater::autoCheckEnabled());
    connect(m_autoUpdates, &QAction::toggled, this, [](bool on) { Updater::setAutoCheckEnabled(on); });
    m_helpMenu->addSeparator();
    m_site = m_helpMenu->addAction(QString(), this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kSite))); });
    m_report = m_helpMenu->addAction(QString(), this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kIssues))); });
    m_about = m_helpMenu->addAction(QString(), this, &MainWindow::about);
    m_about->setMenuRole(QAction::AboutRole);
}

void MainWindow::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QMainWindow::changeEvent(e);
}

void MainWindow::retranslate() {
    showTitle();
    m_title->setText(tr("MIDI keyboard"));
    m_back->setText(tr("◀ Instruments"));
    m_back->setToolTip(tr("Back to the choice of the instrument (Esc)"));
    m_toArrange->setText(tr("Arrangements ▶"));
    m_toAlbum->setText(tr("Put the mix in the album ▶"));
    m_loopToArrange->setText(tr("Loop → arrangement"));
    m_loopToArrange->setToolTip(tr("Puts the loop, played as many times as you say, on a track of the arrangement."));
    m_takeToArrange->setText(tr("Recording → arrangement"));
    m_takeToArrange->setToolTip(tr("Puts the last recording on a track of the arrangement."));
    m_stopLoop->setText(tr("■ Stop the loop"));
    m_placesMenu->setTitle(tr("&Instruments"));
    m_places[0]->setText(tr("&Choose an instrument"));
    for (int i = 0; i < kPlaces; ++i) m_places[static_cast<size_t>(i + 1)]->setText(HomeView::placeName(i));
    if (m_page >= 0) m_pageName->setText(HomeView::placeName(m_page));
    tickHeader();
    m_reconnect->setText(tr("Reconnect"));
    m_reconnect->setToolTip(tr("Closes the connection to the keyboard and searches for it again."));
    refreshHint();
    m_fileMenu->setTitle(tr("&File"));
    m_takeAction->setText(tr("&Record / stop recording"));
    m_exportTake->setText(tr("&Export the recording..."));
    m_exportLoop->setText(tr("Export the &loop..."));
    m_newProject->setText(tr("&New project..."));
    m_openProject->setText(tr("&Open a project..."));
    m_saveProject->setText(tr("&Save the project"));
    m_saveProjectAs->setText(tr("Save the project &as..."));
    m_exportMidi->setText(tr("Export the loop as &MIDI..."));
    m_importPiece->setText(tr("&Import a piece (MIDI, MusicXML)..."));
    m_importFolder->setText(tr("Import a &folder of pieces..."));
    m_tabs->setTabText(0, tr("Loop"));
    m_tabs->setTabText(1, tr("Scores"));
    m_audioOutput->setText(tr("Sound o&utput and latency..."));
    m_sfzInstruments->setText(tr("SF&Z instruments..."));
    m_sfzLibraryAction->setText(tr("Free SFZ instruments (li&brary)..."));
    m_quit->setText(tr("&Quit"));
    m_keyboardMenu->setTitle(tr("&Keyboard"));
    m_reconnectAction->setText(tr("&Reconnect"));
    m_diagnosticAction->setText(tr("MIDI &diagnostic..."));
    refreshControllerMenu();
    m_showNames->setText(tr("Show the &names of the notes on the keys"));
    m_fixedVelocity->setText(tr("Same &loudness for every key (velocity off)"));
    m_fixedVelocity->setToolTip(tr("For beginners: every key and pad plays at the same loudness, however hard it is struck."));
    m_loopMenu->setTitle(tr("L&oop"));
    m_loopRecord->setText(tr("&Record (loop, then a new layer)"));
    m_loopUndo->setText(tr("&Undo the last layer"));
    m_loopRedo->setText(tr("&Redo the layer undone"));
    m_loopQuantize->setText(tr("&Quantize the last layer (again: as played)"));
    m_loopClear->setText(tr("&Clear the loop..."));
    m_loopCopy->setText(tr("Cop&y the selected block"));
    m_loopPaste->setText(tr("P&aste it after the copied block"));
    m_loopDuplicate->setText(tr("Dup&licate the selected block..."));
    m_loopRemoveBlock->setText(tr("Remove the selected &block"));
    m_loopPlay->setText(m_engine->looper().state() == rt::audio::Looper::State::Playing ? tr("&Stop the loop") : tr("&Play the loop"));
    m_languageMenu->setTitle(tr("&Language"));
    m_systemLanguage->setText(tr("Automatic (language of the system)"));
    m_translate->setText(tr("Help translate SectorRig..."));
    m_helpMenu->setTitle(tr("&Help"));
    m_checkUpdates->setText(tr("Check for &updates..."));
    m_site->setText(tr("SectorRig &website (downloads)"));
    m_autoUpdates->setText(tr("Check for updates at start-up"));
    m_report->setText(tr("&Report a problem..."));
    m_about->setText(tr("&About SectorRig"));
    refreshStatus();
    // The display speaks the new language too.
    if (m_device->isConnected()) showHome();
}

void MainWindow::refreshControllerMenu() {
    m_controllerMenu->setTitle(tr("&Controller"));
    const QStringList present = m_device->devicesPresent();
    const auto label = [&present](const QString& name, auto is) {
        for (const QString& p : present)
            if (is(p)) return tr("%1 (plugged in: %2)").arg(name, p);
        return name;
    };
    m_controllerAuto->setText(tr("&Automatic (the MiniLab 3 first when several are plugged in)"));
    m_controllerMiniLab->setText(label(QStringLiteral("Arturia &MiniLab 3"), [](const QString& p) { return p == QLatin1String("MiniLab 3"); }));
    m_controllerMiniLab37->setText(label(QStringLiteral("Arturia MiniLab 3&7"), [](const QString& p) { return p == QLatin1String("MiniLab 37"); }));
    m_controllerKeyLab->setText(label(QStringLiteral("Arturia &KeyLab Essential mk3"), [](const QString& p) {
        return p.startsWith(QLatin1String("KeyLab Essential")) && p.endsWith(QLatin1String("mk3"));
    }));
    m_controllerKeyLabMk3->setText(label(QStringLiteral("Arturia KeyLab mk&3"), [](const QString& p) {
        return p.startsWith(QLatin1String("KeyLab ")) && !p.contains(QLatin1String("Essential")) && p.endsWith(QLatin1String("mk3"));
    }));
}

void MainWindow::updateLamps() {
    if (!m_device->isConnected()) {
        m_lampsSent.clear();   // all sent again on the next connection
        return;
    }
    const rt::audio::Looper& lp = m_engine->looper();
    const rt::audio::Looper::State st = lp.state();
    const bool playing = st == rt::audio::Looper::State::Playing || st == rt::audio::Looper::State::RecordingFirst;
    const bool recording = st == rt::audio::Looper::State::Armed || st == rt::audio::Looper::State::RecordingFirst || lp.recordingLayer() >= 0;
    const bool metronome = lp.metronome();
    // The beat: lit the first fifth of each beat of a loop in bars that plays, with the metronome on.
    bool beat = metronome;
    const rt::audio::LoopGrid& g = lp.loopGrid();
    const unsigned rate = m_engine->sampleRate();
    if (metronome && st == rt::audio::Looper::State::Playing && lp.hasGrid() && rate && lp.length() && g.bpm > 0) {
        const double beatFrames = rate * 60.0 / g.bpm;
        const double at = lp.position() * lp.length();
        beat = std::fmod(at, beatFrames) < beatFrames * 0.2;
    }
    const auto dim = [](QColor c) { return QColor(c.red() / 6, c.green() / 6, c.blue() / 6); };
    const QColor green(0, 255, 0), red(255, 0, 0), white(230, 230, 230), orange(255, 110, 0);
    const bool minilab = m_device->family() == CS_FAMILY_MINILAB3 || m_device->family() == CS_FAMILY_MINILAB37;
    const QList<QPair<int, QColor>> lamps = {
        {CS_BTN_PLAY, playing ? green : dim(green)},
        {CS_BTN_RECORD, recording ? red : dim(red)},
        {CS_BTN_STOP, st == rt::audio::Looper::State::Stopped ? white : dim(white)},
        {CS_BTN_LOOP, dim(orange)},
        // The MiniLabs have no Metro lamp: their Tap lamp beats; the KeyLabs' Metro does, Tap stays dim.
        {CS_BTN_TAP, minilab && beat ? white : dim(white)},
        {CS_BTN_METRONOME, beat ? white : (metronome ? dim(white) : QColor(0, 0, 0))},
        {CS_BTN_UNDO, lp.layers().empty() ? QColor(0, 0, 0) : dim(white)},
        {CS_BTN_REDO, lp.canRedo() ? dim(white) : QColor(0, 0, 0)},
        {CS_BTN_SAVE, dim(white)},
    };
    // The buttons under a KeyLab's display: their labels, and their lamps (lit when on, dim when labelled).
    const int soft = m_device->softButtonCount();
    QStringList labels;
    unsigned active = 0;
    if (soft > 0) {
        // Kept in ASCII capitals and short: the keyboard shows 5 characters a button (8 on a KeyLab mk3).
        labels = {QStringLiteral("<FAM"), QStringLiteral("FAM>"), QStringLiteral("<KIT"), QStringLiteral("KIT>")};
        if (soft >= 8) labels << QStringLiteral("VELO") << QString() << QString() << QString();
        if (m_engine->fixedVelocity()) active |= 1u << 4;
        m_device->setSoftLabels(labels, active);
    }
    QList<QPair<int, QColor>> all = lamps;
    for (int i = 0; i < soft && i < labels.size(); ++i)
        all.append({CS_BTN_SOFT1 + i, (active >> i) & 1u ? white : (labels[i].isEmpty() ? QColor(0, 0, 0) : dim(white))});
    for (const auto& l : all) {
        const QRgb rgb = l.second.rgb();
        if (m_lampsSent.value(l.first, 0x01000000) == rgb) continue;   // unchanged: nothing sent
        m_lampsSent.insert(l.first, rgb);
        m_device->setButtonLight(l.first, l.second);
    }
}

void MainWindow::refreshHint() {
    QSettings settings;
    const bool on = m_device->isConnected();
    const int family = on ? m_device->family() : settings.value(QStringLiteral("device/lastFamily"), 0).toInt();
    const int pads = on ? m_device->padCount() : settings.value(QStringLiteral("device/lastPads"), 16).toInt();
    if (family == CS_FAMILY_KEYLAB_ESSENTIAL_MK3 || family == CS_FAMILY_KEYLAB_MK3) {
        const QString padsText = pads == 12 ? tr("Pads 1 to 8: drums; 9 to 12: one pad per loop layer (1 to 4), press to record, mute or hear, "
                                                 "hold to remove.")
                                            : tr("Pads of bank A: drums; bank B: one pad per loop layer, press to record, mute or hear, "
                                                 "hold to remove.");
        m_hint->setText(tr("Main encoder: turn to change the sound, press for the next family. %1 "
                           "Knobs 1 and 2: volume and pan of the keys, 3 to 8: the sound. Faders 1 to 4: volume, reverb, chorus, "
                           "drums; 5 to 9: volume of loop layers 1 to 5. Record, Play, Stop: the loop; Undo: its last layer, Redo: "
                           "brings it back; Quantize: the last layer on the beat (again: as played); Metronome: on or off; "
                           "Tap: tempo; Save: the project. Buttons under the display: family before or after, drum kit "
                           "before or after (KeyLab mk3: and the same loudness for every key).").arg(padsText));
    } else if (family == CS_FAMILY_MINILAB37) {
        m_hint->setText(tr("Main encoder: turn to change the sound, press for the next family. Pads of bank A: drums; bank B: one pad "
                           "per loop layer, press to record, mute or hear, hold to remove. Faders: volume, reverb, chorus, drums. "
                           "Knobs 1 and 2: volume and pan of the keys, 3 to 8: the sound. Transport pads: Record and Play/Stop "
                           "for the loop, Loop undoes its last layer, Metro: the metronome, Tap: tempo."));
    } else {
        m_hint->setText(tr("Main encoder: turn to change the sound, press for the next family. Pads of bank A: drums. "
                           "Faders: volume, reverb, chorus, drums. Knobs 1 and 2: volume and pan of the keys. "
                           "Loop: Shift + Pad 7 records, Shift + Pad 6 plays or stops, Shift + Pad 4 undoes; "
                           "pads of bank B (Shift + Pad 2): one pad per layer, press to record, mute or hear, hold to remove. "
                           "Notes repeating by themselves? The MiniLab's arpeggiator is on: Shift + Pad 1 turns it off."));
    }
}

void MainWindow::refreshStatus() {
    QString text;
    if (!m_device->isConnected()) {
        text = tr("Looking for your keyboard (MiniLab 3, MiniLab 37, KeyLab Essential mk3 or KeyLab mk3)... Plug it in with its USB cable.");
        if (!m_problem.isEmpty()) text += QStringLiteral("\n") + m_problem;
    } else if (m_device->wrongMode()) {
        if (m_device->family() == CS_FAMILY_MINILAB3)
            text = tr("Your %1 is not in DAW mode: press Shift + Pad 3 until its display shows DAW.").arg(m_device->modelName());
        else if (m_device->family() == CS_FAMILY_MINILAB37)
            text = tr("Your %1 is not in DAW mode: press Shift + the Prog pad until its display shows DAW.").arg(m_device->modelName());
        else
            text = tr("Your %1 is not in its DAW program: choose DAW with its Prog button, or click Reconnect.").arg(m_device->modelName());
    } else {
        text = tr("%1 connected.").arg(m_device->modelName());
        const auto& id = m_device->identity();
        if (id.valid) text += QLatin1Char(' ') + tr("Firmware %1.").arg(QString::fromStdString(id.versionString()));
        if (!m_device->canDisplay()) text += QLatin1Char(' ') + tr("Its display and lights cannot be reached (no MIDI output).");
    }
    m_status->setText(text);
    m_status->setAccessibleName(text);
}

void MainWindow::showProblem(const QString& message) {
    // Errors of the MIDI system are technical: the usual ones get an explanation.
    if (message.contains(QLatin1String("openPort"), Qt::CaseInsensitive))
        m_problem = tr("The keyboard seems to be used by another program: close the other music software (Analog Lab, your DAW...) "
                       "then click Reconnect.");
    else if (message.contains(QLatin1String("No MIDI system"), Qt::CaseInsensitive))
        m_problem = tr("No MIDI system is available on this computer.");
    else
        m_problem = tr("MIDI problem: %1").arg(message);
    if (m_diagnostic) m_diagnostic->note(QStringLiteral("Problem: %1").arg(message));
    refreshStatus();
}

QString MainWindow::oled(const char* source) const {
    const QString t = tr(source);
    return rt::device::readsOnOled(t.toStdString()) ? t : QString::fromUtf8(source);
}

void MainWindow::sendDisplay(const QString& line1, const QString& line2) {
    m_device->showText(line1, line2);
    m_surface->setDisplayText(QString::fromStdString(rt::device::toOledAscii(line1.toStdString())),
                              QString::fromStdString(rt::device::toOledAscii(line2.toStdString())));
}

void MainWindow::showHome() {
    m_home->stop();
    const auto& sounds = m_engine->sounds();
    const int i = m_engine->currentSound();
    if (i >= 0 && i < static_cast<int>(sounds.size())) {
        // Family and number on the first line, the name of the sound on the second.
        sendDisplay(QStringLiteral("%1 %2").arg(SoundPanel::familyName(sounds[i].category(), true)).arg(i + 1),
                    QString::fromStdString(sounds[i].name));
        return;
    }
    sendDisplay(QStringLiteral("SectorRig"), m_engine->state() == Engine::State::Ready || m_engine->state() == Engine::State::Off
                                                   ? oled(QT_TR_NOOP("Ready to play"))
                                                   : oled(QT_TR_NOOP("No sound output")));
}

void MainWindow::showLoop() {
    const auto& lp = m_engine->looper();
    using State = rt::audio::Looper::State;
    // While recording, the state stays on the display; otherwise it is shown for a moment.
    const bool recording = lp.state() == State::Armed || lp.state() == State::RecordingFirst || lp.overdubbing();
    sendDisplay(oled(QT_TR_NOOP("Loop")), LoopPanel::stateLine(lp, true));
    if (recording) m_home->stop();
    else showBriefly();
    const bool playing = lp.state() == State::Playing;
    m_loopPlay->setText(playing ? tr("&Stop the loop") : tr("&Play the loop"));
}

void MainWindow::showValue(bool fader, int value, const QString& line1) {
    m_device->showValue(fader, value, line1, QString::number(value));
    m_surface->setDisplayText(QString::fromStdString(rt::device::toOledAscii(line1.toStdString())), QString::number(value));
    showBriefly();
}

void MainWindow::showBriefly() { m_home->start(); }

void MainWindow::lightPads() {
    for (int i = 0; i < 8; ++i) {
        m_device->setPadColor(i, padColor(i));
        m_surface->setPadColor(i, padColor(i));
    }
    for (QColor& c : m_loopPadSent) c = QColor();   // the keyboard was (re)connected: send them all again
    updateLoopPads();
}

QColor MainWindow::loopPadColor(int slot) const {
    const auto& lp = m_engine->looper();
    using State = rt::audio::Looper::State;
    const int channel = slot + 1;
    const int idx = lp.layerOnChannel(channel);
    // Recording here, or waiting for the first note of a loop started from this pad: blinking.
    if ((idx >= 0 && idx == lp.recordingLayer()) || lp.armedChannel() == channel) {
        if (lp.countingIn()) return m_blink ? QColor(255, 140, 0) : QColor(40, 20, 0);
        return m_blink ? QColor(255, 0, 0) : QColor(40, 0, 0);
    }
    if (idx < 0) return QColor(18, 18, 18);   // free: barely lit
    QColor c = TrackView::layerColor(channel);
    if (lp.layers()[idx].muted || lp.state() == State::Stopped)
        c = QColor(c.red() / 8, c.green() / 8, c.blue() / 8);
    return c;
}

void MainWindow::updateLoopPads() {
    for (int slot = 0; slot < 8; ++slot) {
        const QColor c = loopPadColor(slot);
        m_surface->setPadColor(8 + slot, c);
        if (c == m_loopPadSent[slot]) continue;
        m_loopPadSent[slot] = c;
        m_device->setPadColor(8 + slot, c);
    }
}

QString MainWindow::transportName(int button) const {
    switch (button) {
    case CS_BTN_PLAY: return oled(QT_TR_NOOP("Play"));
    case CS_BTN_STOP: return oled(QT_TR_NOOP("Stop"));
    case CS_BTN_RECORD: return oled(QT_TR_NOOP("Record"));
    case CS_BTN_LOOP: return oled(QT_TR_NOOP("Loop"));
    case CS_BTN_TAP: return oled(QT_TR_NOOP("Tap tempo"));
    case CS_BTN_REWIND: return oled(QT_TR_NOOP("Rewind"));
    case CS_BTN_FORWARD: return oled(QT_TR_NOOP("Forward"));
    case CS_BTN_BACK: return oled(QT_TR_NOOP("Back"));
    default:
        if (button >= CS_BTN_SOFT1 && button <= CS_BTN_SOFT8) return oled(QT_TR_NOOP("Button %1")).arg(button - CS_BTN_SOFT1 + 1);
        return QString::number(button);
    }
}

void MainWindow::chooseLanguage(const QString& code) {
    Translation::setSetting(code);
    Translation::apply(rt::core::resolveLanguage(code));
}

void MainWindow::openDiagnostic() {
    if (!m_diagnostic) {
        m_diagnostic = new DiagnosticDialog(m_device, this);
        m_diagnostic->setAttribute(Qt::WA_DeleteOnClose);
        m_diagnostic->setAudioInfo([this] { return m_engine ? m_engine->audioReport() : QString(); });
    }
    m_diagnostic->show();
    m_diagnostic->raise();
    m_diagnostic->activateWindow();
}

void MainWindow::about() {
    QMessageBox box(this);
    box.setWindowTitle(tr("About SectorRig"));
    box.setIconPixmap(QIcon(QStringLiteral(":/images/sectorrig.png")).pixmap(96, 96));
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<h3>SectorRig %1</h3>").arg(QStringLiteral(SECTORRIG_VERSION_LABEL)) +
                tr("<p>By %1. Download page: %2</p>")
                    .arg(QStringLiteral("Luigi LAPLACE"), QStringLiteral("<a href=\"%1\">%1</a>").arg(QString::fromLatin1(kSite))) +
                tr("<p>Based on Ritournelle: %1</p>").arg(QStringLiteral("<a href=\"%1\">%1</a>").arg(QStringLiteral("https://github.com/Luigi084/Ritournelle"))) +
                tr("<p>Free software for guitar, bass, voice and keyboard: amplifiers and pedals, sounds, loops, mixing desk and master.</p>"
                   "<p>Licence: GNU GPL version 3 or later. Source code and downloads: %1</p>"
                   "<p>Uses Qt (LGPL), FluidSynth (LGPL), labsupport by Simon Peter (BSD-2-Clause), RtMidi by Gary P. Scavone "
                   "(MIT-like licence), miniaudio by David Reid (public domain), and the GeneralUser GS sounds by "
                   "S. Christian Collins. "
                   "MiniLab and KeyLab are trademarks of Arturia; SectorRig is not affiliated with Arturia.</p>")
                    .arg(QStringLiteral("<a href=\"%1\">%1</a>").arg(QString::fromLatin1(rt::core::kWebsite))));
    QPushButton* close = box.addButton(tr("Close"), QMessageBox::AcceptRole);
    box.setDefaultButton(close);
    box.setEscapeButton(close);
    box.exec();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (!e->mimeData()->hasUrls()) return;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile() && (ScorePanel::canImport(u.toLocalFile()) || ArrangePanel::canImport(u.toLocalFile()))) {
            e->acceptProposedAction();
            return;
        }
}

void MainWindow::dropEvent(QDropEvent* e) {
    QStringList scores, sounds;
    for (const QUrl& u : e->mimeData()->urls()) {
        if (!u.isLocalFile()) continue;
        if (ScorePanel::canImport(u.toLocalFile())) scores << u.toLocalFile();
        else if (ArrangePanel::canImport(u.toLocalFile())) sounds << u.toLocalFile();
    }
    if (scores.isEmpty() && sounds.isEmpty()) return;
    e->acceptProposedAction();
    if (!sounds.isEmpty() && m_page == static_cast<int>(Place::Album)) return m_albumPanel->addFiles(sounds);
    if (!sounds.isEmpty() && m_page == static_cast<int>(Place::Vinyl)) return m_vinylPanel->addFiles(sounds);
    if (!sounds.isEmpty()) {
        goTo(static_cast<int>(Place::Arrange));
        m_arrangePanel->importFiles(sounds);
        return;
    }
    goTo(static_cast<int>(Place::Keys));
    m_tabs->setCurrentWidget(m_scores);
    m_scores->importFiles(scores);
}

void MainWindow::showSfzLibrary() {
    if (!m_sfzLibrary) m_sfzLibrary = new SfzLibraryDialog(m_engine, this);
    m_sfzLibrary->show();
    m_sfzLibrary->raise();
    m_sfzLibrary->activateWindow();
}
