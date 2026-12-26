// SPDX-License-Identifier: GPL-3.0-or-later
#include "VinylPanel.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QButtonGroup>
#include <QByteArray>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QToolButton>
#include <QUrl>
#include <QVariant>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <memory>

#include "Dialogs.h"
#include "DiscFiles.h"
#include "VinylView.h"
#include "VuMeter.h"
#include "arrange/AlbumFiles.h"
#include "arrange/Vinyl.h"

using namespace rt::arrange;
using rt::audio::Engine;
using rt::audio::VinylStudio;

namespace {
double seconds(int64_t f) { return static_cast<double>(f) / kRate; }
}

VinylPanel::VinylPanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine), m_studio(engine->vinyl()) {
    m_menu = new QMenu;   // MainWindow puts it in the bar
    connect(this, &QObject::destroyed, m_menu, &QObject::deleteLater);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QHBoxLayout;
    m_start = new QPushButton;
    m_play = new QPushButton;
    m_time = new QLabel;
    QFont big = m_time->font();
    big.setBold(true);
    if (big.pointSizeF() > 0) big.setPointSizeF(big.pointSizeF() * 1.3);
    m_time->setFont(big);
    m_time->setAlignment(Qt::AlignCenter);
    m_time->setMinimumWidth(QFontMetrics(big).horizontalAdvance(QStringLiteral(" 888:88 / 888:88 ")));
    m_hearClean = new QPushButton;
    m_hearRaw = new QPushButton;
    m_state = new QLabel;
    m_export = new QPushButton;
    for (QWidget* w : std::initializer_list<QWidget*>{m_start, m_play, m_time}) bar->addWidget(w);
    bar->addSpacing(12);
    for (QPushButton* b : {m_hearClean, m_hearRaw}) {
        b->setCheckable(true);
        b->setStyleSheet(QStringLiteral("QPushButton:checked{background:#ff9a2e;color:#141414;font-weight:bold;}"));
        bar->addWidget(b);
    }
    bar->addSpacing(12);
    bar->addWidget(m_state, 1);
    bar->addWidget(m_export);
    lay->addLayout(bar);
    auto* top = new QHBoxLayout;
    auto* seen = new QVBoxLayout;
    seen->setSpacing(0);
    m_view = new VinylView(m_studio);
    m_view->setFixedHeight(160);
    m_scroll = new QScrollBar(Qt::Horizontal);
    seen->addWidget(m_view);
    seen->addWidget(m_scroll);
    top->addLayout(seen, 1);
    m_meter = new VuMeter;
    m_meter->setFixedHeight(160);
    top->addWidget(m_meter, 0, Qt::AlignTop);
    lay->addLayout(top);
    auto* split = new QSplitter(Qt::Horizontal);
    split->setChildrenCollapsible(false);
    split->addWidget(makeSongs());
    split->addWidget(makeRecording());
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    split->setSizes({820, 440});
    lay->addWidget(split, 1);

    m_actRecord = m_menu->addAction(QString(), this, &VinylPanel::record);
    m_actRecord->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    m_actPlay = m_menu->addAction(QString(), this, [this] { m_studio.playing() ? m_studio.stop() : m_studio.play(); tick(); });
    m_actPlay->setShortcut(Qt::Key_Space);
    m_actStart = m_menu->addAction(QString(), this, [this] { m_studio.seek(0); tick(); });
    m_actStart->setShortcut(Qt::Key_Home);
    m_menu->addSeparator();
    m_actUndo = m_menu->addAction(QString(), this, [this] { m_studio.undo(); });
    m_actUndo->setShortcut(QKeySequence::Undo);
    m_actCut = m_menu->addAction(QString(), this, [this] { if (!m_studio.cut(m_studio.current(), m_studio.position())) m_state->setText(tr("A song lasts a second at least: move the white line.")); });
    m_actCut->setShortcut(Qt::Key_S);
    m_actPaste = m_menu->addAction(QString(), this, &VinylPanel::pasteTitles);
    m_actPaste->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V));
    m_menu->addSeparator();
    m_actFiles = m_menu->addAction(QString(), this, &VinylPanel::askFiles);
    m_actFiles->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_actExport = m_menu->addAction(QString(), this, &VinylPanel::exportDisc);
    m_actExport->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    m_menu->addSeparator();
    m_actNew = m_menu->addAction(QString(), this, [this] {
        if (!mayLeave()) return;
        if (!m_studio.sides().empty() && !Dialogs::confirm(this, tr("New disc"), tr("The disc open now is saved: %1").arg(QDir::toNativeSeparators(m_studio.file())), tr("New disc"))) return;
        m_studio.startNew();
    });
    m_actOpen = m_menu->addAction(QString(), this, &VinylPanel::askOpen);

    connect(m_play, &QPushButton::clicked, m_actPlay, &QAction::trigger);
    connect(m_start, &QPushButton::clicked, m_actStart, &QAction::trigger);
    connect(m_export, &QPushButton::clicked, m_actExport, &QAction::trigger);
    connect(m_record, &QPushButton::clicked, m_actRecord, &QAction::trigger);
    connect(m_cut, &QPushButton::clicked, m_actCut, &QAction::trigger);
    connect(m_paste, &QPushButton::clicked, m_actPaste, &QAction::trigger);
    connect(m_addFile, &QPushButton::clicked, m_actFiles, &QAction::trigger);
    connect(m_hearClean, &QPushButton::clicked, this, [this] { m_studio.setHearClean(true); refresh(); });
    connect(m_hearRaw, &QPushButton::clicked, this, [this] { m_studio.setHearClean(false); refresh(); });
    connect(m_view, &VinylView::seekWanted, this, [this](qint64 f) { m_studio.seek(f); tick(); });
    connect(m_view, &VinylView::edgeMoved, this, [this](qint64 f) { m_studio.seek(f); tick(); });
    connect(m_view, &VinylView::trackClicked, this, [this](int t) { m_chosen = t; refresh(); });
    connect(m_view, &VinylView::moved, this, &VinylPanel::scrollBar);
    connect(m_scroll, &QScrollBar::valueChanged, this, [this](int v) { m_view->setFrom(int64_t{v} * 480); });
    connect(&m_studio, &VinylStudio::changed, this, &VinylPanel::refresh);
    connect(&m_studio, &VinylStudio::recordingStopped, this, [this](VinylStudio::Why why) {
        refresh();
        using Why = VinylStudio::Why;
        if (why == Why::End) return;
        const QString what = why == Why::Disk ? tr("The disk is full, or the recording cannot be written.") : why == Why::Lost ? tr("The computer was too busy, and a little of the sound was missed.") : tr("The sound card or its settings changed.");
        Dialogs::warning(window(), tr("The recording stopped"), what + QLatin1Char('\n') + tr("What came before is kept."));
    });
    connect(m_engine, &Engine::stateChanged, this, [this] { if (isVisible() && m_engine->asio() != m_asioInputs) { m_filling = true; fillInputs(); m_filling = false; applyInput(); } });
    retranslate();
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &VinylPanel::tick);
}

