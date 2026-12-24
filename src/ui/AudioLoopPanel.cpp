// SPDX-License-Identifier: GPL-3.0-or-later
#include "AudioLoopPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

#include "Dialogs.h"
#include "TimelineView.h"

using rt::arrange::AudioLoop;
using State = AudioLoop::State;

// A line for each layer: mute, name, volume, its sound with the play head, remove.
class AudioLoopPanel::Lanes : public QWidget {
public:
    static constexpr int kRow = 30, kLeft = 252;
    explicit Lanes(AudioLoopPanel* panel) : m_panel(panel), m_loop(panel->m_loop) { setMouseTracking(true); }
    void sizeUp() {
        const int h = std::max<int>(1, static_cast<int>(m_loop.layers().size())) * kRow;
        if (h != height()) setFixedHeight(h);
        update();
    }

private:
    QRectF muteAt(int i) const { return {6, i * kRow + 5.0, 22, 20}; }
    QRectF volumeAt(int i) const { return {150, i * kRow + 4.0, 90, 22}; }
    QRectF removeAt(int i) const { return {width() - 28.0, i * kRow + 5.0, 22, 20}; }
    int rowAt(QPointF p) const { const int i = static_cast<int>(p.y()) / kRow; return i >= 0 && i < static_cast<int>(m_loop.layers().size()) ? i : -1; }
    void setVolume(int i, double x) {
        const QRectF r = volumeAt(i);
        m_loop.setVolume(m_loop.layers()[static_cast<size_t>(i)].id, static_cast<float>(std::clamp((x - r.left()) / r.width(), 0.0, 1.0) * 1.5));
        emit m_panel->changed();
        update();
    }
    void mousePressEvent(QMouseEvent* e) override {
        const int i = rowAt(e->position());
        if (i < 0 || e->button() != Qt::LeftButton) return;
        const auto& l = m_loop.layers()[static_cast<size_t>(i)];
        if (muteAt(i).contains(e->position())) { m_loop.setMute(l.id, !l.sound->mute.load()); emit m_panel->changed(); update(); }
        else if (removeAt(i).contains(e->position())) { m_loop.remove(l.id); m_panel->refresh(); emit m_panel->changed(); }
        else if (volumeAt(i).adjusted(-4, 0, 4, 0).contains(e->position())) { m_volume = i; setVolume(i, e->position().x()); }
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (m_volume >= 0 && m_volume < static_cast<int>(m_loop.layers().size())) return setVolume(m_volume, e->position().x());
        const int i = rowAt(e->position());
        setCursor(i >= 0 && (muteAt(i).contains(e->position()) || removeAt(i).contains(e->position()) || volumeAt(i).contains(e->position())) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }
    void mouseReleaseEvent(QMouseEvent*) override { m_volume = -1; }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        const int i = rowAt(e->position());
        if (i >= 0 && volumeAt(i).contains(e->position())) { m_loop.setVolume(m_loop.layers()[static_cast<size_t>(i)].id, 1); emit m_panel->changed(); update(); }
        else mousePressEvent(e);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor(0x17, 0x19, 0x1f));
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        const auto& layers = m_loop.layers();
        if (layers.empty()) {
            p.setPen(QColor(0x8d, 0x95, 0xa3));
            p.drawText(rect().adjusted(12, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText(AudioLoopPanel::tr("Rec, play, Rec again: it goes round. Then each Rec puts a layer over it, with the guitar, the bass or the voice."), Qt::ElideRight, width() - 24));
            return;
        }
        const State state = m_loop.state();
        const int64_t length = m_loop.length();
        const bool first = state == State::First;
        // While the first one is recorded nobody knows its length: it fills the line, faster and slower.
        const int64_t shown = first ? std::max<int64_t>(m_loop.position() * 5 / 4, rt::arrange::kRate * 4) : length;
        const double left = kLeft, right = width() - 36.0, w = right - left;
        for (int i = 0; i < static_cast<int>(layers.size()); ++i) {
            const auto& l = layers[static_cast<size_t>(i)];
            const bool mute = l.sound->mute.load(), rec = i + 1 == static_cast<int>(layers.size()) && (first || state == State::Overdub);
            const QColor c = sourceColor(l.source);
            const double top = i * kRow;
            p.setPen(Qt::NoPen);
            p.setBrush(rec ? QColor(0x4a, 0x1d, 0x1d) : i % 2 ? QColor(0x1d, 0x20, 0x27) : QColor(0x21, 0x25, 0x2d));
            p.drawRect(QRectF(0, top, width(), kRow - 1));
            p.setBrush(c);
            p.drawRect(QRectF(0, top, 3, kRow - 1));
            p.setPen(QPen(QColor(0, 0, 0, 140), 1));
            p.setBrush(mute ? QColor(0xff, 0x6b, 0x57) : QColor(0x44, 0x4b, 0x57));
            p.drawRoundedRect(muteAt(i), 4, 4);
            p.setPen(mute ? QColor(0x14, 0x14, 0x14) : QColor(0xe9, 0xea, 0xee));
            p.drawText(muteAt(i), Qt::AlignCenter, QStringLiteral("M"));
            p.setPen(QColor(0xe9, 0xea, 0xee));
            p.drawText(QRectF(36, top, 108, kRow), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(QStringLiteral("%1. %2").arg(i + 1).arg(QString::fromStdString(l.name)), Qt::ElideRight, 108));
            const QRectF v = volumeAt(i);
            const double at = v.left() + v.width() * std::min(1.0, l.sound->volume.load() / 1.5);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x3a, 0x40, 0x4b));
            p.drawRoundedRect(QRectF(v.left(), v.center().y() - 2, v.width(), 4), 2, 2);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(v.left(), v.center().y() - 2, at - v.left(), 4), 2, 2);
            p.setBrush(QColor(0xe9, 0xea, 0xee));
            p.drawEllipse(QPointF(at, v.center().y()), 5, 5);
            // Its sound.
            QColor wave = c.lighter(125);
            wave.setAlpha(mute ? 70 : 230);
            p.setPen(wave);
            p.setRenderHint(QPainter::Antialiasing, false);
            const int64_t bins = l.sound->room / AudioLoop::kPeak;
            for (int x = 0; x < static_cast<int>(w) && shown > 0; ++x) {
                const auto a = static_cast<int64_t>(x / w * static_cast<double>(shown) / AudioLoop::kPeak), b = static_cast<int64_t>((x + 1) / w * static_cast<double>(shown) / AudioLoop::kPeak);
                float top1 = 0;
                for (int64_t k = a; k <= std::min(b, bins); ++k) top1 = std::max(top1, l.sound->peaks[static_cast<size_t>(k)].load(std::memory_order_relaxed));
                const int h = static_cast<int>(std::min(1.0f, std::sqrt(top1)) * (kRow - 6) / 2), mid = static_cast<int>(top) + kRow / 2;
                p.drawLine(static_cast<int>(left) + x, mid - h, static_cast<int>(left) + x, mid + h);
            }
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QColor(0x8d, 0x95, 0xa3));
            p.drawText(removeAt(i), Qt::AlignCenter, QStringLiteral("✕"));
        }
        if (shown > 0 && state != State::Stopped) {
            const double x = left + w * static_cast<double>(m_loop.position()) / static_cast<double>(shown);
            p.setPen(QPen(first || state == State::Overdub ? QColor(0xff, 0x4d, 0x3d) : QColor(0xf4, 0xf4, 0xf6), 1.6));
            p.drawLine(QPointF(x, 0), QPointF(x, height()));
        }
    }
    AudioLoopPanel* m_panel;
    AudioLoop& m_loop;
    int m_volume = -1;
};

