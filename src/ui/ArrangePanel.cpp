// SPDX-License-Identifier: GPL-3.0-or-later
#include "ArrangePanel.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QToolButton>
#include <QUrl>
#include <cmath>
#include <thread>

#include "Dialogs.h"
#include "Knob.h"
#include "RigView.h"
#include "TakesPanel.h"
#include "TimelineView.h"
#include "VuMeter.h"

using namespace rt::arrange;
using rt::audio::Engine;

namespace {

QString db(double v) { return v <= -60 ? QStringLiteral("-∞") : (v > 0 ? QStringLiteral("+") : QString()) + QString::number(v, 'f', 1); }

// A fader is finer near 0 dB: three quarters of the way up for 0, half for -15.
int toFader(double v) { return v >= -20 ? static_cast<int>(400 + (v + 20) * 18.75) : static_cast<int>(400 * (v + 60) / 40); }
double fromFader(int f) { return f >= 400 ? -20 + (f - 400) / 18.75 : f / 400.0 * 40 - 60; }

} // namespace

ArrangePanel::ArrangePanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine), m_arrange(engine->arrange()) {
    setAcceptDrops(true);
    m_menu = new QMenu;   // MainWindow puts it in the bar
    connect(this, &QObject::destroyed, m_menu, &QObject::deleteLater);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QHBoxLayout;
    m_start = new QPushButton;
    m_play = new QPushButton;
    m_time = new QLabel;
    QFont mono = m_time->font();
    mono.setBold(true);
    if (mono.pointSizeF() > 0) mono.setPointSizeF(mono.pointSizeF() * 1.3);
    m_time->setFont(mono);
    m_time->setMinimumWidth(m_time->fontMetrics().horizontalAdvance(QStringLiteral("00:00.0   888.8 ")));
    m_time->setAlignment(Qt::AlignCenter);
    m_tempoLabel = new QLabel;
    m_tempo = new QDoubleSpinBox;
    m_tempo->setRange(30, 300);
    m_tempo->setDecimals(1);
    m_beats = new QSpinBox;
    m_beats->setRange(1, 12);
    m_click = new QCheckBox;
    m_snap = new QCheckBox;
    m_cycle = new QCheckBox;
    m_zoomOut = new QToolButton;
    m_zoomOut->setText(QStringLiteral("−"));
    m_zoomIn = new QToolButton;
    m_zoomIn->setText(QStringLiteral("+"));
    m_zoomFit = new QToolButton;
    m_zoomFit->setText(QStringLiteral("↔"));
    m_export = new QPushButton;
    m_showTakes = new QPushButton;
    m_showTakes->setCheckable(true);
    for (QWidget* w : std::initializer_list<QWidget*>{m_start, m_play, m_time, m_tempoLabel, m_tempo, m_beats, m_click, m_snap, m_cycle}) bar->addWidget(w);
    bar->addStretch(1);
    for (QWidget* w : std::initializer_list<QWidget*>{m_zoomOut, m_zoomIn, m_zoomFit, m_showTakes, m_export}) bar->addWidget(w);
    lay->addLayout(bar);

    auto* split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    m_view = new TimelineView(m_arrange);
    auto* side = new QSplitter(Qt::Horizontal);
    side->setChildrenCollapsible(false);
    side->addWidget(m_view);
    m_takes = new TakesPanel(m_engine);
    m_takes->setMinimumWidth(250);
    side->addWidget(m_takes);
    side->setStretchFactor(0, 1);
    side->setStretchFactor(1, 0);
    side->setSizes({900, 300});
    split->addWidget(side);
    connect(m_showTakes, &QPushButton::toggled, this, [this](bool on) { m_takes->setVisible(on); QSettings().setValue(QStringLiteral("arrange/takes"), on); });
    m_showTakes->setChecked(QSettings().value(QStringLiteral("arrange/takes"), true).toBool());
    m_takes->setVisible(m_showTakes->isChecked());
    connect(m_takes, &TakesPanel::changed, this, &ArrangePanel::changed);
    connect(m_takes, &TakesPanel::keyboardLoopWanted, this, &ArrangePanel::keyboardLoopWanted);
    connect(m_view, &TimelineView::takeDropped, m_takes, &TakesPanel::drop);
    connect(m_view, &TimelineView::problem, this, [this](const QString& text) { Dialogs::information(window(), tr("Takes"), tr("This take cannot be used there: %1").arg(text)); });
    auto* desk = new QWidget;
    auto* dl = new QHBoxLayout(desk);
    dl->setContentsMargins(0, 4, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_desk = new QWidget;
    auto* channels = new QHBoxLayout(m_desk);
    channels->setContentsMargins(0, 0, 0, 0);
    channels->setSpacing(4);
    channels->addStretch(1);
    scroll->setWidget(m_desk);
    dl->addWidget(scroll, 1);
    makeMaster();
    dl->addWidget(m_masterBox);
    desk->setMinimumHeight(430);   // a whole channel, down to its fader
    split->addWidget(desk);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    lay->addWidget(split, 1);

    m_actPlay = m_menu->addAction(QString(), this, [this] { m_arrange.playing() ? m_arrange.stop() : m_arrange.play(); showState(); });
    m_actPlay->setShortcut(Qt::Key_Space);
    m_actStart = m_menu->addAction(QString(), this, [this] { int64_t a = 0, b = 0; m_arrange.seek(m_cycle->isChecked() && m_view->cycle(a, b) ? a : 0); });
    m_actStart->setShortcut(Qt::Key_Home);
    m_menu->addSeparator();
    m_actUndo = m_menu->addAction(QString(), this, [this] { if (m_arrange.undo()) edited(); });
    m_actUndo->setShortcut(QKeySequence::Undo);
    m_actRedo = m_menu->addAction(QString(), this, [this] { if (m_arrange.redo()) edited(); });
    m_actRedo->setShortcut(QKeySequence::Redo);
    m_menu->addSeparator();
    m_actSplit = m_menu->addAction(QString(), m_view, &TimelineView::splitSelected);
    m_actSplit->setShortcut(Qt::Key_S);
    m_actDuplicate = m_menu->addAction(QString(), m_view, &TimelineView::duplicateSelected);
    m_actDuplicate->setShortcut(Qt::Key_D);
    m_actRemove = m_menu->addAction(QString(), m_view, &TimelineView::removeSelected);
    m_actRemove->setShortcut(QKeySequence::Delete);
    m_menu->addSeparator();
    m_actImport = m_menu->addAction(QString(), this, &ArrangePanel::askImport);
    m_actImport->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_actExport = m_menu->addAction(QString(), this, &ArrangePanel::exportMix);
    m_actExport->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));

    connect(m_play, &QPushButton::clicked, m_actPlay, &QAction::trigger);
    connect(m_start, &QPushButton::clicked, m_actStart, &QAction::trigger);
    connect(m_export, &QPushButton::clicked, m_actExport, &QAction::trigger);
    connect(m_zoomIn, &QToolButton::clicked, this, [this] { m_view->zoom(1.4); });
    connect(m_zoomOut, &QToolButton::clicked, this, [this] { m_view->zoom(1 / 1.4); });
    connect(m_zoomFit, &QToolButton::clicked, m_view, &TimelineView::zoomToFit);
    connect(m_view, &TimelineView::edited, this, &ArrangePanel::edited);
    connect(m_view, &TimelineView::cycleChanged, this, [this] {
        int64_t a = 0, b = 0;
        const QSignalBlocker quiet(m_cycle);
        m_cycle->setChecked(m_view->cycle(a, b));
        cycleEdited();
    });
    connect(m_view, &TimelineView::renameWanted, this, &ArrangePanel::rename);
    connect(m_view, &TimelineView::removeWanted, this, &ArrangePanel::removeTrack);
    connect(m_view, &TimelineView::pitchWanted, this, &ArrangePanel::correctPitch);
    connect(m_engine, &Engine::arrangementChanged, this, [this] {
        m_filling = true;
        m_tempo->setValue(m_arrange.bpm());
        m_beats->setValue(m_arrange.beats());
        m_filling = false;
        rebuild();
        cycleEdited();
    });
    connect(m_engine, &Engine::arrangementProblem, this, [this](const QString& text) { Dialogs::warning(window(), tr("Arrangements"), text); });
    connect(m_tempo, &QDoubleSpinBox::valueChanged, this, &ArrangePanel::gridEdited);
    connect(m_beats, &QSpinBox::valueChanged, this, &ArrangePanel::gridEdited);
    connect(m_click, &QCheckBox::toggled, this, &ArrangePanel::gridEdited);
    connect(m_cycle, &QCheckBox::toggled, this, &ArrangePanel::cycleEdited);
    connect(m_snap, &QCheckBox::toggled, this, [this](bool on) { m_view->setSnap(on); QSettings().setValue(QStringLiteral("arrange/snap"), on); });
    m_snap->setChecked(QSettings().value(QStringLiteral("arrange/snap"), true).toBool());
    m_view->setSnap(m_snap->isChecked());
    m_tempo->setValue(100);
    m_beats->setValue(4);
    retranslate();
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &ArrangePanel::tick);
    m_timer.start();
}

void ArrangePanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void ArrangePanel::retranslate() {
    m_menu->setTitle(tr("&Arrangement"));
    m_start->setText(tr("|◀ Start"));
    m_tempoLabel->setText(tr("Tempo:"));
    m_tempo->setAccessibleName(tr("Tempo (beats per minute)"));
    m_beats->setSuffix(tr(" beats/bar"));
    m_beats->setAccessibleName(tr("Beats in a bar"));
    m_click->setText(tr("Metronome"));
    m_snap->setText(tr("Snap"));
    m_snap->setToolTip(tr("Clips and the playhead go to the nearest beat (hold Alt: they do not)."));
    m_cycle->setText(tr("Repeat"));
    m_cycle->setToolTip(tr("Plays the part chosen again and again: drag along the ruler to choose it. Nothing chosen: everything."));
    m_zoomIn->setToolTip(tr("Zoom in (Ctrl + wheel)"));
    m_zoomOut->setToolTip(tr("Zoom out (Ctrl + wheel)"));
    m_zoomFit->setToolTip(tr("Show everything"));
    m_export->setText(tr("Export the mix..."));
    m_showTakes->setText(tr("Takes"));
    m_showTakes->setToolTip(tr("The list of everything recorded with the instruments."));
    m_actStart->setText(tr("Back to the &start"));
    m_actUndo->setText(tr("&Undo"));
    m_actRedo->setText(tr("&Redo"));
    m_actSplit->setText(tr("Spli&t at the playhead"));
    m_actDuplicate->setText(tr("&Duplicate the clip"));
    m_actRemove->setText(tr("Remove the &clip"));
    m_actImport->setText(tr("&Import sound files..."));
    m_actExport->setText(tr("&Export the mix..."));
    m_masterName->setText(tr("Master"));
    const std::pair<QString, QString> names[] = {
        {tr("Low"), tr("Low sounds of the whole mix")}, {tr("High"), tr("High sounds of the whole mix")},
        {tr("Glue"), tr("A gentle compressor on the whole mix: the tracks hold together")},
        {tr("Loudness"), tr("Pushes the mix into the limiter: louder, never over the maximum")},
        {tr("Echo time"), tr("Time of the echo the tracks send to")}};
    for (size_t i = 0; i < m_masterKnobs.size(); ++i) m_masterKnobs[i]->setName(names[i].first, names[i].second);
    m_masterFader->setAccessibleName(tr("Master volume"));
    m_loudness->setToolTip(tr("Loudness of the last three seconds. Streaming sites play at about -14 LUFS.\nLimiter: how much it is holding back now."));
    m_built.clear();
    rebuild();
    showState();
}

