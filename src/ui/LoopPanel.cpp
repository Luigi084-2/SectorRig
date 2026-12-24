// SPDX-License-Identifier: GPL-3.0-or-later
#include "LoopPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSlider>
#include <QEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <iterator>

#include "Dialogs.h"
#include "ExportDialog.h"
#include "TrackView.h"
#include "VuMeter.h"
#include "device/OledText.h"

using rt::audio::Engine;
using rt::audio::LoopGrid;
using rt::audio::Looper;

namespace {

QString pick(const char* source, bool forDisplay) {
    const QString t = LoopPanel::tr(source);
    if (!forDisplay || rt::device::readsOnOled(t.toStdString())) return t;
    return QString::fromUtf8(source);
}

QString seconds(double s) { return QString::number(s, 'f', 1); }

const int kBarChoices[] = {1, 2, 4, 8};

} // namespace

LoopPanel::LoopPanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_box = new QGroupBox;
    outer->addWidget(m_box);
    auto* lay = new QVBoxLayout(m_box);

    // Transport, then how the next loop is made.
    auto* row = new QHBoxLayout;
    m_record = new QPushButton;
    m_play = new QPushButton;
    m_undo = new QPushButton;
    m_clear = new QPushButton;
    QFont bold = m_record->font();
    bold.setBold(true);
    m_record->setFont(bold);
    m_play->setFont(bold);
    row->addWidget(m_record);
    row->addWidget(m_play);
    row->addWidget(m_undo);
    row->addWidget(m_clear);
    row->addSpacing(16);
    m_modeLabel = new QLabel;
    m_mode = new QComboBox;
    m_modeLabel->setBuddy(m_mode);
    m_tempoLabel = new QLabel;
    m_tempo = new QSpinBox;
    m_tempo->setRange(40, 240);
    m_tempoLabel->setBuddy(m_tempo);
    m_bars = new QComboBox;
    m_metronome = new QCheckBox;
    m_together = new QCheckBox;
    row->addWidget(m_modeLabel);
    row->addWidget(m_mode);
    row->addWidget(m_tempoLabel);
    row->addWidget(m_tempo);
    row->addWidget(m_bars);
    row->addWidget(m_metronome);
    row->addWidget(m_together);
    row->addStretch(1);
    lay->addLayout(row);

    m_state = new QLabel;
    m_state->setWordWrap(true);
    lay->addWidget(m_state);

    // Tracks and meter.
    auto* view = new QHBoxLayout;
    m_tracks = new TrackView(m_engine->looper());
    m_meter = new VuMeter;
    view->addWidget(m_tracks, 1);
    view->addWidget(m_meter);
    lay->addLayout(view, 1);

    // Recording to a file: everything played, then written in the format chosen.
    m_takeBox = new QGroupBox;
    outer->addWidget(m_takeBox);
    auto* takeRow = new QHBoxLayout(m_takeBox);
    m_take = new QPushButton;
    m_take->setFont(bold);
    m_takeTime = new QLabel;
    m_takeTime->setMinimumWidth(60);
    m_exportTake = new QPushButton;
    m_exportLoop = new QPushButton;
    takeRow->addWidget(m_take);
    takeRow->addWidget(m_takeTime);
    takeRow->addWidget(m_exportTake);
    takeRow->addWidget(m_exportLoop);
    takeRow->addStretch(1);
    connect(m_take, &QPushButton::clicked, this, &LoopPanel::toggleTake);
    connect(m_exportTake, &QPushButton::clicked, this, &LoopPanel::exportTake);
    connect(m_exportLoop, &QPushButton::clicked, this, &LoopPanel::exportLoop);
    connect(m_engine, &Engine::takeChanged, this, &LoopPanel::refreshTake);
    connect(m_engine, &Engine::stateChanged, this, &LoopPanel::refreshTake);

    connect(m_record, &QPushButton::clicked, m_engine, &Engine::loopRecord);
    connect(m_play, &QPushButton::clicked, m_engine, &Engine::loopTogglePlay);
    connect(m_undo, &QPushButton::clicked, m_engine, &Engine::loopUndo);
    connect(m_clear, &QPushButton::clicked, this, &LoopPanel::askClear);
    connect(m_mode, &QComboBox::currentIndexChanged, this, &LoopPanel::gridEdited);
    connect(m_tempo, &QSpinBox::valueChanged, this, &LoopPanel::gridEdited);
    connect(m_bars, &QComboBox::currentIndexChanged, this, &LoopPanel::gridEdited);
    connect(m_together, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updating) m_engine->setLoopsTogether(on);
    });
    connect(m_metronome, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updating) m_engine->setMetronome(on);
    });
    connect(m_tracks, &TrackView::muteToggled, this, [this](int layer) {
        const auto& layers = m_engine->looper().layers();
        if (layer >= 0 && layer < static_cast<int>(layers.size())) m_engine->loopMute(layer, !layers[layer].muted);
    });
    connect(m_tracks, &TrackView::removeRequested, this, [this](int layer) {
        if (Dialogs::confirm(this, tr("Loop"), tr("Remove layer %1 (%2)?").arg(layer + 1).arg(m_tracks->layerName(layer)), tr("Remove")))
            m_engine->loopRemove(layer);
    });
    connect(m_tracks, &TrackView::clipMoved, this, [this](int layer, int clip, int toUnit) {
        m_engine->loopMoveClip(layer, clip, toUnit);
    });
    connect(m_tracks, &TrackView::duplicateRequested, this, &LoopPanel::duplicate);
    connect(m_tracks, &TrackView::copyRequested, this, [this](int layer, int clip) {
        m_tracks->select(layer, clip);
        copySelection();
    });
    connect(m_tracks, &TrackView::pasteRequested, this, &LoopPanel::paste);
    connect(m_tracks, &TrackView::removeClipRequested, this, [this](int layer, int clip) {
        m_tracks->select(layer, clip);
        removeSelection();
    });
    connect(m_tracks, &TrackView::mixRequested, this, &LoopPanel::editMix);
    connect(m_tracks, &TrackView::trimRequested, this, [this](int layer, uint32_t start, uint32_t end) {
        m_engine->loopSetTrim(layer, start, end);
    });
    connect(m_engine, &Engine::loopChanged, this, &LoopPanel::refresh);

    // Play head, recording time and meter, 25 times a second.
    m_timer = new QTimer(this);
    m_timer->setInterval(40);
    connect(m_timer, &QTimer::timeout, this, &LoopPanel::tick);
    m_timer->start();

    retranslate();
}

void LoopPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void LoopPanel::retranslate() {
    m_updating = true;
    m_box->setTitle(tr("Loop"));
    m_record->setText(tr("Rec"));
    m_record->setToolTip(tr("Record a loop, then a new layer over it (R; on the MiniLab: Shift + Pad 7)"));
    m_play->setToolTip(tr("Play or stop the loop (Space; on the MiniLab: Shift + Pad 6)"));
    m_undo->setText(tr("Undo"));
    m_undo->setToolTip(tr("Remove the layer being recorded, or the last one (Ctrl+Z; on the MiniLab: Shift + Pad 4)"));
    m_clear->setText(tr("Clear..."));
    m_clear->setToolTip(tr("Remove the whole loop"));
    m_modeLabel->setText(tr("&Next loop:"));
    m_mode->clear();
    m_mode->addItem(tr("Free"));
    m_mode->addItem(tr("In bars"));
    m_mode->setToolTip(tr("Free: the loop lasts until you close it. In bars: a bar of count-in, then the loop records "
                          "the number of bars chosen and closes by itself."));
    m_tempoLabel->setText(tr("&Tempo:"));
    m_tempo->setSuffix(tr(" BPM"));
    m_tempo->setToolTip(tr("Beats per minute (Tap tempo: Shift + Pad 8 on the MiniLab, tapped in time)"));
    m_bars->clear();
    for (int b : kBarChoices) m_bars->addItem(b == 1 ? tr("1 bar") : tr("%1 bars").arg(b));
    m_metronome->setText(tr("&Metronome"));
    m_metronome->setToolTip(tr("A click on every beat while a loop in bars plays"));
    m_together->setText(tr("With the &instruments"));
    m_together->setToolTip(tr("One loop with the other: they start and stop together, and a new one is made on the bars or the turns of the one that is there."));
    m_takeBox->setTitle(tr("Recording to a file"));
    m_take->setToolTip(tr("Records everything you play (keys, pads and loop) until you click again (Ctrl+R)"));
    m_exportTake->setText(tr("Export the recording..."));
    m_exportTake->setToolTip(tr("Writes the last recording as FLAC, Ogg Opus or MP3 (Ctrl+E)"));
    m_exportLoop->setText(tr("Export the loop..."));
    m_exportLoop->setToolTip(tr("Writes the loop, played a number of times, as FLAC, Ogg Opus or MP3"));
    m_updating = false;
    refresh();
    refreshTake();
}