QWidget* VinylPanel::makeSongs() {
    auto* box = new QWidget;
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 6, 0);
    const auto tool = [](const char* text) { auto* b = new QToolButton; b->setText(QString::fromUtf8(text)); return b; };
    m_sideRow = new QHBoxLayout;
    m_sideButtons = new QButtonGroup(this);
    m_addFile = new QPushButton;
    m_earlier = tool("◀");
    m_later = tool("▶");
    m_removeSide = tool("✕");
    m_sideRow->addStretch(1);
    for (QWidget* w : std::initializer_list<QWidget*>{m_addFile, m_earlier, m_later, m_removeSide}) m_sideRow->addWidget(w);
    lay->addLayout(m_sideRow);
    connect(m_sideButtons, &QButtonGroup::idClicked, this, [this](int id) { m_chosen = 0; m_studio.setCurrent(id); });
    connect(m_earlier, &QToolButton::clicked, this, [this] { m_studio.moveSide(m_studio.current(), -1); });
    connect(m_later, &QToolButton::clicked, this, [this] { m_studio.moveSide(m_studio.current(), 1); });
    connect(m_removeSide, &QToolButton::clicked, this, [this] {
        const auto* s = side();
        if (s && Dialogs::confirm(this, tr("Take the side out of the disc"), tr("Its recording stays on your disk: %1").arg(QDir::toNativeSeparators(s->file)), tr("Take it out"))) m_studio.removeSide(m_studio.current());
    });

    m_table = new QTableWidget(0, 4);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setMinimumHeight(110);
    lay->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] { if (!m_filling && m_table->currentRow() >= 0) { m_chosen = m_table->currentRow(); refresh(); } });
    connect(m_table, &QTableWidget::cellClicked, this, [this](int r, int c) {
        const auto* s = side();
        if (c == 1 || !s || r < 0 || r >= static_cast<int>(s->tracks.size())) return;
        m_studio.seek(s->tracks[static_cast<size_t>(r)].start);
        tick();
    });
    connect(m_table, &QTableWidget::cellChanged, this, [this](int r, int c) {
        const auto* s = side();
        if (m_filling || c != 1 || !s || r < 0 || r >= static_cast<int>(s->tracks.size())) return;
        std::vector<VinylTrack> t = s->tracks;
        t[static_cast<size_t>(r)].title = m_table->item(r, 1)->text().trimmed().toStdString();
        m_studio.setTracks(m_studio.current(), t);
    });
    auto* row = new QHBoxLayout;
    m_paste = new QPushButton;
    m_cut = new QPushButton;
    m_join = new QPushButton;
    m_removeTrack = tool("✕");
    m_find = new QPushButton;
    m_count = new QSpinBox;
    m_count->setRange(0, 40);
    for (QWidget* w : std::initializer_list<QWidget*>{m_paste, m_cut, m_join, m_removeTrack}) row->addWidget(w);
    row->addStretch(1);
    row->addWidget(m_count);
    row->addWidget(m_find);
    lay->addLayout(row);
    connect(m_join, &QPushButton::clicked, this, [this] { m_studio.join(m_studio.current(), m_chosen); });
    connect(m_removeTrack, &QToolButton::clicked, this, [this] { m_studio.removeTrack(m_studio.current(), m_chosen); });
    connect(m_find, &QPushButton::clicked, this, [this] { m_studio.findAgain(m_studio.current(), m_count->value()); });

    const auto label = [this](const char* text) { auto* l = new QLabel; m_labels.push_back({l, text}); return l; };
    m_discBox = new QGroupBox;
    auto* a = new QGridLayout(m_discBox);
    m_title = new QLineEdit;
    m_artist = new QLineEdit;
    m_year = new QLineEdit;
    m_year->setMaxLength(4);
    m_genre = new QLineEdit;
    m_cover = new QPushButton;
    m_cover->setIconSize(QSize(64, 64));
    m_cover->setFixedSize(76, 76);
    a->addWidget(m_cover, 0, 0, 2, 1);
    a->addWidget(label(QT_TR_NOOP("Title:")), 0, 1);
    a->addWidget(m_title, 0, 2);
    a->addWidget(label(QT_TR_NOOP("Artist:")), 0, 3);
    a->addWidget(m_artist, 0, 4);
    a->addWidget(label(QT_TR_NOOP("Year:")), 1, 1);
    a->addWidget(m_year, 1, 2);
    a->addWidget(label(QT_TR_NOOP("Genre:")), 1, 3);
    a->addWidget(m_genre, 1, 4);
    a->setColumnStretch(2, 1);
    a->setColumnStretch(4, 1);
    lay->addWidget(m_discBox);
    using Disc = VinylStudio::Disc;
    const auto keep = [this](QLineEdit* e, std::string Disc::* what) {
        connect(e, &QLineEdit::editingFinished, this, [this, e, what] {
            const std::string t = e->text().trimmed().toStdString();
            if (m_filling || m_studio.disc.*what == t) return;
            m_studio.disc.*what = t;
            m_studio.touched();
        });
    };
    keep(m_title, &Disc::title);
    keep(m_artist, &Disc::artist);
    keep(m_year, &Disc::year);
    keep(m_genre, &Disc::genre);
    connect(m_cover, &QPushButton::clicked, this, &VinylPanel::askCover);
    return box;
}