ArrangePanel::Channel ArrangePanel::makeChannel(const Track& t) {
    Channel ch;
    ch.track = t.id;
    const auto strip = t.strip;
    const QColor color = sourceColor(t.source);
    auto* box = new QFrame;
    box->setFrameShape(QFrame::StyledPanel);
    box->setFixedWidth(122);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(6, 4, 6, 4);
    lay->setSpacing(2);
    auto* name = new QLabel;
    name->setAlignment(Qt::AlignCenter);
    name->setStyleSheet(QStringLiteral("background:%1; color:#141414; border-radius:3px; padding:2px; font-weight:bold;").arg(color.name()));
    name->setText(name->fontMetrics().elidedText(QString::fromStdString(t.name), Qt::ElideRight, 88));
    name->setToolTip(QString::fromStdString(t.name));
    lay->addWidget(name);
    auto* grid = new QGridLayout;
    grid->setSpacing(0);
    const struct { Strip::Knob k; int row, col; QString name, help, unit; } knobs[] = {
        {Strip::High, 0, 0, tr("High"), tr("High sounds"), QStringLiteral("dB")}, {Strip::Comp, 0, 1, tr("Comp"), tr("Compressor: evens out the loud and the quiet"), QString()},
        {Strip::Mid, 1, 0, tr("Mid"), tr("Middle sounds"), QStringLiteral("dB")}, {Strip::Reverb, 1, 1, tr("Reverb"), tr("How much goes to the reverb"), QStringLiteral("%")},
        {Strip::Low, 2, 0, tr("Low"), tr("Low sounds"), QStringLiteral("dB")}, {Strip::Delay, 2, 1, tr("Echo"), tr("How much goes to the echo"), QStringLiteral("%")},
        {Strip::Pan, 3, 0, tr("Pan"), tr("Left or right"), QString()}};
    std::vector<std::pair<Knob*, int>> made;
    for (const auto& k : knobs) {
        auto* knob = new Knob(Strip::kMin[k.k], Strip::kMax[k.k], 0, k.unit);
        knob->setColor(color);
        knob->setName(k.name, k.help);
        connect(knob, &Knob::turned, this, [this, strip, n = k.k](double v) { strip->knob[n].store(static_cast<float>(v)); emit changed(); });
        grid->addWidget(knob, k.row, k.col, Qt::AlignCenter);
        made.push_back({knob, k.k});
    }
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(2);
    auto* mute = new QToolButton;
    mute->setText(QStringLiteral("M"));
    mute->setCheckable(true);
    mute->setToolTip(tr("Mute"));
    mute->setAccessibleName(tr("Mute"));
    mute->setStyleSheet(QStringLiteral("QToolButton:checked{background:#ff6b57;color:#141414;}"));
    auto* solo = new QToolButton;
    solo->setText(QStringLiteral("S"));
    solo->setCheckable(true);
    solo->setToolTip(tr("Solo: only this track is heard"));
    solo->setAccessibleName(tr("Solo"));
    solo->setStyleSheet(QStringLiteral("QToolButton:checked{background:#ffd14d;color:#141414;}"));
    connect(mute, &QToolButton::toggled, this, [this, strip](bool on) { strip->mute.store(on); m_view->viewport()->update(); emit changed(); });
    connect(solo, &QToolButton::toggled, this, [this, strip](bool on) { strip->solo.store(on); m_view->viewport()->update(); emit changed(); });
    buttons->addWidget(mute);
    buttons->addWidget(solo);
    grid->addLayout(buttons, 3, 1, Qt::AlignCenter);
    lay->addLayout(grid);
    auto* row = new QHBoxLayout;
    auto* fader = new QSlider(Qt::Vertical);
    fader->setRange(0, 1000);
    fader->setMinimumHeight(96);
    fader->setAccessibleName(tr("Volume of %1").arg(QString::fromStdString(t.name)));
    ch.meter = new VuMeter;
    auto* value = new QLabel;
    value->setAlignment(Qt::AlignCenter);
    connect(fader, &QSlider::valueChanged, this, [this, strip, value](int f) {
        strip->knob[Strip::Volume].store(static_cast<float>(fromFader(f)));
        value->setText(db(fromFader(f)));
        emit changed();
    });
    row->addWidget(fader, 0, Qt::AlignHCenter);
    row->addWidget(ch.meter);
    lay->addLayout(row, 1);
    lay->addWidget(value);
    ch.box = box;
    ch.show = [=] {
        const QSignalBlocker a(fader), b(mute), c(solo);
        for (const auto& [k, n] : made) k->setValue(strip->knob[n].load());
        const float v = strip->knob[Strip::Volume].load();
        if (std::fabs(fromFader(fader->value()) - v) > .06) fader->setValue(toFader(v));
        value->setText(db(v));
        mute->setChecked(strip->mute.load());
        solo->setChecked(strip->solo.load());
    };
    ch.show();
    return ch;
}