AudioLoopPanel::AudioLoopPanel(rt::audio::Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine), m_loop(engine->audioLoop()) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 2, 0, 0);
    lay->setSpacing(4);
    auto* bar = new QHBoxLayout;
    m_title = new QLabel;
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_record = new QPushButton;
    m_play = new QPushButton;
    m_undo = new QPushButton;
    m_redo = new QPushButton;
    m_clear = new QPushButton;
    m_length = new QComboBox;
    m_tempoLabel = new QLabel;
    m_tempo = new QDoubleSpinBox;
    m_tempo->setRange(30, 300);
    m_tempo->setDecimals(1);
    m_tempo->installEventFilter(this);
    m_tempoLabel->setBuddy(m_tempo);
    m_click = new QCheckBox;
    m_onSound = new QCheckBox;
    m_together = new QCheckBox;
    m_state = new QLabel;
    m_send = new QPushButton;
    for (QWidget* w : std::initializer_list<QWidget*>{m_title, m_record, m_play, m_undo, m_redo, m_clear, m_length, m_tempoLabel, m_tempo, m_click, m_onSound, m_together}) bar->addWidget(w);
    bar->addWidget(m_state, 1);
    bar->addWidget(m_send);
    lay->addLayout(bar);
    m_lanes = new Lanes(this);
    m_scroll = new QScrollArea;
    m_scroll->setWidget(m_lanes);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lay->addWidget(m_scroll);

    connect(m_record, &QPushButton::clicked, this, &AudioLoopPanel::record);
    connect(m_play, &QPushButton::clicked, this, &AudioLoopPanel::play);
    connect(m_undo, &QPushButton::clicked, this, &AudioLoopPanel::undo);
    connect(m_redo, &QPushButton::clicked, this, &AudioLoopPanel::redo);
    connect(m_clear, &QPushButton::clicked, this, &AudioLoopPanel::askClear);
    connect(m_send, &QPushButton::clicked, this, &AudioLoopPanel::send);
    connect(m_length, &QComboBox::activated, this, &AudioLoopPanel::gridEdited);
    connect(m_tempo, &QDoubleSpinBox::valueChanged, this, &AudioLoopPanel::gridEdited);
    connect(m_click, &QCheckBox::toggled, this, &AudioLoopPanel::gridEdited);
    connect(m_onSound, &QCheckBox::toggled, this, &AudioLoopPanel::gridEdited);
    connect(m_together, &QCheckBox::toggled, this, [this](bool on) { if (!m_filling) m_engine->setLoopsTogether(on); refresh(); });
    // Only on this page (the children of the page have them too): see RigPanel.
    const auto key = [this](const QKeySequence& k, void (AudioLoopPanel::*what)()) {
        auto* s = new QShortcut(k, parentWidget() ? parentWidget() : this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        s->setAutoRepeat(false);
        connect(s, &QShortcut::activated, this, what);
    };
    key(Qt::Key_R, &AudioLoopPanel::record);
    key(Qt::Key_Space, &AudioLoopPanel::play);
    key(QKeySequence::Undo, &AudioLoopPanel::undo);
    // Both: Qt's own is one or the other according to the system.
    key(QKeySequence(Qt::CTRL | Qt::Key_Y), &AudioLoopPanel::redo);
    key(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), &AudioLoopPanel::redo);
    retranslate();
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &AudioLoopPanel::tick);
    m_timer.start();
    refresh();
}