QWidget* VinylPanel::makeRecording() {
    auto* box = new QWidget;
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(6, 0, 0, 0);
    m_recordBox = new QGroupBox;
    auto* r = new QVBoxLayout(m_recordBox);
    auto* in = new QHBoxLayout;
    m_on = new QCheckBox;
    m_device = new QComboBox;
    m_device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_device->setMinimumContentsLength(16);
    in->addWidget(m_on);
    in->addWidget(m_device, 1);
    r->addLayout(in);
    m_through = new QCheckBox;
    m_auto = new QCheckBox;
    r->addWidget(m_through);
    r->addWidget(m_auto);
    m_record = new QPushButton;
    m_record->setCheckable(true);
    m_record->setMinimumHeight(44);
    m_record->setStyleSheet(QStringLiteral("QPushButton{font-weight:bold;} QPushButton:checked{background:#d8372b;color:white;}"));
    r->addWidget(m_record);
    m_advice = new QLabel;
    m_advice->setWordWrap(true);
    m_advice->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_advice->setMinimumHeight(m_advice->fontMetrics().lineSpacing() * 4);
    r->addWidget(m_advice);
    lay->addWidget(m_recordBox);

    m_cleanBox = new QGroupBox;
    auto* c = new QGridLayout(m_cleanBox);
    auto* clicks = new QLabel;
    m_labels.push_back({clicks, QT_TR_NOOP("Clicks and crackles:")});
    m_clicks = new QComboBox;
    m_repaired = new QLabel;
    m_repaired->setWordWrap(true);
    m_rumble = new QCheckBox;
    m_full = new QCheckBox;
    c->addWidget(clicks, 0, 0);
    c->addWidget(m_clicks, 0, 1);
    c->addWidget(m_rumble, 1, 0, 1, 2);
    c->addWidget(m_full, 2, 0, 1, 2);
    c->addWidget(m_repaired, 3, 0, 1, 2);
    c->setColumnStretch(1, 1);
    lay->addWidget(m_cleanBox);
    lay->addStretch(1);

    connect(m_on, &QCheckBox::toggled, this, &VinylPanel::applyInput);
    connect(m_device, &QComboBox::activated, this, &VinylPanel::applyInput);
    connect(m_through, &QCheckBox::toggled, this, [this](bool on) { m_studio.setThrough(on); });
    connect(m_auto, &QCheckBox::toggled, this, [this](bool on) { if (!m_filling) QSettings().setValue(QStringLiteral("vinyl/stopAtEnd"), on); });
    const auto cleaning = [this] { if (!m_filling) m_studio.setCleaning({m_clicks->currentIndex(), m_rumble->isChecked()}); };
    connect(m_clicks, &QComboBox::activated, this, cleaning);
    connect(m_rumble, &QCheckBox::toggled, this, cleaning);
    connect(m_full, &QCheckBox::toggled, this, [this](bool on) { if (!m_filling) m_studio.setFullLevel(on); });
    return box;
}

void VinylPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}
void VinylPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    m_filling = true;
    fillInputs();
    m_on->setChecked(m_engine->inputChoice().on);
    m_auto->setChecked(QSettings().value(QStringLiteral("vinyl/stopAtEnd"), false).toBool());
    m_filling = false;
    m_top = 0;
    m_studio.setListening(true);
    applyInput();
    m_timer.start();
    m_studio.open();
    refresh();
}
void VinylPanel::hideEvent(QHideEvent* e) {                // another page; a window put away keeps recording
    if (window()->isMinimized() || e->spontaneous()) { QWidget::hideEvent(e); return; }
    m_studio.stopRecording();
    m_studio.stop();
    m_studio.setListening(false);
    m_through->setChecked(false);                          // never by surprise the next time
    m_timer.stop();
    QWidget::hideEvent(e);
}
bool VinylPanel::mayLeave() {
    if (!m_studio.recording()) return true;
    if (!Dialogs::confirm(this, tr("A side is being recorded"), tr("The recording stops here if you go on. What came before is kept."), tr("Stop the recording"))) return false;
    m_studio.stopRecording();
    return true;
}