void ArrangePanel::makeMaster() {
    auto* box = new QFrame;
    box->setFrameShape(QFrame::StyledPanel);
    box->setFixedWidth(172);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(6, 4, 6, 4);
    lay->setSpacing(2);
    m_masterName = new QLabel;
    m_masterName->setAlignment(Qt::AlignCenter);
    m_masterName->setStyleSheet(QStringLiteral("background:#e8e4da; color:#141414; border-radius:3px; padding:2px; font-weight:bold;"));
    lay->addWidget(m_masterName);
    auto* grid = new QGridLayout;
    grid->setSpacing(0);
    Master& m = m_arrange.master();
    const struct { Master::Knob k; QString unit; } knobs[] = {{Master::Low, QStringLiteral("dB")}, {Master::High, QStringLiteral("dB")}, {Master::Glue, QString()},
                                                              {Master::Loudness, QStringLiteral("dB")}, {Master::DelayTime, QStringLiteral("ms")}};
    int i = 0;
    for (const auto& k : knobs) {
        auto* knob = new Knob(Master::kMin[k.k], Master::kMax[k.k], Master::kDefault[k.k], k.unit);
        connect(knob, &Knob::turned, this, [this, &m, n = k.k](double v) { m.knob[n].store(static_cast<float>(v)); emit changed(); });
        grid->addWidget(knob, i / 3, i % 3, Qt::AlignCenter);
        m_masterKnobs.push_back(knob);
        ++i;
    }
    lay->addLayout(grid);
    auto* row = new QHBoxLayout;
    m_masterFader = new QSlider(Qt::Vertical);
    m_masterFader->setRange(0, toFader(Master::kMax[Master::Volume]));
    m_masterFader->setValue(toFader(0));
    m_masterFader->setMinimumHeight(110);
    connect(m_masterFader, &QSlider::valueChanged, this, [this, &m](int f) { m.knob[Master::Volume].store(static_cast<float>(fromFader(f))); emit changed(); });
    m_masterMeter = new VuMeter;
    row->addWidget(m_masterFader, 0, Qt::AlignHCenter);
    row->addWidget(m_masterMeter);
    lay->addLayout(row, 1);
    m_loudness = new QLabel;
    m_loudness->setAlignment(Qt::AlignCenter);
    m_loudness->setMinimumHeight(m_loudness->fontMetrics().height() * 3);
    lay->addWidget(m_loudness);
    m_masterBox = box;
}