void LoopPanel::gridEdited() {
    if (m_updating) return;
    LoopGrid g = m_engine->looper().grid();
    g.bars = m_mode->currentIndex() == 1;
    g.bpm = m_tempo->value();
    const int i = m_bars->currentIndex();
    if (i >= 0 && i < static_cast<int>(std::size(kBarChoices))) g.barCount = kBarChoices[i];
    m_engine->setLoopGrid(g);
}

QString LoopPanel::stateLine(const Looper& looper, bool forDisplay) {
    const int layers = static_cast<int>(looper.layers().size());
    switch (looper.state()) {
    case Looper::State::Empty:
        return pick(QT_TR_NOOP("No loop"), forDisplay);
    case Looper::State::Armed:
        return pick(QT_TR_NOOP("Play to record"), forDisplay);
    case Looper::State::RecordingFirst:
        return pick(QT_TR_NOOP("Recording"), forDisplay);
    case Looper::State::Playing:
        if (looper.countingIn()) return pick(QT_TR_NOOP("Count-in"), forDisplay);
        if (looper.overdubbing()) return pick(QT_TR_NOOP("Recording layer %1"), forDisplay).arg(looper.recordingLayer() + 1);
        return pick(QT_TR_NOOP("Playing, layers: %1"), forDisplay).arg(layers);
    case Looper::State::Stopped:
        return pick(QT_TR_NOOP("Stopped, layers: %1"), forDisplay).arg(layers);
    }
    return QString();
}

void LoopPanel::toggleTake() {
    if (m_engine->takeRecording()) m_engine->stopTake();
    else m_engine->startTake();
    refreshTake();
}

void LoopPanel::exportTake() {
    if (m_engine->takeRecording()) m_engine->stopTake();
    ExportDialog::run(window(), m_engine, ExportDialog::Recording);
}

void LoopPanel::exportLoop() { ExportDialog::run(window(), m_engine, ExportDialog::Loop); }

void LoopPanel::refreshTake() {
    const bool on = m_engine->takeRecording();
    m_take->setText(on ? tr("Stop recording") : tr("Record"));
    m_take->setStyleSheet(on ? QStringLiteral("QPushButton { color: #d02020; }") : QString());
    m_take->setEnabled(on || m_engine->state() == Engine::State::Ready);
    double secs = 0;
    if (on) secs = m_engine->takeSeconds();
    else if (!m_engine->lastTake().empty()) secs = static_cast<double>(m_engine->lastTake().length) / m_engine->lastTake().rate;
    const int t = static_cast<int>(secs);
    m_takeTime->setText(on || secs > 0 ? QStringLiteral("%1:%2").arg(t / 60).arg(t % 60, 2, 10, QLatin1Char('0')) : QString());
    m_exportTake->setEnabled(!m_engine->lastTake().empty() || on);
    m_exportLoop->setEnabled(!m_engine->looper().layers().empty() && !on);
}

void LoopPanel::copySelection() {
    int layer = -1, clip = -1;
    if (!m_tracks->selection(layer, clip)) return;
    const auto& l = m_engine->looper().layers()[layer];
    m_copyChannel = l.channel;
    m_copyUnit = l.clips[clip];
    m_tracks->setCanPaste(true);
}

void LoopPanel::paste() {
    const Looper& lp = m_engine->looper();
    if (m_copyChannel < 0 || !lp.canArrange()) return;
    const int layer = lp.layerOnChannel(m_copyChannel);
    if (layer < 0) {   // its layer was removed
        m_copyChannel = m_copyUnit = -1;
        m_tracks->setCanPaste(false);
        return;
    }
    // After the copied block (or the last one of its layer, if it was moved away), on the first free place.
    const auto& clips = lp.layers()[layer].clips;
    auto it = std::find(clips.begin(), clips.end(), m_copyUnit);
    const int clip = it != clips.end() ? static_cast<int>(it - clips.begin()) : static_cast<int>(clips.size()) - 1;
    const std::vector<int> before = clips;
    if (m_engine->loopDuplicate(layer, clip, 1) != 1) {
        Dialogs::information(this, tr("Loop"), tr("No room left for another block (the loop is at its longest)."));
        return;
    }
    const auto& after = lp.layers()[layer].clips;
    for (int k = 0; k < static_cast<int>(after.size()); ++k)
        if (std::find(before.begin(), before.end(), after[k]) == before.end()) m_tracks->select(layer, k);   // the new one
}