void VinylPanel::retranslate() {
    m_menu->setTitle(tr("&Vinyl"));
    m_start->setText(tr("|◀ Start"));
    m_hearClean->setText(tr("Cleaned"));
    m_hearClean->setToolTip(tr("As it will be written."));
    m_hearRaw->setText(tr("As recorded"));
    m_hearRaw->setToolTip(tr("What came from the turntable. The recording itself is never changed."));
    m_export->setText(tr("Make the files..."));
    m_export->setToolTip(tr("Once every side is cleaned."));
    m_addFile->setText(tr("+ Side from a file..."));
    m_addFile->setToolTip(tr("A side recorded elsewhere: WAV, FLAC..."));
    m_paste->setText(tr("Paste the titles"));
    m_paste->setToolTip(tr("Copy the list of the songs from a web page or a text, one a line, then press here. Numbers and lengths are taken out."));
    m_cut->setText(tr("Cut here"));
    m_cut->setToolTip(tr("Two songs from one, at the white line (S)."));
    m_join->setText(tr("Join with the next"));
    m_find->setText(tr("Find the songs"));
    m_find->setToolTip(tr("Looks for the silences again."));
    m_count->setSpecialValueText(tr("As heard"));
    m_count->setSuffix(tr(" songs"));
    m_count->setToolTip(tr("How many songs the sleeve says there are on this side: the best places are then chosen, even for songs without a silence between them."));
    const std::pair<QToolButton*, QString> tools[] = {{m_earlier, tr("This side earlier in the disc")}, {m_later, tr("This side later in the disc")}, {m_removeSide, tr("Take the side out of the disc")}, {m_removeTrack, tr("This is not a song: it is left out of the files")}};
    for (const auto& [b, t] : tools) { b->setToolTip(t); b->setAccessibleName(t); }
    m_view->setToolTip(tr("Click: listen from there. Drag the edge of a song to move it. Wheel: nearer or further, with Shift: along. Double-click: the whole side."));
    m_table->setHorizontalHeaderLabels({QStringLiteral("#"), tr("Title"), tr("Start"), tr("Length")});
    m_discBox->setTitle(tr("The disc"));
    m_recordBox->setTitle(tr("Record a side"));
    m_cleanBox->setTitle(tr("Cleaning"));
    for (const auto& [l, t] : m_labels) l->setText(tr(t));
    m_cover->setToolTip(tr("The front of the sleeve: a photo or a scan, JPEG or PNG"));
    m_cover->setAccessibleName(tr("Cover"));
    m_on->setText(tr("Input"));
    m_on->setToolTip(tr("A turntable needs a phono preamplifier, in it or between it and the sound card: without one, the sound is very soft and has no bass."));
    m_device->setAccessibleName(tr("Input"));
    m_through->setText(tr("Hear the turntable through the computer"));
    m_auto->setText(tr("Stop by itself at the end of the side"));
    m_auto->setToolTip(tr("After half a minute in the last groove."));
    m_rumble->setText(tr("Take out the rumble of the motor (under 20 Hz)"));
    m_full->setText(tr("Bring the disc to full level"));
    m_full->setToolTip(tr("The whole disc louder by the same amount, until its highest peak is at -1 dB. The differences between the songs stay."));
    {
        const QSignalBlocker quiet(m_clicks);
        m_clicks->clear();
        m_clicks->addItems({tr("Leave them"), tr("Light: the clear clicks"), tr("Medium"), tr("Strong: the small crackles too")});
        m_clicks->setCurrentIndex(m_studio.cleaning().clicks);
    }
    m_clicks->setToolTip(tr("Only the few samples under a click are drawn again, from the music around them. All the others stay as they were."));
    m_actStart->setText(tr("Back to the &start"));
    m_actUndo->setText(tr("&Undo"));
    m_actCut->setText(tr("&Cut the song at the white line"));
    m_actPaste->setText(tr("Paste the &titles"));
    m_actFiles->setText(tr("Add a side from a &file..."));
    m_actExport->setText(tr("&Make the files..."));
    m_actNew->setText(tr("&New disc"));
    m_actOpen->setText(tr("&Open a disc..."));
    if (isVisible()) { m_filling = true; fillInputs(); m_filling = false; }
    refresh();
    tick();
}

// ---------------------------------------------------------------- the input

void VinylPanel::fillInputs() {                            // the same one as the instruments'
    m_device->clear();
    m_asioInputs = m_engine->asio();
    const QSettings s;
    if (!m_asioInputs) m_device->addItem(tr("Default input of the system"));
    const std::string wanted = (m_asioInputs ? s.value(QStringLiteral("rig/asioInput"), QStringLiteral("asio:0")) : s.value(QStringLiteral("rig/device"))).toString().toStdString();
    for (const auto& d : m_asioInputs ? m_engine->asioInputs() : rt::audio::AudioOutput::inputs()) {
        m_device->addItem((m_asioInputs ? QStringLiteral("ASIO ") : QString()) + QString::fromStdString(d.name), QString::fromStdString(d.id));
        if (d.id == wanted) m_device->setCurrentIndex(m_device->count() - 1);
    }
}
void VinylPanel::applyInput() {
    if (m_filling) return;
    Engine::InputChoice c = m_engine->inputChoice();       // channel and gain are the instruments'
    c.on = m_on->isChecked();
    c.deviceId = m_device->currentData().toString().toStdString();
    QSettings s;
    s.setValue(QStringLiteral("rig/input"), c.on);
    s.setValue(m_asioInputs ? QStringLiteral("rig/asioInput") : QStringLiteral("rig/device"), QString::fromStdString(c.deviceId));
    m_top = 0;
    m_silent = 0;
    m_engine->setInputChoice(c);
}

void VinylPanel::record() {
    if (m_studio.recording()) { m_studio.stopRecording(); return refresh(); }
    if (!m_on->isChecked()) m_on->setChecked(true);        // opens it
    if (!m_engine->inputOpen()) {
        refresh();
        return Dialogs::warning(this, tr("Record a side"), tr("The input does not open. Is the sound card plugged in, and does the system let SectorRig use the microphone?"));
    }
    QString error;
    if (!m_studio.record(m_engine->sampleRate(), m_auto->isChecked(), error)) { refresh(); return Dialogs::warning(this, tr("Record a side"), tr("The file could not be written: %1").arg(error)); }
    m_live.clear();
    m_chosen = 0;
    refresh();
}