void ArrangePanel::rebuild() {
    std::vector<int> now;
    QString names;
    for (const Track& t : m_arrange.tracks()) { now.push_back(t.id); names += QString::fromStdString(t.name) + QLatin1Char('\n'); }
    auto* lay = static_cast<QHBoxLayout*>(m_desk->layout());
    if (now != m_built || names != m_desk->property("names").toString()) {
        for (Channel& c : m_channels) { lay->removeWidget(c.box); c.box->deleteLater(); }
        m_channels.clear();
        int i = 0;
        for (const Track& t : m_arrange.tracks()) {
            m_channels.push_back(makeChannel(t));
            lay->insertWidget(i++, m_channels.back().box);
        }
        m_built = now;
        m_desk->setProperty("names", names);
    }
    for (Channel& c : m_channels) c.show();
    static const Master::Knob order[] = {Master::Low, Master::High, Master::Glue, Master::Loudness, Master::DelayTime};
    for (size_t i = 0; i < m_masterKnobs.size(); ++i) m_masterKnobs[i]->setValue(m_arrange.master().knob[order[i]].load());
    const QSignalBlocker quiet(m_masterFader);
    m_masterFader->setValue(toFader(m_arrange.master().knob[Master::Volume].load()));
    m_view->refresh();
    m_takes->refresh();
    showState();
}

void ArrangePanel::edited() {
    rebuild();
    cycleEdited();
    emit changed();
}