void LoopPanel::duplicateSelection() {
    int layer = -1, clip = -1;
    if (m_tracks->selection(layer, clip)) duplicate(layer, clip);
}

void LoopPanel::duplicate(int layer, int clip) {
    if (!m_engine->looper().canArrange()) return;
    int times = 1;
    if (!Dialogs::askNumber(this, tr("Duplicate"), tr("How many copies of this block, placed one after the other after it?"), times, 1, 64))
        return;
    const int made = m_engine->loopDuplicate(layer, clip, times);
    if (made < times)
        Dialogs::information(this, tr("Loop"), tr("%1 copies made out of %2: the loop is at its longest.").arg(made).arg(times));
}

void LoopPanel::removeSelection() {
    int layer = -1, clip = -1;
    if (!m_tracks->selection(layer, clip) || !m_engine->looper().canArrange()) return;
    if (m_engine->looper().layers()[layer].clips.size() == 1) {   // its last block: the whole layer
        if (!Dialogs::confirm(this, tr("Loop"), tr("Remove layer %1 (%2)?").arg(layer + 1).arg(m_tracks->layerName(layer)), tr("Remove")))
            return;
    }
    m_engine->loopRemoveClip(layer, clip);
    m_tracks->select(-1, -1);
}

void LoopPanel::editMix(int layer) {
    const auto& layers = m_engine->looper().layers();
    if (layer < 0 || layer >= static_cast<int>(layers.size())) return;
    const int channel = layers[layer].channel;
    const int volume0 = layers[layer].volume, pan0 = layers[layer].pan;
    // Applied while the sliders move; Cancel puts it back.
    QDialog d(this);
    d.setWindowTitle(tr("Layer %1: %2").arg(layer + 1).arg(m_tracks->layerName(layer)));
    auto* lay = new QVBoxLayout(&d);
    auto* form = new QFormLayout;
    auto* volume = new QSlider(Qt::Horizontal);
    volume->setRange(0, 127);
    volume->setValue(volume0);
    volume->setMinimumWidth(260);
    auto* volumeText = new QLabel;
    auto* pan = new QSlider(Qt::Horizontal);
    pan->setRange(0, 127);
    pan->setValue(pan0);
    auto* panText = new QLabel;
    auto* vrow = new QHBoxLayout;
    vrow->addWidget(volume, 1);
    vrow->addWidget(volumeText);
    auto* prow = new QHBoxLayout;
    prow->addWidget(pan, 1);
    prow->addWidget(panText);
    form->addRow(tr("&Volume:"), vrow);
    form->addRow(tr("&Pan:"), prow);
    lay->addLayout(form);
    auto* buttons = new QDialogButtonBox;
    QPushButton* ok = buttons->addButton(tr("OK"), QDialogButtonBox::AcceptRole);
    buttons->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    ok->setDefault(true);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    const auto apply = [&] {
        volumeText->setText(QStringLiteral("%1 %").arg(std::lround(volume->value() * 100.0 / 127.0)));
        const int v = pan->value();
        panText->setText(v == 64 ? tr("centre") : v < 64 ? tr("left %1").arg(64 - v) : tr("right %1").arg(v - 64));
        const int idx = m_engine->looper().layerOnChannel(channel);
        if (idx >= 0) m_engine->loopSetMix(idx, volume->value(), pan->value());
    };
    connect(volume, &QSlider::valueChanged, &d, apply);
    connect(pan, &QSlider::valueChanged, &d, apply);
    apply();
    if (d.exec() != QDialog::Accepted) {
        const int idx = m_engine->looper().layerOnChannel(channel);
        if (idx >= 0) m_engine->loopSetMix(idx, volume0, pan0);
    }
}