void VinylPanel::showAdvice(float peak) {
    // The highest of the last half minute or so: it comes down slowly.
    m_top = std::max(peak, m_top * .9995f);
    m_silent = peak < 3e-4f ? m_silent + 1 : 0;
    const float db = 20 * std::log10(std::max(1e-5f, m_top));
    QString text, color = QStringLiteral("#8d95a3");
    if (!m_engine->inputOpen()) text = m_on->isChecked() ? tr("The input does not open. Is the sound card plugged in?") : tr("Turn the input on, then play the loudest song of the side to set the level on the sound card.");
    else if (m_silent > 60 && m_top < 1e-2f) text = tr("Nothing comes in. A turntable needs a phono preamplifier; then its two leads go in the two line inputs of the sound card.");
    else {
        const QString top = tr("Highest: %1 dB.").arg(db, 0, 'f', 1) + QLatin1Char(' ');
        if (db > -.5f) { text = top + tr("Too loud: it is cut off. Turn the input of the sound card down."); color = QStringLiteral("#ff6b4d"); }
        else if (db > -3) { text = top + tr("A little too loud: turn the input down slightly."); color = QStringLiteral("#ffb84d"); }
        else if (db > -16) { text = top + tr("The level is right."); color = QStringLiteral("#53d18a"); }
        else text = top + tr("Quiet: turn the input up, until the loudest moments reach about -6 dB.");
    }
    if (m_advice->text() != text) { m_advice->setText(text); m_advice->setStyleSheet(QStringLiteral("color:%1;").arg(color)); }
}

// ---------------------------------------------------------------- as it is