void ArrangePanel::gridEdited() {
    if (m_filling) return;
    m_arrange.setClick(m_click->isChecked(), m_tempo->value(), m_beats->value());
    m_view->viewport()->update();
    emit changed();
}

void ArrangePanel::cycleEdited() {
    int64_t a = 0, b = 0;
    if (!m_view->cycle(a, b)) { a = 0; b = m_arrange.length(); }
    m_arrange.setCycle(m_cycle->isChecked(), a, b);
}

void ArrangePanel::showState() {
    const QString text = m_arrange.playing() ? tr("■ Stop") : tr("▶ Play");
    if (m_play->text() != text) { m_play->setText(text); m_actPlay->setText(m_arrange.playing() ? tr("&Stop") : tr("&Play")); }
    m_export->setEnabled(m_arrange.length() > 0);
}

void ArrangePanel::tick() {
    // The arrangement stops by itself at its end (the echoes die away), on whatever page.
    if (m_arrange.playing() && !m_engine->rigRecording() && !m_cycle->isChecked() && m_arrange.length() > 0 && m_arrange.position() > m_arrange.length() + kRate / 2) {
        m_arrange.stop();
        m_arrange.seek(0);
    }
    if (!isVisible()) return;
    m_view->showPlayhead();
    showState();
    const double s = static_cast<double>(m_arrange.position()) / kRate, beat = static_cast<double>(m_arrange.position()) / m_arrange.frame(1);
    const int beats = m_arrange.beats();
    m_time->setText(QStringLiteral("%1:%2   %3.%4").arg(static_cast<int>(s) / 60, 2, 10, QLatin1Char('0')).arg(std::floor(std::fmod(s, 60) * 10) / 10, 4, 'f', 1, QLatin1Char('0'))
                        .arg(static_cast<int>(beat) / beats + 1).arg(static_cast<int>(beat) % beats + 1));
    for (const Channel& c : m_channels)
        for (const Track& t : m_arrange.tracks()) if (t.id == c.track) c.meter->setPeaks(t.strip->peakL.exchange(0), t.strip->peakR.exchange(0));
    Master& m = m_arrange.master();
    m_masterMeter->setPeaks(m.peakL.exchange(0), m.peakR.exchange(0));
    const float loud = m.loudness.load(), cut = m_arrange.playing() ? m.reduction.load() : 0;
    m_loudness->setText(tr("%1 LUFS\nLimiter %2 dB").arg(m_arrange.playing() && loud > -69 ? QString::number(loud, 'f', 1) : QStringLiteral("--")).arg(cut < -.05f ? cut : 0.0f, 0, 'f', 1));
}

void ArrangePanel::rename(int id) {
    for (const Track& t : m_arrange.tracks()) if (t.id == id) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Rename the track..."), tr("Name:"), QLineEdit::Normal, QString::fromStdString(t.name), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        m_arrange.remember();
        m_arrange.renameTrack(id, name.toStdString());
        return edited();
    }
}