void LoopPanel::askClear() {
    if (m_engine->looper().state() == Looper::State::Empty) return;
    if (Dialogs::confirm(this, tr("Loop"), tr("Remove the whole loop and all its layers?"), tr("Remove")))
        m_engine->loopClear();
}

void LoopPanel::refresh() {
    if (m_copyChannel >= 0 && m_engine->looper().layerOnChannel(m_copyChannel) < 0) {   // its layer is gone
        m_copyChannel = m_copyUnit = -1;
        m_tracks->setCanPaste(false);
    }
    if (m_exportLoop) m_exportLoop->setEnabled(!m_engine->looper().layers().empty() && !m_engine->takeRecording());
    const Looper& lp = m_engine->looper();
    const bool playing = lp.state() == Looper::State::Playing;
    const bool empty = lp.state() == Looper::State::Empty;
    m_play->setText(playing ? tr("Stop") : tr("Play"));
    m_play->setEnabled(playing || lp.state() == Looper::State::Stopped || lp.state() == Looper::State::RecordingFirst);
    m_undo->setEnabled(!empty);
    m_clear->setEnabled(!empty);
    m_record->setEnabled(!(lp.full() && !lp.overdubbing() && (playing || lp.state() == Looper::State::Stopped)));
    const bool recording = lp.state() == Looper::State::Armed || lp.state() == Looper::State::RecordingFirst || lp.overdubbing();
    m_record->setStyleSheet(recording ? QStringLiteral("QPushButton { color: #d02020; }") : QString());

    // How the next loop is made: set before it exists.
    m_updating = true;
    const LoopGrid& g = lp.grid();
    m_mode->setCurrentIndex(g.bars ? 1 : 0);
    m_tempo->setValue(g.bpm);
    for (int i = 0; i < static_cast<int>(std::size(kBarChoices)); ++i)
        if (kBarChoices[i] == g.barCount) m_bars->setCurrentIndex(i);
    m_metronome->setChecked(lp.metronome());
    m_together->setChecked(m_engine->loopsTogether());
    m_updating = false;
    m_mode->setEnabled(empty);
    m_tempo->setEnabled(empty && g.bars);
    m_bars->setEnabled(empty && g.bars);
    m_tempoLabel->setEnabled(empty && g.bars);
    m_metronome->setEnabled(g.bars || lp.hasGrid());
    tick();
}

void LoopPanel::tick() {
    const Looper& lp = m_engine->looper();
    QString text;
    switch (lp.state()) {
    case Looper::State::Empty:
        text = lp.grid().bars
                   ? tr("Press Rec (Shift + Pad 7 on the MiniLab): a bar of count-in, then %1 recorded at %2 BPM.")
                         .arg(lp.grid().barCount == 1 ? tr("1 bar") : tr("%1 bars").arg(lp.grid().barCount))
                         .arg(lp.grid().bpm)
                   : tr("Press Rec (Shift + Pad 7 on the MiniLab) to record a loop.");
        break;
    case Looper::State::Armed:
        text = tr("Ready: the recording starts with the first note you play.");
        break;
    case Looper::State::RecordingFirst:
        text = tr("Recording the loop: %1 s. Press Rec or Play at the end of the phrase to close the loop.")
                   .arg(seconds(lp.recordedSeconds()));
        break;
    case Looper::State::Playing:
        if (lp.countingIn())
            text = tr("Count-in: get ready, the recording starts on the next bar.");
        else if (lp.overdubbing())
            text = tr("Recording layer %1 over the loop (%2 s). Press Rec to keep it, Undo to drop it.")
                       .arg(lp.recordingLayer() + 1)
                       .arg(seconds(lp.lengthSeconds()));
        else
            text = tr("Playing: loop of %1 s, layers: %2. Press Rec to add a layer.")
                       .arg(seconds(lp.lengthSeconds()))
                       .arg(static_cast<int>(lp.layers().size()));
        break;
    case Looper::State::Stopped:
        text = tr("Stopped: loop of %1 s, layers: %2. Press Play to hear it again.")
                   .arg(seconds(lp.lengthSeconds()))
                   .arg(static_cast<int>(lp.layers().size()));
        break;
    }
    if (m_state->text() != text) m_state->setText(text);
    m_tracks->update();
    float l = 0, r = 0;
    m_engine->takePeaks(l, r);
    m_meter->setPeaks(l, r);
    if (m_engine->takeRecording()) refreshTake();
}