void VinylPanel::refresh() {
    const auto& sides = m_studio.sides();
    const auto* s = side();
    const bool recording = m_studio.recording();
    m_filling = true;
    // A button a side: made again when there are more or fewer.
    std::vector<int> ids;
    for (const auto& q : sides) ids.push_back(q.id);
    std::vector<int> have;
    for (int i = 0; i < m_sideRow->count(); ++i) if (auto* b = qobject_cast<QAbstractButton*>(m_sideRow->itemAt(i)->widget()); b && m_sideButtons->id(b) > 0) have.push_back(m_sideButtons->id(b));
    if (ids != have) {
        for (QAbstractButton* b : m_sideButtons->buttons()) { m_sideButtons->removeButton(b); m_sideRow->removeWidget(b); b->hide(); b->deleteLater(); }
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            auto* b = new QPushButton;
            b->setCheckable(true);
            b->setStyleSheet(QStringLiteral("QPushButton:checked{background:#ff9a2e;color:#141414;font-weight:bold;}"));
            m_sideButtons->addButton(b, ids[static_cast<size_t>(i)]);
            m_sideRow->insertWidget(i, b);
        }
    }
    int first = 1, rank = 0, at = -1;
    for (const auto& q : sides) {
        auto* b = m_sideButtons->button(q.id);
        b->setText(tr("Side %1").arg(VinylStudio::letter(rank)));
        b->setChecked(q.id == m_studio.current());
        if (q.id == m_studio.current()) at = rank;
        if (at < 0) first += static_cast<int>(q.tracks.size());
        ++rank;
    }
    const int n = s ? static_cast<int>(s->tracks.size()) : 0;
    m_chosen = std::clamp(m_chosen, 0, std::max(0, n - 1));
    if (!m_table->isPersistentEditorOpen(m_table->currentItem())) m_table->setRowCount(n);
    for (int i = 0; i < std::min(n, m_table->rowCount()); ++i) {
        const VinylTrack& t = s->tracks[static_cast<size_t>(i)];
        const QString cells[] = {QString::number(first + i), QString::fromStdString(t.title), minutes(seconds(t.start)), minutes(seconds(t.end - t.start))};
        for (int c = 0; c < 4; ++c) {
            QTableWidgetItem* it = m_table->item(i, c);
            if (!it) {
                it = new QTableWidgetItem;
                m_table->setItem(i, c, it);
                if (c != 1) { it->setTextAlignment(Qt::AlignCenter); it->setFlags(it->flags() & ~Qt::ItemIsEditable); }
            }
            if (it->text() != cells[c]) it->setText(cells[c]);
        }
    }
    if (n && m_table->currentRow() != m_chosen) m_table->setCurrentCell(m_chosen, 1);
    m_view->setFirst(first);
    m_view->setSelected(n ? m_chosen : -1);
    m_view->setLive(recording ? &m_live : nullptr);
    const auto text = [](QLineEdit* e, const std::string& t) { const QString q = QString::fromStdString(t); if (!e->hasFocus() && e->text() != q) e->setText(q); };
    text(m_title, m_studio.disc.title);
    text(m_artist, m_studio.disc.artist);
    text(m_year, m_studio.disc.year);
    text(m_genre, m_studio.disc.genre);
    const QString cover = QString::fromStdString(m_studio.disc.cover);
    if (m_cover->property("shown").toString() != cover || !m_cover->property("shown").isValid()) {
        const QPixmap p(cover);
        m_cover->setIcon(p.isNull() ? QIcon() : QIcon(p.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        m_cover->setProperty("shown", cover);
    }
    m_cover->setText(m_cover->icon().isNull() ? tr("Cover") : QString());
    m_clicks->setCurrentIndex(m_studio.cleaning().clicks);
    m_rumble->setChecked(m_studio.cleaning().rumble);
    m_full->setChecked(m_studio.fullLevel());
    m_hearClean->setChecked(m_studio.hearClean());
    m_hearRaw->setChecked(!m_studio.hearClean());
    m_filling = false;

    const bool ready = s && s->wave && !recording;
    for (QWidget* w : std::initializer_list<QWidget*>{m_start, m_play, m_hearClean, m_hearRaw, m_cut, m_find, m_count}) w->setEnabled(ready);
    m_paste->setEnabled(m_studio.songs() > 0 && !recording);
    m_join->setEnabled(ready && m_chosen + 1 < n);
    m_removeTrack->setEnabled(ready && n > 0);
    m_earlier->setEnabled(at > 0 && !recording);
    m_later->setEnabled(at >= 0 && at + 1 < rank && !recording);
    m_removeSide->setEnabled(s && !recording);
    m_addFile->setEnabled(!recording);
    for (QAbstractButton* b : m_sideButtons->buttons()) b->setEnabled(!recording);
    for (QWidget* w : std::initializer_list<QWidget*>{m_on, m_device, m_auto}) w->setEnabled(!recording);
    m_export->setEnabled(m_studio.songs() > 0 && !recording && m_studio.ready());
    const bool here = isVisible();
    m_actExport->setEnabled(here && m_export->isEnabled());
    m_actPlay->setEnabled(here && ready);
    for (QAction* a : {m_actRecord, m_actNew, m_actOpen}) a->setEnabled(here);
    m_actStart->setEnabled(here && ready);
    m_actCut->setEnabled(here && ready);
    m_actPaste->setEnabled(here && m_paste->isEnabled());
    m_actFiles->setEnabled(here && !recording);
    m_actUndo->setEnabled(here && m_studio.canUndo() && !recording);
    m_record->setChecked(recording);
    const QString press = recording ? tr("■ Stop the recording") : tr("● Record side %1").arg(VinylStudio::letter(rank));
    m_record->setText(press);
    m_actRecord->setText(recording ? tr("Stop the &recording") : tr("&Record a side"));
    const bool cleaned = s && s->clean && s->cleaned == m_studio.cleaning();
    m_repaired->setText(!cleaned ? QString() : s->repaired < 0 ? tr("There is no room on the disk for the cleaned copy: it is heard as recorded.") : m_studio.cleaning().clicks ? tr("Clicks taken out of this side: %1").arg(s->repaired) : QString());
    m_view->update();
    scrollBar();
    tick();
}

void VinylPanel::scrollBar() {
    const QSignalBlocker quiet(m_scroll);
    const int64_t n = m_view->length(), span = std::min(n, m_view->span());
    m_scroll->setRange(0, static_cast<int>((n - span) / 480));
    m_scroll->setPageStep(std::max(1, static_cast<int>(span / 480)));
    m_scroll->setSingleStep(std::max(1, static_cast<int>(span / 4800)));
    m_scroll->setValue(static_cast<int>(m_view->from() / 480));
}

void VinylPanel::tick() {
    float l = 0, r = 0;
    m_studio.takeInputPeaks(l, r);
    const bool recording = m_studio.recording(), on = m_studio.playing();
    m_studio.tick();
    auto& m = m_studio.master();
    const float pl = m.peakL.exchange(0), pr = m.peakR.exchange(0);
    if (on) m_meter->setPeaks(pl, pr); else m_meter->setPeaks(l, r);
    showAdvice(std::max(l, r));
    if (recording) {
        m_studio.livePeaks(m_live);
        m_view->update();
        m_time->setText(minutes(m_studio.recorded()));
        m_state->setText(m_studio.recorded() < 8 ? tr("Lower the needle.") : tr("Recording side %1...").arg(VinylStudio::letter(static_cast<int>(m_studio.sides().size()))));
        return;
    }
    const QString play = on ? tr("■ Stop") : tr("▶ Play");
    if (m_play->text() != play || m_actPlay->text().isEmpty()) { m_play->setText(play); m_actPlay->setText(on ? tr("Sto&p") : tr("&Play")); }
    const int64_t at = m_studio.position(), n = m_view->length();
    m_time->setText(QStringLiteral("%1 / %2").arg(minutes(seconds(std::min(at, n))), minutes(seconds(n))));
    m_view->setPosition(at);
    if (on) if (const auto* s = side()) for (int i = 0; i < static_cast<int>(s->tracks.size()); ++i) {      // the song being heard is the one shown
        const auto& t = s->tracks[static_cast<size_t>(i)];
        if (at >= t.start && at < t.start + kRate / 10 && i != m_chosen && !m_view->underMouse() && !m_table->hasFocus()) { m_chosen = i; refresh(); return; }
    }
    double progress = 0;
    using Busy = VinylStudio::Busy;
    const Busy b = m_studio.busy(progress);
    const int songs = m_studio.songs();
    int64_t all = 0;
    for (const auto& s : m_studio.sides()) for (const auto& t : s.tracks) all += t.end - t.start;
    m_state->setText(b == Busy::Reading ? tr("Reading the side...") : b == Busy::Finding ? tr("Looking for the songs...") : b == Busy::Cleaning ? tr("Cleaning: %1 %").arg(static_cast<int>(progress * 100)) : songs ? tr("%1 songs, %2").arg(songs).arg(minutes(seconds(all))) : QString());
}

// ---------------------------------------------------------------- titles, cover, files

void VinylPanel::pasteTitles() {
    const auto t = titlesFrom(QGuiApplication::clipboard()->text().toStdString());
    if (t.empty()) return Dialogs::information(this, tr("Paste the titles"), tr("Copy the list of the songs first, from a web page or a text: one song a line."));
    const int songs = m_studio.songs(), n = static_cast<int>(t.size());
    if (n != songs && !Dialogs::confirm(this, tr("Paste the titles"), tr("The list has %1 titles, the disc has %2 songs. The titles are given in order, from the first song.").arg(n).arg(songs), tr("Paste"))) return;
    m_studio.setTitles(t);
}
void VinylPanel::askCover() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Cover"), QFileInfo(QString::fromStdString(m_studio.disc.cover)).absolutePath(), tr("Pictures (*.jpg *.jpeg *.png)"));
    if (path.isEmpty()) return;
    if (QPixmap(path).isNull()) return Dialogs::warning(this, tr("Cover"), tr("This picture cannot be read."));
    m_studio.disc.cover = path.toStdString();
    m_studio.touched();
}
void VinylPanel::addFiles(const QStringList& files) {
    if (m_studio.recording()) return;
    QStringList bad;
    for (const QString& f : files) if (!m_studio.addFile(f)) bad << QDir::toNativeSeparators(f);
    if (!bad.isEmpty()) Dialogs::warning(this, tr("Side from a file"), tr("This is not a sound that can be read:\n%1").arg(bad.join(QLatin1Char('\n'))));
}
void VinylPanel::askFiles() {
    QSettings s;
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Side from a file"), s.value(QStringLiteral("vinyl/filesFolder"), VinylStudio::folder()).toString(), tr("Sounds (*.wav *.flac *.aif *.aiff *.ogg *.opus *.mp3)"));
    if (files.isEmpty()) return;
    s.setValue(QStringLiteral("vinyl/filesFolder"), QFileInfo(files.first()).absolutePath());
    addFiles(files);
}
void VinylPanel::askOpen() {
    if (!mayLeave()) return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open a disc"), VinylStudio::folder(), tr("SectorRig vinyl (*.srigvinyl)"));
    if (!path.isEmpty() && !m_studio.openFile(path)) Dialogs::warning(this, tr("Open a disc"), tr("This file is not a disc of SectorRig."));
}