// R, Space, Ctrl+Z and Ctrl+Y play the loop even while the cursor is in the tempo.
bool AudioLoopPanel::eventFilter(QObject* o, QEvent* e) {
    if (o == m_tempo && e->type() == QEvent::ShortcutOverride) {
        const auto* k = static_cast<QKeyEvent*>(e);
        const bool plain = !(k->modifiers() & ~Qt::ShiftModifier);
        if ((plain && (k->key() == Qt::Key_R || k->key() == Qt::Key_Space)) || k->matches(QKeySequence::Undo) || (k->modifiers() == Qt::ControlModifier && k->key() == Qt::Key_Y) || (k->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) && k->key() == Qt::Key_Z)) {
            e->ignore();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

void AudioLoopPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

// The three pages show one loop and one set of choices.
void AudioLoopPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    m_filling = true;
    const QSettings s;
    m_length->setCurrentIndex(std::max(0, m_length->findData(s.value(QStringLiteral("loop/bars"), 0).toInt())));
    m_click->setChecked(s.value(QStringLiteral("loop/click"), true).toBool());
    m_onSound->setChecked(s.value(QStringLiteral("loop/onSound"), false).toBool());
    m_tempo->setValue(m_engine->arrange().bpm());
    m_together->setChecked(m_engine->loopsTogether());
    m_filling = false;
    gridEdited();
    refresh();
}

void AudioLoopPanel::retranslate() {
    m_title->setText(tr("Loop"));
    m_undo->setText(tr("Undo"));
    m_undo->setToolTip(tr("Takes away the last layer (Ctrl+Z)"));
    m_redo->setText(tr("Redo"));
    m_redo->setToolTip(tr("Brings it back"));
    m_clear->setText(tr("Clear"));
    m_record->setToolTip(tr("Records the loop, closes it, then puts a layer over it (R, the pedal of the keyboard, or its Rec button)"));
    m_play->setToolTip(tr("Space"));
    const int i = m_length->currentIndex();
    m_filling = true;
    m_length->clear();
    m_length->addItem(tr("Free length"), 0);
    for (const int n : {1, 2, 4, 8, 16}) m_length->addItem(n == 1 ? tr("1 bar") : tr("%1 bars").arg(n), n);
    m_length->setCurrentIndex(std::max(0, i));
    m_filling = false;
    m_length->setToolTip(tr("Free: Rec closes the loop. In bars: a bar of count-in, then the loop closes by itself."));
    m_length->setAccessibleName(tr("Length of the loop"));
    m_tempoLabel->setText(tr("Tempo:"));
    m_tempo->setToolTip(tr("The same as in the arrangements"));
    m_click->setText(tr("Metronome"));
    m_onSound->setText(tr("At the first note"));
    m_onSound->setToolTip(tr("After Rec, the recording waits for you to play."));
    m_together->setText(tr("With the keyboard"));
    m_together->setToolTip(tr("One loop with the other: they start and stop together, and a new one is made on the bars or the turns of the one that is there."));
    m_send->setText(tr("Loop → arrangement"));
    m_send->setToolTip(tr("Puts each layer on a track of the arrangement, as many times in a row as you say."));
    refresh();
}

void AudioLoopPanel::gridEdited() {
    const bool bars = m_length->currentData().toInt() > 0;
    for (QWidget* w : std::initializer_list<QWidget*>{m_tempoLabel, m_tempo, m_click}) w->setVisible(bars);
    m_onSound->setVisible(!bars);
    if (m_filling) return;
    QSettings s;
    s.setValue(QStringLiteral("loop/bars"), m_length->currentData());
    s.setValue(QStringLiteral("loop/click"), m_click->isChecked());
    s.setValue(QStringLiteral("loop/onSound"), m_onSound->isChecked());
    auto& a = m_engine->arrange();
    if (std::fabs(a.bpm() - m_tempo->value()) > .001) {
        a.setClick(a.click(), m_tempo->value(), a.beats());
        emit m_engine->arrangementChanged();
    }
    AudioLoop::Grid g;
    g.on = bars;
    g.bars = std::max(1, m_length->currentData().toInt());
    g.bpm = m_tempo->value();
    g.beats = a.beats();
    g.click = m_click->isChecked();
    m_loop.setGrid(g);
    m_loop.setOnSound(m_onSound->isChecked());
}

void AudioLoopPanel::record() {
    if (!m_engine->inputOpen()) return refresh();
    emit aboutToRecord();
    m_engine->recordAudioLoop(m_name);
    refresh();
}
void AudioLoopPanel::play() { m_engine->audioLoopPlay(); refresh(); }
void AudioLoopPanel::stop() { m_engine->audioLoopStop(); refresh(); }
void AudioLoopPanel::undo() { m_loop.undo(); refresh(); emit changed(); }
void AudioLoopPanel::redo() { m_loop.redo(); refresh(); emit changed(); }

void AudioLoopPanel::askClear() {
    if (m_loop.layers().size() > 1 && !Dialogs::confirm(this, tr("Clear the loop"), tr("The loop and its layers will be cleared."), tr("Clear"))) return;
    m_loop.clear();
    refresh();
    emit changed();
}

void AudioLoopPanel::send() {
    int turns = 4;
    if (!Dialogs::askNumber(this, tr("The loop in the arrangement"), tr("How many times in a row?"), turns, 1, 64)) return;
    QString error;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = m_engine->audioLoopToArrangement(turns, error);
    QGuiApplication::restoreOverrideCursor();
    if (!ok) return Dialogs::warning(this, tr("The loop in the arrangement"), error);
    m_loop.stop();
    emit changed();
    emit sent();
}

void AudioLoopPanel::tick() {
    if (!isVisible()) return;
    m_loop.poll();
    refresh();
}

void AudioLoopPanel::refresh() {
    const State s = m_loop.state();
    const bool rec = s == State::First || s == State::Overdub, some = m_loop.length() > 0;
    const auto put = [](QPushButton* b, const QString& t) { if (b->text() != t) b->setText(t); };
    put(m_record, s == State::First ? tr("● Close the loop") : s == State::Overdub ? tr("● Keep the layer") : s == State::Waiting || s == State::Counting ? tr("● Give up") : some ? tr("● Rec a layer") : tr("● Rec"));
    m_record->setStyleSheet(rec || s == State::Counting || s == State::Waiting ? QStringLiteral("background:#c8372c; color:white;") : QString());
    m_record->setEnabled(m_engine->inputOpen() && (rec || m_loop.layers().size() < AudioLoop::kMaxLayers));
    put(m_play, s == State::Playing || s == State::Overdub ? tr("■ Stop") : tr("▶ Play"));
    m_play->setEnabled(some || rec);
    m_undo->setEnabled(!m_loop.layers().empty());
    m_redo->setEnabled(m_loop.canRedo());
    m_clear->setEnabled(!m_loop.layers().empty());
    m_send->setEnabled(some && !rec);
    // Disabled, it would give the focus to the tempo, and the next keys with it.
    if ((some || rec) && m_length->hasFocus()) m_record->setFocus();
    m_length->setEnabled(!some && !rec);
    const double seconds = static_cast<double>(some ? m_loop.length() : m_loop.position()) / rt::arrange::kRate;
    QString t;
    switch (s) {
    case State::Waiting: t = tr("Play: it begins with you"); break;
    case State::Counting: t = m_loop.countIn() > 0 ? QString::number(m_loop.countIn()) : QStringLiteral("..."); break;
    case State::First: t = tr("%1 s").arg(seconds, 0, 'f', 1); break;
    case State::Empty: t = m_engine->inputOpen() ? QString() : tr("Turn the input on first."); break;
    default: t = tr("%1 s").arg(seconds, 0, 'f', 2);
    }
    if (m_state->text() != t) m_state->setText(t);
    m_lanes->sizeUp();
    const int rows = std::clamp<int>(static_cast<int>(m_loop.layers().size()), 1, 5);
    const int h = rows * Lanes::kRow + 2 * m_scroll->frameWidth();
    if (m_scroll->height() != h) m_scroll->setFixedHeight(h);
    const int seen = static_cast<int>(s) * 100 + static_cast<int>(m_loop.layers().size());
    if (seen != m_seen && !rec) { if (m_seen >= 0) emit changed(); m_seen = seen; }
}