void ArrangePanel::correctPitch(int track, int clip) {
    QSettings s;
    const rt::rig::Spec& spec = *rt::rig::findSpec("voice.tune");
    QDialog d(this);
    d.setWindowTitle(tr("Correct the pitch"));
    auto* form = new QFormLayout(&d);
    auto* about = new QLabel(tr("For a voice alone, sung one note at a time. The first recording is kept, and Ctrl+Z goes back to it."));
    about->setWordWrap(true);
    form->addRow(about);
    // The knobs of the box, here as lists and sliders.
    std::vector<std::function<float()>> values;
    for (const auto& p : spec.params) {
        const QString key = QStringLiteral("arrange/tune-") + QLatin1String(p.key);
        if (p.labels) {
            auto* list = new QComboBox;
            for (int i = 0; i <= static_cast<int>(p.max); ++i) list->addItem(RigView::text(p.labels[i]));
            list->setCurrentIndex(std::clamp(s.value(key, p.def).toInt(), 0, list->count() - 1));
            form->addRow(RigView::text(p.name), list);
            values.push_back([list] { return static_cast<float>(list->currentIndex()); });
        } else {
            auto* row = new QHBoxLayout;
            auto* slider = new QSlider(Qt::Horizontal);
            auto* number = new QLabel;
            const int scale = p.max - p.min <= 24 && QLatin1String(p.key) != QLatin1String("shift") ? 10 : 1;
            slider->setRange(static_cast<int>(p.min * scale), static_cast<int>(p.max * scale));
            slider->setMinimumWidth(220);
            slider->setAccessibleName(RigView::text(p.name));
            number->setMinimumWidth(44);
            connect(slider, &QSlider::valueChanged, number, [number, scale](int v) { number->setText(QString::number(static_cast<double>(v) / scale, 'f', scale > 1 ? 1 : 0)); });
            slider->setValue(static_cast<int>(std::lround(s.value(key, p.def).toDouble() * scale)));
            number->setText(QString::number(static_cast<double>(slider->value()) / scale, 'f', scale > 1 ? 1 : 0));
            row->addWidget(slider, 1);
            row->addWidget(number);
            form->addRow(RigView::text(p.name), row);
            values.push_back([slider, scale] { return static_cast<float>(slider->value()) / static_cast<float>(scale); });
        }
    }
    auto* box = new QDialogButtonBox;
    box->addButton(tr("Correct"), QDialogButtonBox::AcceptRole);
    box->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(box);
    if (d.exec() != QDialog::Accepted) return;
    std::vector<float> v;
    for (size_t i = 0; i < values.size(); ++i) {
        v.push_back(values[i]());
        s.setValue(QStringLiteral("arrange/tune-") + QLatin1String(spec.params[i].key), v.back());
    }
    QString error, name;
    for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Clip& c : t.clips) if (c.id == clip) {
        const Take* k = m_arrange.takeOf(c);
        name = tr("%1, corrected").arg(k ? TimelineView::takeName(*k) : QString::fromStdString(t.name));
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = m_engine->correctPitch(track, clip, {static_cast<int>(v[0]), static_cast<int>(v[1]), v[2], v[3], v[4], v[5], static_cast<int>(v[6])}, name, error);
    QGuiApplication::restoreOverrideCursor();
    if (!ok) return Dialogs::warning(this, tr("Correct the pitch"), tr("The file could not be written: %1").arg(error));
    emit changed();
}

void ArrangePanel::removeTrack(int id) {   // can be undone, and the sound files stay: no question asked
    m_arrange.remember();
    m_arrange.removeTrack(id);
    edited();
}

bool ArrangePanel::canImport(const QString& path) {
    static const QStringList kinds{QStringLiteral("wav"), QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("mp3"), QStringLiteral("aif"), QStringLiteral("aiff")};
    return kinds.contains(QFileInfo(path).suffix().toLower());
}

void ArrangePanel::askImport() {
    QSettings s;
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Import sound files"), s.value(QStringLiteral("arrange/folder"), Engine::recordingsFolder()).toString(),
                                                            tr("Sound files (*.wav *.flac *.ogg *.opus *.mp3 *.aif *.aiff)"));
    if (files.isEmpty()) return;
    s.setValue(QStringLiteral("arrange/folder"), QFileInfo(files.first()).absolutePath());
    importFiles(files);
}

void ArrangePanel::importFiles(const QStringList& files) {
    QStringList bad;
    const qint64 at = m_arrange.position();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    for (const QString& f : files) {
        QString error;
        if (!m_engine->addFile(f, Source::File, QFileInfo(f).completeBaseName(), at, error)) bad << QStringLiteral("%1: %2").arg(QFileInfo(f).fileName(), error);
    }
    QGuiApplication::restoreOverrideCursor();
    emit changed();
    if (!bad.isEmpty()) Dialogs::warning(this, tr("Import sound files"), bad.join(QLatin1Char('\n')));
}

void ArrangePanel::dragEnterEvent(QDragEnterEvent* e) {
    for (const QUrl& u : e->mimeData()->urls()) if (canImport(u.toLocalFile())) return e->acceptProposedAction();
}
void ArrangePanel::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls()) if (canImport(u.toLocalFile())) files << u.toLocalFile();
    if (!files.isEmpty()) { e->acceptProposedAction(); importFiles(files); }
}