void VinylPanel::exportDisc() {
    if (m_studio.songs() == 0 || m_studio.recording() || !m_studio.ready()) return;
    if (focusWidget()) focusWidget()->clearFocus();
    QSettings s;
    const QString title = tr("Make the files");
    QDialog d(this);
    d.setWindowTitle(title);
    auto* lay = new QVBoxLayout(&d);
    lay->addWidget(new QLabel(tr("A file for each song, with its title, its number and the cover:")));
    auto* flac = new QCheckBox(QStringLiteral("FLAC"));
    flac->setToolTip(tr("Nothing is lost: the format to keep."));
    flac->setChecked(s.value(QStringLiteral("vinyl/flac"), true).toBool());
    auto* format = new QComboBox;
    format->addItems({tr("24 bits, 48 kHz (as recorded)"), tr("16 bits, 44.1 kHz (as a CD, half the size)")});
    format->setCurrentIndex(std::clamp(s.value(QStringLiteral("vinyl/flacFormat"), 0).toInt(), 0, 1));
    auto* mp3 = new QCheckBox(tr("MP3 at 320 kbit/s, for the car or the phone"));
    mp3->setChecked(s.value(QStringLiteral("vinyl/mp3"), false).toBool());
    auto* gaps = new QCheckBox(tr("Keep the silences between the songs, as on the disc"));
    gaps->setChecked(s.value(QStringLiteral("vinyl/gaps"), true).toBool());
    auto* row = new QHBoxLayout;
    row->addWidget(flac);
    row->addWidget(format, 1);
    lay->addLayout(row);
    lay->addWidget(mp3);
    lay->addSpacing(8);
    lay->addWidget(gaps);
    connect(flac, &QCheckBox::toggled, format, &QWidget::setEnabled);
    format->setEnabled(flac->isChecked());
    QStringList notes;
    if (m_studio.disc.title.empty() || m_studio.disc.artist.empty()) notes << tr("The disc has no title or no artist.");
    int nameless = 0;
    for (const auto& q : m_studio.sides()) for (const VinylTrack& t : q.tracks) nameless += t.title.empty();
    if (nameless) notes << tr("Songs without a title: %1").arg(nameless);
    if (m_studio.disc.cover.empty()) notes << tr("There is no cover.");
    for (const auto& q : m_studio.sides()) if (q.lost) notes << tr("Not found: %1").arg(QDir::toNativeSeparators(q.file));
    if (!notes.isEmpty()) {
        auto* l = new QLabel(tr("To know:") + QStringLiteral("\n• ") + notes.join(QStringLiteral("\n• ")));
        l->setWordWrap(true);
        l->setStyleSheet(QStringLiteral("color:#ffb84d; padding-top:8px;"));
        lay->addWidget(l);
    }
    auto* box = new QDialogButtonBox;
    auto* yes = box->addButton(tr("Choose the folder..."), QDialogButtonBox::AcceptRole);
    box->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    const auto any = [=] { yes->setEnabled(flac->isChecked() || mp3->isChecked()); };
    for (QCheckBox* c : {flac, mp3}) connect(c, &QCheckBox::toggled, &d, any);
    any();
    lay->addWidget(box);
    d.setMinimumWidth(480);
    if (d.exec() != QDialog::Accepted) return;
    s.setValue(QStringLiteral("vinyl/flac"), flac->isChecked());
    s.setValue(QStringLiteral("vinyl/flacFormat"), format->currentIndex());
    s.setValue(QStringLiteral("vinyl/mp3"), mp3->isChecked());
    s.setValue(QStringLiteral("vinyl/gaps"), gaps->isChecked());
    QDir().mkpath(VinylStudio::folder());
    const QString folder = QFileDialog::getExistingDirectory(this, title, s.value(QStringLiteral("vinyl/exportFolder"), VinylStudio::folder()).toString());
    if (folder.isEmpty()) return;
    s.setValue(QStringLiteral("vinyl/exportFolder"), folder);
    m_studio.stop();

    const QString artist = QString::fromStdString(m_studio.disc.artist), disc = m_studio.disc.title.empty() ? tr("Disc") : QString::fromStdString(m_studio.disc.title);
    const QString name = safeName(artist.isEmpty() ? disc : artist + QStringLiteral(" - ") + disc);
    QString made = QDir(folder).filePath(name);
    for (int k = 2; QFileInfo::exists(made); ++k) made = QDir(folder).filePath(QStringLiteral("%1 (%2)").arg(name).arg(k));     // nothing is written over
    const QDir into(made);
    std::string coverType;
    const auto cover = coverFrom(m_studio.disc.cover, coverType);
    // What is written, gathered now: the page may change nothing of it.
    struct Part { std::shared_ptr<const Wave> wave; std::vector<VinylTrack> tracks; };
    std::vector<Part> parts;
    std::vector<Tags> tags;
    std::vector<QString> files;
    const Cleaning how = m_studio.cleaning();
    for (const auto& q : m_studio.sides()) {
        if (!q.wave || q.tracks.empty()) continue;
        parts.push_back({how.clicks == 0 && !how.rumble ? q.wave : q.clean, q.tracks});
        for (const VinylTrack& t : q.tracks) {
            const int i = static_cast<int>(tags.size()) + 1;
            Tags g;
            g.title = t.title;
            g.artist = g.albumArtist = m_studio.disc.artist;
            g.album = m_studio.disc.title;
            g.year = m_studio.disc.year;
            g.genre = m_studio.disc.genre;
            g.track = i;
            g.cover = cover;
            g.coverType = coverType;
            tags.push_back(g);
            files.push_back(QStringLiteral("%1 %2").arg(i, 2, 10, QLatin1Char('0')).arg(t.title.empty() ? tr("Song %1").arg(i) : safeName(QString::fromStdString(t.title))).trimmed());
        }
    }
    if (tags.empty()) return;
    for (Tags& g : tags) g.tracks = static_cast<int>(tags.size());
    std::vector<Output> outputs;
    const bool both = flac->isChecked() && mp3->isChecked();
    const auto set = [&](const QString& sub, FileKind kind, int rate) {
        Output o;
        o.kind = kind;
        o.rate = rate;
        o.tags = tags;
        const QDir to(both ? into.filePath(sub) : made);
        to.mkpath(QStringLiteral("."));
        for (const QString& f : files) o.files.push_back(to.filePath(f + QLatin1Char('.') + QLatin1String(ending(kind))).toStdString());
        outputs.push_back(std::move(o));
    };
    if (flac->isChecked()) { const bool cd = format->currentIndex() == 1; set(QStringLiteral("FLAC"), cd ? FileKind::Flac16 : FileKind::Flac24, cd ? 44100 : 48000); }
    if (mp3->isChecked()) set(QStringLiteral("MP3"), FileKind::Mp3, 44100);
    const bool full = m_studio.fullLevel(), keepGaps = gaps->isChecked();
    std::string error;
    bool ok = false;
    float gain = 1;
    const bool went = Dialogs::work(this, title, tr("Writing the songs..."), [&](std::atomic<double>& progress, std::atomic<bool>& cancel) {
        std::vector<VinylPiece> pieces;
        float top = 0;
        for (const Part& p : parts) {
            for (size_t i = 0; i < p.tracks.size(); ++i) {
                VinylPiece v;
                v.wave = p.wave;
                v.start = p.tracks[i].start;
                v.end = std::min(p.tracks[i].end, p.wave->frames);
                const bool follows = i + 1 < p.tracks.size(), joined = follows && p.tracks[i + 1].start == p.tracks[i].end, after = i > 0 && p.tracks[i - 1].end == p.tracks[i].start;
                const bool through = follows && (joined || (keepGaps && p.tracks[i + 1].start - p.tracks[i].end < 10 * kRate));
                if (through) v.end = p.tracks[i + 1].start;
                const bool from = i > 0 && (after || (keepGaps && p.tracks[i].start - p.tracks[i - 1].end < 10 * kRate));
                // The noise of the groove comes and goes softly, except where one song goes on into the next.
                v.fadeIn = from ? 0 : kRate / 50;
                v.fadeOut = through ? 0 : kRate / 3;
                pieces.push_back(v);
                top = std::max(top, peakOf(*v.wave, v.start, v.end));
            }
        }
        if (full && top > 1e-3f) gain = std::min(31.6f, .891f / top);
        ok = writeVinyl(pieces, gain, outputs, &progress, &cancel, error);
    });
    if (went && ok && !cover.empty()) {
        QFile f(into.filePath(QStringLiteral("cover.") + QLatin1String(coverType == "image/png" ? "png" : "jpg")));
        if (f.open(QIODevice::WriteOnly)) f.write(reinterpret_cast<const char*>(cover.data()), static_cast<qint64>(cover.size()));
    }
    if (!went || !ok) QDir(made).removeRecursively();        // a folder this made, nothing else in it
    if (!went) return;
    if (!ok) return Dialogs::warning(this, title, tr("The file could not be written: %1").arg(QString::fromStdString(error)));
    if (Dialogs::confirm(this, title, tr("%1 songs are in %2").arg(static_cast<int>(tags.size())).arg(QDir::toNativeSeparators(made)), tr("Show in folder"))) QDesktopServices::openUrl(QUrl::fromLocalFile(made));
}