void ArrangePanel::exportMix() {
    if (m_arrange.length() == 0) return Dialogs::information(this, tr("Export the mix"), tr("There is nothing in the arrangement yet."));
    QSettings s;
    QDialog d(this);
    d.setWindowTitle(tr("Export the mix"));
    auto* form = new QFormLayout(&d);
    auto* format = new QComboBox;
    format->addItem(tr("FLAC, 24 bits (no loss)"), QStringLiteral("flac"));
    format->addItem(tr("WAV, 24 bits (no loss)"), QStringLiteral("wav"));
    format->addItem(tr("MP3, 320 kbit/s"), QStringLiteral("mp3"));
    format->addItem(tr("Ogg Opus"), QStringLiteral("opus"));
    format->setCurrentIndex(std::max(0, format->findData(s.value(QStringLiteral("arrange/format")).toString())));
    auto* loud = new QComboBox;
    loud->addItem(tr("As it is mixed"), 0.0);
    loud->addItem(tr("For streaming sites (-14 LUFS)"), -14.0);
    loud->addItem(tr("Loud, for a disc or a party (-9 LUFS)"), -9.0);
    loud->setCurrentIndex(std::clamp(s.value(QStringLiteral("arrange/loud"), 0).toInt(), 0, 2));
    form->addRow(tr("Format:"), format);
    form->addRow(tr("Loudness:"), loud);
    auto* box = new QDialogButtonBox;
    box->addButton(tr("Choose the file..."), QDialogButtonBox::AcceptRole);
    box->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(box);
    if (d.exec() != QDialog::Accepted) return;
    const QString end = format->currentData().toString();
    s.setValue(QStringLiteral("arrange/format"), end);
    s.setValue(QStringLiteral("arrange/loud"), loud->currentIndex());
    QDir().mkpath(Engine::recordingsFolder());
    QString path = QFileDialog::getSaveFileName(this, tr("Export the mix"),
        QDir(s.value(QStringLiteral("arrange/exportFolder"), Engine::recordingsFolder()).toString()).filePath(tr("Mix %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm"))) + QLatin1Char('.') + end),
        QStringLiteral("%1 (*.%2)").arg(format->currentText(), end));
    if (path.isEmpty()) return;
    if (!path.endsWith(QLatin1Char('.') + end, Qt::CaseInsensitive)) path += QLatin1Char('.') + end;
    s.setValue(QStringLiteral("arrange/exportFolder"), QFileInfo(path).absolutePath());
    m_arrange.stop();
    // Mixed on a thread of its own. The window is modal: the tracks do not change meanwhile.
    std::atomic<double> progress{0};
    std::atomic<bool> cancel{false}, done{false};
    double measured = 0;
    const double wanted = loud->currentData().toDouble();
    std::string error;
    bool ok = false;
    std::thread worker([&] {
        const auto mix = m_arrange.mixdown(wanted, measured, &progress, &cancel);
        ok = !mix.empty() && saveStereo(path.toStdString(), mix, error);
        done.store(true);
    });
    {
        QProgressDialog window(tr("Mixing..."), tr("Cancel"), 0, 1000, this);
        window.setWindowTitle(tr("Export the mix"));
        window.setWindowModality(Qt::ApplicationModal);
        window.setAutoReset(false);
        window.setAutoClose(false);
        window.show();
        QEventLoop wait;
        QTimer poll;
        connect(&poll, &QTimer::timeout, &wait, [&] {
            if (done.load()) return wait.quit();
            if (window.wasCanceled()) cancel.store(true);
            else window.setValue(std::min(999, static_cast<int>(progress.load() * 1000)));
        });
        poll.start(50);
        wait.exec();
        poll.stop();
        worker.join();
    }
    if (cancel.load()) return;
    if (!ok) return Dialogs::warning(this, tr("Export the mix"), tr("The file could not be written: %1").arg(QString::fromStdString(error)));
    if (Dialogs::confirm(this, tr("Export the mix"), tr("Saved: %1\nLoudness: %2 LUFS").arg(QDir::toNativeSeparators(path)).arg(measured, 0, 'f', 1), tr("Show in folder")))
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}
