// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlbumPanel.h"

#include <QAction>
#include <QAbstractItemView>
#include <QBrush>
#include <QBuffer>
#include <QByteArray>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QIcon>
#include <QImage>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaObject>
#include <QMimeData>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QSlider>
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
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>

#include "AlbumView.h"
#include "ArrangePanel.h"
#include "Dialogs.h"
#include "FxWindow.h"
#include "MixHand.h"
#include "VuMeter.h"
#include "arrange/AlbumFiles.h"
#include "core/Version.h"

using namespace rt::arrange;
using rt::audio::AlbumStudio;
using rt::audio::Engine;

namespace {

QString minutes(double s) { const auto n = static_cast<long long>(std::max(0.0, s)); return QStringLiteral("%1:%2").arg(n / 60).arg(n % 60, 2, 10, QLatin1Char('0')); }
QString one(double v) { return QString::number(v, 'f', 1); }

QString safeName(QString name) {                           // for every system
    for (QChar& c : name) if (QStringLiteral("<>:\"/\\|?*").contains(c) || c.unicode() < 32) c = QLatin1Char('_');
    name = name.trimmed().left(100);
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) name.chop(1);
    return name;
}

// Where a mastering can begin from. Each value: block, knob, value; what is not named goes back to its default.
struct Set { const char *block, *knob; float value; };
struct Preset { const char *name, *info; std::vector<Set> sets; };
const std::vector<Preset>& presets() {
    static const std::vector<Preset> all{
        {QT_TR_NOOP("Neutral"), QT_TR_NOOP("Nothing but the loudness and the limiter."), {}},
        {QT_TR_NOOP("Clean"), QT_TR_NOOP("The rumble taken out, the three bands barely held."),
         {{"studio.eq", "lowcut", 26}, {"studio.bands", "lowthreshold", -22}, {"studio.bands", "lowratio", 1.6f}, {"studio.bands", "midthreshold", -20}, {"studio.bands", "midratio", 1.3f},
          {"studio.bands", "highthreshold", -32}, {"studio.bands", "highratio", 1.3f}, {"studio.width", "mono", 70}}},
        {QT_TR_NOOP("Rock"), QT_TR_NOOP("A firm bass, guitars that come forward, some air."),
         {{"studio.eq", "lowcut", 30}, {"studio.eq", "freq1", 280}, {"studio.eq", "gain1", -1.2f}, {"studio.eq", "q1", .8f}, {"studio.eq", "freq3", 3200}, {"studio.eq", "gain3", 1}, {"studio.eq", "q3", .7f}, {"studio.eq", "high", 1},
          {"studio.bands", "lowthreshold", -24}, {"studio.bands", "lowratio", 2.4f}, {"studio.bands", "lowgain", 1}, {"studio.bands", "midthreshold", -22}, {"studio.bands", "midratio", 1.8f}, {"studio.bands", "midgain", .8f},
          {"studio.bands", "highthreshold", -32}, {"studio.bands", "highratio", 1.5f}, {"studio.width", "mono", 110}, {"studio.width", "width", 106}}},
        {QT_TR_NOOP("Warm"), QT_TR_NOOP("Rounder in the low, softer in the high."),
         {{"studio.eq", "lowcut", 24}, {"studio.eq", "low", 1.2f}, {"studio.eq", "lowfreq", 130}, {"studio.eq", "freq3", 3500}, {"studio.eq", "gain3", -1}, {"studio.eq", "q3", .7f}, {"studio.eq", "high", -.8f},
          {"studio.bands", "lowthreshold", -22}, {"studio.bands", "lowratio", 1.8f}, {"studio.bands", "midthreshold", -20}, {"studio.bands", "midratio", 1.4f}, {"studio.bands", "highthreshold", -36}, {"studio.bands", "highratio", 1.8f}, {"studio.width", "mono", 80}}},
        {QT_TR_NOOP("Bright and open"), QT_TR_NOOP("More air and more width, the low kept straight."),
         {{"studio.eq", "lowcut", 28}, {"studio.eq", "freq1", 320}, {"studio.eq", "gain1", -1}, {"studio.eq", "q1", .8f}, {"studio.eq", "highfreq", 9500}, {"studio.eq", "high", 2},
          {"studio.bands", "lowthreshold", -22}, {"studio.bands", "lowratio", 1.8f}, {"studio.bands", "highthreshold", -34}, {"studio.bands", "highratio", 1.4f}, {"studio.width", "width", 115}, {"studio.width", "mono", 120}}},
        {QT_TR_NOOP("Acoustic"), QT_TR_NOOP("Nearly nothing: the strength of the playing stays."),
         {{"studio.eq", "lowcut", 32}, {"studio.eq", "freq1", 220}, {"studio.eq", "gain1", -.8f}, {"studio.eq", "q1", .8f}, {"studio.eq", "highfreq", 10000}, {"studio.eq", "high", .8f}, {"studio.bands", "midthreshold", -18}, {"studio.bands", "midratio", 1.2f}}},
    };
    return all;
}

} // namespace

AlbumPanel::AlbumPanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine), m_studio(engine->album()), m_album(m_studio.album()) {
    setAcceptDrops(true);
    m_menu = new QMenu;   // MainWindow puts it in the bar
    connect(this, &QObject::destroyed, m_menu, &QObject::deleteLater);
    m_hand = new MixHand(m_album.desk(), this);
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
    m_hearMaster = new QPushButton;
    m_hearBefore = new QPushButton;
    m_hearReference = new QPushButton;
    m_state = new QLabel;
    m_export = new QPushButton;
    for (QWidget* w : std::initializer_list<QWidget*>{m_start, m_play, m_time}) bar->addWidget(w);
    bar->addSpacing(12);
    for (QPushButton* b : {m_hearMaster, m_hearBefore, m_hearReference}) {
        b->setCheckable(true);
        b->setStyleSheet(QStringLiteral("QPushButton:checked{background:#ff9a2e;color:#141414;font-weight:bold;}"));
        bar->addWidget(b);
    }
    bar->addSpacing(12);
    bar->addWidget(m_state, 1);
    bar->addWidget(m_export);
    lay->addLayout(bar);
    auto* top = new QHBoxLayout;
    m_view = new AlbumView(m_album);
    m_view->setFixedHeight(112);
    top->addWidget(m_view, 1);
    m_meter = new VuMeter;
    m_meter->setFixedHeight(112);
    top->addWidget(m_meter);
    m_now = new QLabel;
    m_now->setAlignment(Qt::AlignCenter);
    m_now->setMinimumWidth(m_now->fontMetrics().horizontalAdvance(QStringLiteral("Begrenzer -88.8 dB  ")));
    top->addWidget(m_now);
    lay->addLayout(top);
    auto* split = new QSplitter(Qt::Horizontal);
    split->setChildrenCollapsible(false);
    split->addWidget(makeSongs());
    split->addWidget(makeMastering());
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    split->setSizes({720, 580});
    lay->addWidget(split, 1);

    m_actPlay = m_menu->addAction(QString(), this, [this] { m_studio.playing() ? m_studio.stop() : m_studio.play(); tick(); });
    m_actPlay->setShortcut(Qt::Key_Space);
    m_actStart = m_menu->addAction(QString(), this, [this] { m_studio.seek(0); tick(); });
    m_actStart->setShortcut(Qt::Key_Home);
    m_actBefore = m_menu->addAction(QString(), this, [this] { go(-1); });
    m_actBefore->setShortcut(Qt::Key_PageUp);
    m_actNext = m_menu->addAction(QString(), this, [this] { go(1); });
    m_actNext->setShortcut(Qt::Key_PageDown);
    m_menu->addSeparator();
    m_actMix = m_menu->addAction(QString(), this, &AlbumPanel::mixWanted);
    m_actFiles = m_menu->addAction(QString(), this, &AlbumPanel::askFiles);
    m_actFiles->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_actExport = m_menu->addAction(QString(), this, &AlbumPanel::exportAlbum);
    m_actExport->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    m_menu->addSeparator();
    m_actNew = m_menu->addAction(QString(), this, [this] {
        if (!m_album.songs().empty() && !Dialogs::confirm(this, tr("New album"), tr("The album open now is saved: %1").arg(QDir::toNativeSeparators(m_studio.file())), tr("New album"))) return;
        m_studio.startNew();
    });
    m_actOpen = m_menu->addAction(QString(), this, &AlbumPanel::askOpen);
    m_actSaveAs = m_menu->addAction(QString(), this, &AlbumPanel::askSaveAs);

    connect(m_play, &QPushButton::clicked, m_actPlay, &QAction::trigger);
    connect(m_start, &QPushButton::clicked, m_actStart, &QAction::trigger);
    connect(m_export, &QPushButton::clicked, m_actExport, &QAction::trigger);
    connect(m_addMix, &QPushButton::clicked, m_actMix, &QAction::trigger);
    connect(m_addFiles, &QPushButton::clicked, m_actFiles, &QAction::trigger);
    connect(m_hearMaster, &QPushButton::clicked, this, [this] { m_studio.setHear(AlbumStudio::Hear::Master); });
    connect(m_hearBefore, &QPushButton::clicked, this, [this] { m_studio.setHear(AlbumStudio::Hear::Before); });
    connect(m_hearReference, &QPushButton::clicked, this, [this] {
        if (!m_studio.hasReference()) askReference();
        m_studio.setHear(AlbumStudio::Hear::Reference);
        refresh();
    });
    connect(m_view, &AlbumView::seekWanted, this, [this](qint64 f) { m_studio.seek(f); tick(); });
    connect(m_view, &AlbumView::songClicked, this, &AlbumPanel::choose);
    connect(m_hand, &MixHand::changed, this, [this] { m_studio.touched(true); });
    connect(m_fx, &FxWindow::edited, this, [this] { m_studio.touched(true); m_fx->refresh(); });
    connect(&m_studio, &AlbumStudio::changed, this, &AlbumPanel::refresh);
    connect(&m_studio, &AlbumStudio::measured, this, &AlbumPanel::refresh);
    connect(&m_studio, &AlbumStudio::opened, this, [this](const QStringList& missing) {
        m_chosen = m_album.songs().empty() ? 0 : m_album.songs().front().id;
        m_fx->showTrack(m_album.track());
        refresh();
        if (!missing.isEmpty()) Dialogs::warning(window(), tr("Album"), tr("Not found, or not readable:\n%1\nThey keep their place in the album's file: put them back, and open it again.").arg(missing.join(QLatin1Char('\n'))));
    });
    m_fx->showTrack(m_album.track());
    retranslate();
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &AlbumPanel::tick);
}

QWidget* AlbumPanel::makeSongs() {
    auto* box = new QWidget;
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 6, 0);
    m_table = new QTableWidget(0, 8);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setMinimumHeight(120);
    lay->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
        const int r = m_table->currentRow();
        if (!m_filling && r >= 0 && r < static_cast<int>(m_album.songs().size())) choose(m_album.songs()[static_cast<size_t>(r)].id);
    });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int r, int) {
        if (r < 0 || r >= static_cast<int>(m_album.songs().size())) return;
        m_studio.seek(m_album.start(r));
        if (!m_studio.playing()) m_studio.play();
    });
    auto* row = new QHBoxLayout;
    m_addMix = new QPushButton;
    m_addFiles = new QPushButton;
    m_up = new QToolButton;
    m_up->setText(QStringLiteral("▲"));
    m_down = new QToolButton;
    m_down->setText(QStringLiteral("▼"));
    m_remove = new QToolButton;
    m_remove->setText(QStringLiteral("✕"));
    row->addWidget(m_addMix);
    row->addWidget(m_addFiles);
    row->addStretch(1);
    for (QToolButton* b : {m_up, m_down, m_remove}) row->addWidget(b);
    connect(m_up, &QToolButton::clicked, this, [this] { m_album.move(m_chosen, -1); m_studio.touched(); });
    connect(m_down, &QToolButton::clicked, this, [this] { m_album.move(m_chosen, 1); m_studio.touched(); });
    connect(m_remove, &QToolButton::clicked, this, &AlbumPanel::removeSong);
    lay->addLayout(row);

    const auto label = [this](const char* text) { auto* l = new QLabel; m_labels.push_back({l, text}); return l; };
    const auto spin = [](double min, double max, double step, const char* unit) {
        auto* s = new QDoubleSpinBox;
        s->setRange(min, max);
        s->setDecimals(1);
        s->setSingleStep(step);
        s->setSuffix(QLatin1Char(' ') + QLatin1String(unit));
        s->setKeyboardTracking(false);
        return s;
    };
    m_songBox = new QGroupBox;
    auto* g = new QGridLayout(m_songBox);
    m_title = new QLineEdit;
    m_artist = new QLineEdit;
    m_isrc = new QLineEdit;
    m_isrcNext = new QPushButton;
    m_gap = spin(-15, 30, .5, "s");
    m_level = spin(-6, 6, .5, "dB");
    m_fadeIn = spin(0, 20, .5, "s");
    m_fadeOut = spin(0, 30, .5, "s");
    g->addWidget(label(QT_TR_NOOP("Title:")), 0, 0);
    g->addWidget(m_title, 0, 1, 1, 3);
    g->addWidget(label(QT_TR_NOOP("Artist:")), 0, 4);
    g->addWidget(m_artist, 0, 5, 1, 3);
    g->addWidget(label(QT_TR_NOOP("Silence before:")), 1, 0);
    g->addWidget(m_gap, 1, 1);
    g->addWidget(label(QT_TR_NOOP("Level:")), 1, 2);
    g->addWidget(m_level, 1, 3);
    g->addWidget(label(QT_TR_NOOP("Fades:")), 1, 4);
    g->addWidget(m_fadeIn, 1, 5);
    g->addWidget(m_fadeOut, 1, 6);
    g->addWidget(label(QT_TR_NOOP("ISRC:")), 2, 0);
    g->addWidget(m_isrc, 2, 1, 1, 3);
    g->addWidget(m_isrcNext, 2, 4, 1, 4, Qt::AlignLeft);
    g->setColumnStretch(3, 1);
    g->setColumnStretch(7, 1);
    lay->addWidget(m_songBox);
    connect(m_title, &QLineEdit::editingFinished, this, [this] { changeSong([this](Song& s) { s.title = m_title->text().trimmed().toStdString(); }); });
    connect(m_artist, &QLineEdit::editingFinished, this, [this] { changeSong([this](Song& s) { s.artist = m_artist->text().trimmed().toStdString(); }); });
    connect(m_isrc, &QLineEdit::editingFinished, this, [this] {
        const std::string code = cleanIsrc(m_isrc->text().toStdString());
        if (code.empty() && !m_isrc->text().trimmed().isEmpty()) return;      // stays in red, not kept
        changeSong([&](Song& s) { s.isrc = code; });
    });
    connect(m_isrc, &QLineEdit::textChanged, this, [this](const QString& t) { m_isrc->setStyleSheet(t.trimmed().isEmpty() || !cleanIsrc(t.toStdString()).empty() ? QString() : QStringLiteral("color:#ff5b4d;")); });
    connect(m_isrcNext, &QPushButton::clicked, this, &AlbumPanel::continueIsrc);
    connect(m_gap, &QDoubleSpinBox::valueChanged, this, [this](double v) { changeSong([v](Song& s) { s.gap = v; }); });
    connect(m_level, &QDoubleSpinBox::valueChanged, this, [this](double v) { changeSong([v](Song& s) { s.offset = v; }); });
    connect(m_fadeIn, &QDoubleSpinBox::valueChanged, this, [this](double v) { changeSong([v](Song& s) { s.fadeIn = std::min<int64_t>(s.wave->frames, std::llround(v * kRate)); }); });
    connect(m_fadeOut, &QDoubleSpinBox::valueChanged, this, [this](double v) { changeSong([v](Song& s) { s.fadeOut = std::min<int64_t>(s.wave->frames, std::llround(v * kRate)); }); });

    m_albumBox = new QGroupBox;
    auto* a = new QGridLayout(m_albumBox);
    m_albumTitle = new QLineEdit;
    m_albumArtist = new QLineEdit;
    m_year = new QLineEdit;
    m_year->setMaxLength(4);
    m_genre = new QLineEdit;
    m_cover = new QPushButton;
    m_cover->setIconSize(QSize(64, 64));
    m_cover->setFixedSize(76, 76);
    a->addWidget(m_cover, 0, 0, 2, 1);
    a->addWidget(label(QT_TR_NOOP("Title:")), 0, 1);
    a->addWidget(m_albumTitle, 0, 2);
    a->addWidget(label(QT_TR_NOOP("Artist:")), 0, 3);
    a->addWidget(m_albumArtist, 0, 4);
    a->addWidget(label(QT_TR_NOOP("Year:")), 1, 1);
    a->addWidget(m_year, 1, 2);
    a->addWidget(label(QT_TR_NOOP("Genre:")), 1, 3);
    a->addWidget(m_genre, 1, 4);
    a->setColumnStretch(2, 1);
    a->setColumnStretch(4, 1);
    lay->addWidget(m_albumBox);
    const auto keep = [this](QLineEdit* e, std::string Album::* what) {
        connect(e, &QLineEdit::editingFinished, this, [this, e, what] {
            const std::string t = e->text().trimmed().toStdString();
            if (m_filling || m_album.*what == t) return;
            m_album.*what = t;
            m_studio.touched();
        });
    };
    keep(m_albumTitle, &Album::title);
    keep(m_albumArtist, &Album::artist);
    keep(m_year, &Album::year);
    keep(m_genre, &Album::genre);
    connect(m_cover, &QPushButton::clicked, this, &AlbumPanel::askCover);
    return box;
}

QWidget* AlbumPanel::makeMastering() {
    auto* box = new QWidget;
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(6, 0, 0, 0);
    auto* g = new QGridLayout;
    const auto label = [this](const char* text) { auto* l = new QLabel; m_labels.push_back({l, text}); return l; };
    m_preset = new QComboBox;
    m_target = new QComboBox;
    m_ceiling = new QComboBox;
    m_keep = new QSlider(Qt::Horizontal);
    m_keep->setRange(0, 100);
    m_keepValue = new QLabel;
    m_keepValue->setMinimumWidth(m_keepValue->fontMetrics().horizontalAdvance(QStringLiteral("100 % ")));
    m_reference = new QPushButton;
    m_noReference = new QToolButton;
    m_noReference->setText(QStringLiteral("✕"));
    g->addWidget(label(QT_TR_NOOP("Start from:")), 0, 0);
    g->addWidget(m_preset, 0, 1);
    g->addWidget(label(QT_TR_NOOP("Compare with:")), 0, 2);
    auto* ref = new QHBoxLayout;
    ref->setSpacing(3);
    ref->addWidget(m_reference, 1);
    ref->addWidget(m_noReference);
    g->addLayout(ref, 0, 3);
    g->addWidget(label(QT_TR_NOOP("Loudness:")), 1, 0);
    g->addWidget(m_target, 1, 1);
    g->addWidget(label(QT_TR_NOOP("True peak:")), 1, 2);
    g->addWidget(m_ceiling, 1, 3);
    g->addWidget(label(QT_TR_NOOP("Quiet songs:")), 2, 0);
    auto* quiet = new QHBoxLayout;
    quiet->addWidget(m_keep, 1);
    quiet->addWidget(m_keepValue);
    g->addLayout(quiet, 2, 1, 1, 3);
    g->setColumnStretch(1, 1);
    g->setColumnStretch(3, 1);
    lay->addLayout(g);
    m_fx = new FxWindow(m_album.desk(), m_hand, nullptr, true);
    m_fx->setMinimumWidth(480);
    lay->addWidget(m_fx, 1);
    connect(m_preset, &QComboBox::activated, this, &AlbumPanel::applyPreset);
    const auto levels = [this] {
        if (m_filling) return;
        m_album.setLevels(m_target->currentData().toDouble(), m_keep->value() / 100.0, m_ceiling->currentData().toDouble());
        m_studio.touched();
    };
    connect(m_target, &QComboBox::activated, this, levels);
    connect(m_ceiling, &QComboBox::activated, this, levels);
    connect(m_keep, &QSlider::valueChanged, this, levels);
    connect(m_reference, &QPushButton::clicked, this, &AlbumPanel::askReference);
    connect(m_noReference, &QToolButton::clicked, this, [this] { m_studio.removeReference(); refresh(); });
    return box;
}

void AlbumPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}
void AlbumPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    m_timer.start();
    m_studio.open();
    refresh();
}
void AlbumPanel::hideEvent(QHideEvent* e) {                // another page
    m_hand->let();
    m_studio.stop();
    m_timer.stop();
    QWidget::hideEvent(e);
}

void AlbumPanel::retranslate() {
    m_menu->setTitle(tr("Al&bum"));
    m_start->setText(tr("|◀ Start"));
    m_hearMaster->setText(tr("Master"));
    m_hearMaster->setToolTip(tr("The album as it will be written."));
    m_hearBefore->setText(tr("Before"));
    m_hearBefore->setToolTip(tr("The mixes without the mastering, brought to the same loudness: what is louder always seems better."));
    m_hearReference->setText(tr("Reference"));
    m_hearReference->setToolTip(tr("Another disc you know well, as loud as the song it is compared with."));
    m_export->setText(tr("Export the album..."));
    m_addMix->setText(tr("+ Mix of the project"));
    m_addMix->setToolTip(tr("The arrangement of the project open now joins the album. Put it again after a change: it takes the place of the earlier one."));
    m_addFiles->setText(tr("+ Files..."));
    m_addFiles->setToolTip(tr("Finished songs: WAV, FLAC, MP3..."));
    const std::pair<QToolButton*, QString> tools[] = {{m_up, tr("Earlier in the album")}, {m_down, tr("Later in the album")}, {m_remove, tr("Take the song out of the album")}, {m_noReference, tr("No reference disc")}};
    for (const auto& [b, t] : tools) { b->setToolTip(t); b->setAccessibleName(t); }
    m_songBox->setTitle(tr("The song"));
    m_albumBox->setTitle(tr("The album"));
    for (const auto& [l, t] : m_labels) l->setText(tr(t));
    m_gap->setToolTip(tr("Before this song. Below 0: it begins over the end of the one before."));
    m_level->setToolTip(tr("Louder or softer than the program would set it."));
    m_fadeIn->setToolTip(tr("Fade in"));
    m_fadeOut->setToolTip(tr("Fade out"));
    m_isrc->setPlaceholderText(QStringLiteral("CC-XXX-YY-NNNNN"));
    m_isrc->setToolTip(tr("The number that identifies this recording. It is given by your distributor or by the agency of your country: SectorRig does not make one up."));
    m_isrcNext->setText(tr("Number the next songs"));
    m_isrcNext->setToolTip(tr("The songs after this one get the codes that follow."));
    m_cover->setToolTip(tr("Cover: a square picture, JPEG or PNG (3000 x 3000 for the platforms)"));
    m_cover->setAccessibleName(tr("Cover"));
    m_table->setHorizontalHeaderLabels({QStringLiteral("#"), tr("Title"), tr("Length"), tr("Silence"), tr("Mix"), tr("Master"), tr("Peak"), tr("Limiter")});
    const QString tips[] = {QString(), QString(), QString(), tr("Before the song (s)"), tr("Loudness of the mix (LUFS)"), tr("Loudness of the master (LUFS)"), tr("The highest the wave goes, between the samples too (dBTP)"), tr("The most the limiter takes off (dB). Over 6: it is heard.")};
    for (int i = 3; i < 8; ++i) m_table->horizontalHeaderItem(i)->setToolTip(tips[i]);
    m_keep->setToolTip(tr("0 %: every song as loud as the others. 100 %: the differences between the mixes stay (12 dB at most)."));
    m_keep->setAccessibleName(tr("How much quieter the quiet songs stay"));
    m_reference->setToolTip(tr("A disc whose sound you like: heard as loud as yours, and its curve drawn with yours."));
    m_filling = true;
    fillPresets();
    m_target->clear();
    m_target->addItem(tr("-16 LUFS, calm (classical, folk)"), -16.0);
    m_target->addItem(tr("-14 LUFS, streaming"), -14.0);
    m_target->addItem(tr("-11 LUFS, strong (rock, pop)"), -11.0);
    m_target->addItem(tr("-9 LUFS, very strong"), -9.0);
    m_ceiling->clear();
    m_ceiling->addItem(tr("-1 dB (platforms)"), -1.0);
    m_ceiling->addItem(tr("-2 dB (very safe)"), -2.0);
    m_ceiling->addItem(tr("-0.3 dB (CD only)"), -.3);
    m_filling = false;
    m_actStart->setText(tr("Back to the &start"));
    m_actBefore->setText(tr("&Previous song"));
    m_actNext->setText(tr("&Next song"));
    m_actMix->setText(tr("Put the &mix of the project in the album"));
    m_actFiles->setText(tr("Add &files..."));
    m_actExport->setText(tr("&Export the album..."));
    m_actNew->setText(tr("Ne&w album"));
    m_actOpen->setText(tr("&Open an album..."));
    m_actSaveAs->setText(tr("Save the album &as..."));
    refresh();
    tick();
}

void AlbumPanel::fillPresets() {
    m_preset->clear();
    for (const Preset& p : presets()) {
        m_preset->addItem(tr(p.name));
        m_preset->setItemData(m_preset->count() - 1, tr(p.info), Qt::ToolTipRole);
    }
    m_preset->setToolTip(tr("A place to start from: the equalizer, the three bands and the width are set again. Then trust your ears."));
    m_preset->setPlaceholderText(tr("Choose..."));
    m_preset->setCurrentIndex(-1);
}

void AlbumPanel::applyPreset(int index) {
    if (index < 0 || index >= static_cast<int>(presets().size())) return;
    auto& desk = m_album.desk();
    const int track = m_album.track();
    const Preset& preset = presets()[static_cast<size_t>(index)];
    for (const char* block : {"studio.eq", "studio.bands", "studio.width"}) {
        const Fx* at = nullptr;
        for (const Fx& f : desk.tracks().front().fx) if (std::strcmp(f.block->spec().id, block) == 0) { at = &f; break; }
        if (!at) {
            const bool needed = std::any_of(preset.sets.begin(), preset.sets.end(), [&](const Set& s) { return std::strcmp(s.block, block) == 0; });
            if (!needed) continue;
            const int id = desk.addFx(track, block);
            for (const Fx& f : desk.tracks().front().fx) if (f.id == id) at = &f;
            if (!at) continue;
        }
        at->block->bypass.store(false);
        const auto& params = at->block->spec().params;
        for (int i = 0; i < static_cast<int>(params.size()); ++i) {
            float v = params[static_cast<size_t>(i)].def;
            for (const Set& s : preset.sets) if (std::strcmp(s.block, block) == 0 && std::strcmp(s.knob, params[static_cast<size_t>(i)].key) == 0) v = s.value;
            desk.setKnob(track, at->id, i, v);
        }
    }
    m_studio.touched(true);
    m_fx->refresh();
}

// ---------------------------------------------------------------- as it is

void AlbumPanel::choose(int id) {
    if (id == m_chosen) return;
    if (focusWidget()) focusWidget()->clearFocus();       // what is being typed belongs to the song before
    m_chosen = id;
    refresh();
}
void AlbumPanel::changeSong(const std::function<void(Song&)>& what) {
    const Song* s = m_album.song(m_chosen);
    if (m_filling || !s) return;
    Song n = *s;
    what(n);
    if (n.title == s->title && n.artist == s->artist && n.isrc == s->isrc && n.gap == s->gap && n.offset == s->offset && n.fadeIn == s->fadeIn && n.fadeOut == s->fadeOut) return;
    m_album.change(n);
    m_studio.touched();
}

void AlbumPanel::refresh() {
    if (!m_album.song(m_chosen)) m_chosen = m_album.songs().empty() ? 0 : m_album.songs().front().id;
    m_filling = true;
    const int n = static_cast<int>(m_album.songs().size());
    m_table->setRowCount(n);
    for (int i = 0; i < n; ++i) {
        const Song& s = m_album.songs()[static_cast<size_t>(i)];
        const QString wait = QStringLiteral("...");
        const QString cells[] = {QString::number(i + 1), QString::fromStdString(s.title), minutes(static_cast<double>(s.wave->frames) / kRate), i ? one(s.gap) : QStringLiteral("-"), one(s.lufs),
                                 s.measured ? one(s.masterLufs) : wait, s.measured ? one(s.peak) : wait, s.measured ? one(std::max(0.0, s.limited)) : wait};
        for (int c = 0; c < 8; ++c) {
            QTableWidgetItem* it = m_table->item(i, c);
            if (!it) { it = new QTableWidgetItem; m_table->setItem(i, c, it); if (c != 1) it->setTextAlignment(Qt::AlignCenter); }
            if (it->text() != cells[c]) it->setText(cells[c]);
        }
        const bool pressed = s.measured && s.limited > 6, low = s.measured && s.masterLufs < m_album.wanted(i) - .5;
        m_table->item(i, 7)->setForeground(pressed ? QBrush(QColor(0xff, 0x6b, 0x4d)) : QBrush());
        m_table->item(i, 5)->setForeground(low ? QBrush(QColor(0xff, 0x6b, 0x4d)) : QBrush());
        m_table->item(i, 5)->setToolTip(low ? tr("It cannot be made that loud without damage: turn its mix up, or ask for less.") : QString());
        if (s.id == m_chosen && m_table->currentRow() != i) m_table->selectRow(i);
    }
    m_filling = false;
    showSong();
    showLevels();
    showCurves();
    m_view->setSelected(m_chosen);
    m_view->update();
    int at = 0;
    while (at < n && m_album.songs()[static_cast<size_t>(at)].id != m_chosen) ++at;
    m_up->setEnabled(at > 0 && at < n);
    m_down->setEnabled(at + 1 < n);
    m_remove->setEnabled(n > 0);
    m_export->setEnabled(n > 0);
    m_actExport->setEnabled(n > 0 && isVisible());
    const int left = m_studio.toMeasure();
    m_state->setText(m_studio.opening() ? tr("Opening the album...") : left ? tr("Measuring: %1 of %2").arg(n - left).arg(n) : n ? tr("%1 songs, %2").arg(n).arg(minutes(static_cast<double>(m_album.length()) / kRate)) : QString());
    using Hear = AlbumStudio::Hear;
    m_hearMaster->setChecked(m_studio.hear() == Hear::Master);
    m_hearBefore->setChecked(m_studio.hear() == Hear::Before);
    m_hearReference->setChecked(m_studio.hear() == Hear::Reference);
}

void AlbumPanel::showSong() {
    const Song* s = m_album.song(m_chosen);
    m_songBox->setEnabled(s != nullptr);
    m_filling = true;
    const auto text = [](QLineEdit* e, const std::string& t) { const QString q = QString::fromStdString(t); if (!e->hasFocus() && e->text() != q) e->setText(q); };
    text(m_title, s ? s->title : std::string());
    text(m_artist, s ? s->artist : std::string());
    text(m_isrc, s && !s->isrc.empty() ? s->isrc.substr(0, 2) + "-" + s->isrc.substr(2, 3) + "-" + s->isrc.substr(5, 2) + "-" + s->isrc.substr(7) : std::string());
    m_artist->setPlaceholderText(QString::fromStdString(m_album.artist));
    m_gap->setValue(s ? s->gap : 2);
    m_gap->setEnabled(s && s->id != m_album.songs().front().id);
    m_level->setValue(s ? s->offset : 0);
    m_fadeIn->setValue(s ? static_cast<double>(s->fadeIn) / kRate : 0);
    m_fadeOut->setValue(s ? static_cast<double>(s->fadeOut) / kRate : 0);
    m_isrcNext->setEnabled(s && !s->isrc.empty());
    text(m_albumTitle, m_album.title);
    text(m_albumArtist, m_album.artist);
    text(m_year, m_album.year);
    text(m_genre, m_album.genre);
    const QString cover = QString::fromStdString(m_album.cover);
    if (m_cover->property("shown").toString() != cover || m_cover->text().isEmpty() == cover.isEmpty()) {
        const QPixmap p(cover);
        m_cover->setIcon(p.isNull() ? QIcon() : QIcon(p.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        m_cover->setProperty("shown", cover);
    }
    m_cover->setText(m_cover->icon().isNull() ? tr("Cover") : QString());
    m_filling = false;
}

void AlbumPanel::showLevels() {
    m_filling = true;
    const auto pick = [](QComboBox* c, double v, const QString& unit) {
        for (int i = 0; i < c->count(); ++i) if (std::fabs(c->itemData(i).toDouble() - v) < .01) return c->setCurrentIndex(i);
        c->addItem(QStringLiteral("%1 %2").arg(v).arg(unit), v);
        c->setCurrentIndex(c->count() - 1);
    };
    pick(m_target, m_album.target(), QStringLiteral("LUFS"));
    pick(m_ceiling, m_album.ceiling(), QStringLiteral("dB"));
    if (!m_keep->isSliderDown()) m_keep->setValue(static_cast<int>(std::lround(m_album.keep() * 100)));
    m_keepValue->setText(QStringLiteral("%1 %").arg(m_keep->value()));
    const QString name = m_studio.hasReference() ? QFileInfo(QString::fromStdString(m_studio.reference().wave->path)).completeBaseName() : tr("Choose a disc...");
    m_reference->setText(m_reference->fontMetrics().elidedText(name, Qt::ElideRight, 150));
    m_noReference->setEnabled(m_studio.hasReference());
    m_filling = false;
}

void AlbumPanel::showCurves() {
    const Song* s = m_album.song(m_chosen);
    m_fx->setAverages(s ? s->spectrum : std::vector<float>(), m_studio.hasReference() ? m_studio.reference().spectrum : std::vector<float>());
}

void AlbumPanel::tick() {
    m_studio.tick();
    const bool on = m_studio.playing();
    const QString play = on ? tr("■ Stop") : tr("▶ Play");
    if (m_play->text() != play) { m_play->setText(play); m_actPlay->setText(on ? tr("Sto&p") : tr("&Play")); }
    const int64_t at = m_studio.position();
    m_time->setText(QStringLiteral("%1 / %2").arg(minutes(static_cast<double>(std::min(at, m_album.length())) / kRate), minutes(static_cast<double>(m_album.length()) / kRate)));
    m_view->setPosition(at);
    auto& m = m_album.desk().master();
    m_meter->setPeaks(m.peakL.exchange(0), m.peakR.exchange(0));
    const bool here = on && m_studio.hear() != AlbumStudio::Hear::Reference;
    const float loud = m.loudness.load(), cut = here ? m.reduction.load() : 0;
    m_now->setText(tr("%1 LUFS\nLimiter %2 dB").arg(here && loud > -69 ? one(loud) : QStringLiteral("--")).arg(cut < -.05f ? cut : 0.0f, 0, 'f', 1));
    if (here && !m_view->underMouse()) {                   // the song being heard is the one shown, unless something is being typed
        const int i = m_album.at(at);
        if (i >= 0 && at >= m_album.start(i) && at < m_album.start(i) + kRate / 10 && !m_title->hasFocus() && !m_artist->hasFocus() && !m_isrc->hasFocus()) choose(m_album.songs()[static_cast<size_t>(i)].id);
    }
    m_hand->tick();
    m_fx->tick();
}

void AlbumPanel::go(int delta) {
    if (m_album.songs().empty()) return;
    const int64_t at = m_studio.position();
    int i = m_album.at(at);
    // Back: to the beginning of this one first, as every player does.
    if (delta > 0) i = std::min(i + 1, static_cast<int>(m_album.songs().size()) - 1);
    else if (at < m_album.start(i) + 2 * kRate) i = std::max(0, i - 1);
    m_studio.seek(m_album.start(i));
    choose(m_album.songs()[static_cast<size_t>(i)].id);
}

// ---------------------------------------------------------------- songs

void AlbumPanel::addFiles(const QStringList& files) {
    m_studio.open();
    m_studio.finishOpening();
    std::vector<Song> songs;
    QStringList bad;
    const QString into = QDir(AlbumStudio::folder()).filePath(QStringLiteral("Mixes"));
    if (!Dialogs::work(this, tr("Add songs"), tr("Reading..."), [&](std::atomic<double>& progress, std::atomic<bool>& cancel) {
            for (int i = 0; i < files.size() && !cancel.load(); ++i) {
                Song s;
                std::string error;
                if (AlbumStudio::prepare(files[i], into, s, error)) {
                    s.title = QFileInfo(files[i]).completeBaseName().toStdString();
                    songs.push_back(std::move(s));
                } else bad << QStringLiteral("%1: %2").arg(QFileInfo(files[i]).fileName(), QString::fromStdString(error));
                progress.store(static_cast<double>(i + 1) / static_cast<double>(files.size()));
            }
        })) return;
    for (const Song& s : songs) m_chosen = m_studio.add(s);
    refresh();
    if (!bad.isEmpty()) Dialogs::warning(this, tr("Add songs"), tr("These files could not be used:\n%1").arg(bad.join(QLatin1Char('\n'))));
}

void AlbumPanel::addMix(const QString& project) {
    auto& arrange = m_engine->arrange();
    const QString title = tr("Mix of the project");
    if (arrange.length() == 0) return Dialogs::information(this, title, tr("There is nothing in the arrangement yet."));
    m_studio.open();
    m_studio.finishOpening();
    arrange.stop();
    const Song* before = nullptr;
    for (const Song& s : m_album.songs()) if (!project.isEmpty() && s.project == project.toStdString()) before = &s;
    const QString name = before ? QString::fromStdString(before->title) : project.isEmpty() ? tr("Song %1").arg(m_album.songs().size() + 1) : QFileInfo(project).completeBaseName();
    const QString into = QDir(AlbumStudio::folder()).filePath(QStringLiteral("Mixes"));
    QDir().mkpath(into);
    // A new file each time: the earlier mix may be playing, and stays.
    const QString path = QDir(into).filePath(QStringLiteral("%1 %2.wav").arg(safeName(name), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
    Song s;
    std::string error;
    bool ok = false;
    if (!Dialogs::work(this, title, tr("Mixing..."), [&](std::atomic<double>& progress, std::atomic<bool>& cancel) {
            auto mix = arrange.premaster(&progress, &cancel);
            if (cancel.load()) return;
            float top = 0;
            for (const float v : mix) top = std::max(top, std::fabs(v));
            if (top > .98f) for (float& v : mix) v *= .98f / top;         // its loudness is set by the album
            if (top <= 0) { error = "silence"; return; }
            ok = saveStereo(path.toStdString(), mix, error) && AlbumStudio::prepare(path, into, s, error);
        })) return;
    if (!ok) return Dialogs::warning(this, title, tr("The file could not be written: %1").arg(QString::fromStdString(error)));
    if (before) {
        Song n = *before;
        n.wave = s.wave;
        n.lufs = s.lufs;
        n.spectrum = s.spectrum;
        m_chosen = n.id;
        m_album.change(n);
        m_studio.touched();
        return;
    }
    s.title = name.toStdString();
    s.project = project.toStdString();
    m_chosen = m_studio.add(s);
    refresh();
}

void AlbumPanel::removeSong() {
    const Song* s = m_album.song(m_chosen);
    if (!s || !Dialogs::confirm(this, tr("Take the song out of the album"), tr("Take \"%1\" out of the album? Its file stays on the disk.").arg(QString::fromStdString(s->title)), tr("Take out"))) return;
    m_album.remove(m_chosen);
    m_studio.touched();
}

void AlbumPanel::askFiles() {
    QSettings s;
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add songs"), s.value(QStringLiteral("album/folder"), Engine::recordingsFolder()).toString(), tr("Sound files (*.wav *.flac *.ogg *.opus *.mp3 *.aif *.aiff)"));
    if (files.isEmpty()) return;
    s.setValue(QStringLiteral("album/folder"), QFileInfo(files.first()).absolutePath());
    addFiles(files);
}
void AlbumPanel::dragEnterEvent(QDragEnterEvent* e) {
    for (const QUrl& u : e->mimeData()->urls()) if (ArrangePanel::canImport(u.toLocalFile())) return e->acceptProposedAction();
}
void AlbumPanel::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls()) if (ArrangePanel::canImport(u.toLocalFile())) files << u.toLocalFile();
    if (files.isEmpty()) return;
    e->acceptProposedAction();
    files.sort();
    QMetaObject::invokeMethod(this, [this, files] { addFiles(files); }, Qt::QueuedConnection);
}

void AlbumPanel::askReference() {
    QSettings k;
    const QString path = QFileDialog::getOpenFileName(this, tr("Reference disc"), k.value(QStringLiteral("album/referenceFolder"), QDir::homePath()).toString(), tr("Sound files (*.wav *.flac *.ogg *.opus *.mp3 *.aif *.aiff)"));
    if (path.isEmpty()) return;
    k.setValue(QStringLiteral("album/referenceFolder"), QFileInfo(path).absolutePath());
    Song s;
    std::string error;
    bool ok = false;
    if (!Dialogs::work(this, tr("Reference disc"), tr("Reading..."), [&](std::atomic<double>&, std::atomic<bool>&) { ok = AlbumStudio::prepare(path, QDir(AlbumStudio::folder()).filePath(QStringLiteral("Reference")), s, error); })) return;
    if (!ok) return Dialogs::warning(this, tr("Reference disc"), tr("%1 cannot be used: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(error)));
    m_studio.setReference(s);
    refresh();
}

void AlbumPanel::askCover() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Cover of the album"), QFileInfo(QString::fromStdString(m_album.cover)).absolutePath(), tr("Pictures (*.jpg *.jpeg *.png)"));
    if (path.isEmpty()) return;
    const QImage i(path);
    if (i.isNull()) return Dialogs::warning(this, tr("Cover"), tr("This picture cannot be read."));
    m_album.cover = path.toStdString();
    m_studio.touched();
    if (i.width() != i.height() || i.width() < 1400) Dialogs::information(this, tr("Cover"), tr("This picture is %1 x %2. The platforms ask for a square one, 3000 x 3000 at best, 1400 x 1400 at least.").arg(i.width()).arg(i.height()));
}

void AlbumPanel::continueIsrc() {
    int from = -1;
    for (int i = 0; i < static_cast<int>(m_album.songs().size()); ++i) {
        Song s = m_album.songs()[static_cast<size_t>(i)];
        if (s.id == m_chosen) { from = i; continue; }
        if (from < 0) continue;
        const std::string code = nextIsrc(m_album.songs()[static_cast<size_t>(from)].isrc, i - from);
        if (code.empty()) break;
        s.isrc = code;
        m_album.change(s);
    }
    m_studio.touched();
}

void AlbumPanel::askOpen() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Open an album"), AlbumStudio::folder(), tr("SectorRig album (*.srigalbum)"));
    if (path.isEmpty()) return;
    m_studio.openFile(path);
    refresh();
}
void AlbumPanel::askSaveAs() {
    QDir().mkpath(AlbumStudio::folder());
    QString path = QFileDialog::getSaveFileName(this, tr("Save the album"), QDir(AlbumStudio::folder()).filePath(safeName(m_album.title.empty() ? tr("Album") : QString::fromStdString(m_album.title)) + QStringLiteral(".srigalbum")), tr("SectorRig album (*.srigalbum)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".srigalbum"), Qt::CaseInsensitive)) path += QStringLiteral(".srigalbum");
    QString error;
    if (!m_studio.saveAs(path, error)) Dialogs::warning(this, tr("Save the album"), tr("The file could not be written: %1").arg(error));
}

// ---------------------------------------------------------------- the files to give out

void AlbumPanel::exportAlbum() {
    const int n = static_cast<int>(m_album.songs().size());
    if (n == 0) return;
    if (focusWidget()) focusWidget()->clearFocus();
    QSettings s;
    const QString title = tr("Export the album");
    QDialog d(this);
    d.setWindowTitle(title);
    auto* lay = new QVBoxLayout(&d);
    const auto check = [&](const QString& text, const QString& help, const char* key, bool first) {
        auto* c = new QCheckBox(text);
        QFont bold = c->font();
        bold.setBold(true);
        c->setFont(bold);
        c->setChecked(s.value(QLatin1String(key), first).toBool());
        lay->addWidget(c);
        auto* l = new QLabel(help);
        l->setWordWrap(true);
        l->setIndent(24);
        lay->addWidget(l);
        return c;
    };
    auto* web = check(tr("For the platforms"), tr("A file for each song, for your distributor."), "album/web", true);
    auto* format = new QComboBox;
    format->addItem(tr("WAV, 24 bits, 48 kHz"), 0);
    format->addItem(tr("WAV, 24 bits, 44.1 kHz"), 1);
    format->addItem(tr("WAV, 16 bits, 44.1 kHz (accepted everywhere)"), 2);
    format->addItem(tr("FLAC, 24 bits, 48 kHz (with titles and cover)"), 3);
    format->setCurrentIndex(std::clamp(s.value(QStringLiteral("album/webFormat"), 1).toInt(), 0, 3));
    auto* tails = new QCheckBox(tr("The silence before the next song at the end of each file"));
    tails->setToolTip(tr("Played one after the other, the files then make the album as you hear it here."));
    tails->setChecked(s.value(QStringLiteral("album/tails"), true).toBool());
    auto* inner = new QVBoxLayout;
    inner->setContentsMargins(24, 0, 0, 8);
    inner->addWidget(format);
    inner->addWidget(tails);
    lay->addLayout(inner);
    auto* cd = check(tr("For a CD"), tr("One file at 44.1 kHz, 16 bits, and its sheet (CUE) with the titles, the silences and the ISRC codes: a burning program makes the disc of it (ImgBurn, K3b, XLD...)."), "album/cd", true);
    auto* mp3 = check(tr("To listen and to send"), tr("MP3 at 320 kbit/s, with titles and cover."), "album/mp3", false);
    connect(web, &QCheckBox::toggled, format, &QWidget::setEnabled);
    connect(web, &QCheckBox::toggled, tails, &QWidget::setEnabled);
    format->setEnabled(web->isChecked());
    tails->setEnabled(web->isChecked());
    // What would be missed too late.
    QStringList notes;
    if (m_album.title.empty() || m_album.artist.empty()) notes << tr("The album has no title or no artist.");
    int nameless = 0, codeless = 0, pressed = 0;
    for (const Song& q : m_album.songs()) { nameless += q.title.empty(); codeless += q.isrc.empty(); pressed += q.measured && q.limited > 6; }
    if (nameless) notes << tr("Songs without a title: %1").arg(nameless);
    if (codeless) notes << tr("Songs without an ISRC code: %1 (your distributor can give them)").arg(codeless);
    if (pressed) notes << tr("Songs the limiter presses hard: %1").arg(pressed);
    if (m_album.cover.empty()) notes << tr("There is no cover.");
    const double seconds = static_cast<double>(m_album.length()) / kRate;
    if (seconds > 80 * 60) notes << tr("%1 minutes: too long for a CD (80 minutes).").arg(static_cast<int>(seconds / 60));
    else if (seconds > 74 * 60) notes << tr("Over 74 minutes: a CD of 80 minutes is needed.");
    if (n > 99) notes << tr("A CD holds 99 songs at most.");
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
    const auto any = [=] { yes->setEnabled(web->isChecked() || cd->isChecked() || mp3->isChecked()); };
    for (QCheckBox* c : {web, cd, mp3}) connect(c, &QCheckBox::toggled, &d, any);
    any();
    lay->addWidget(box);
    d.setMinimumWidth(520);
    if (d.exec() != QDialog::Accepted) return;
    s.setValue(QStringLiteral("album/web"), web->isChecked());
    s.setValue(QStringLiteral("album/cd"), cd->isChecked());
    s.setValue(QStringLiteral("album/mp3"), mp3->isChecked());
    s.setValue(QStringLiteral("album/webFormat"), format->currentIndex());
    s.setValue(QStringLiteral("album/tails"), tails->isChecked());
    QDir().mkpath(AlbumStudio::folder());
    const QString folder = QFileDialog::getExistingDirectory(this, title, s.value(QStringLiteral("album/exportFolder"), AlbumStudio::folder()).toString());
    if (folder.isEmpty()) return;
    s.setValue(QStringLiteral("album/exportFolder"), folder);
    m_studio.stop();

    const QString name = safeName(m_album.title.empty() ? tr("Album") : QString::fromStdString(m_album.title));
    QString made = QDir(folder).filePath(name);
    for (int k = 2; QFileInfo::exists(made); ++k) made = QDir(folder).filePath(QStringLiteral("%1 (%2)").arg(name).arg(k));     // nothing is written over
    const QDir into(made);
    // The cover for the files: as it is when it is small enough, else 1400 across.
    std::vector<uint8_t> cover;
    std::string coverType;
    if (const QString path = QString::fromStdString(m_album.cover); !path.isEmpty()) {
        QFile f(path);
        QByteArray b;
        if (f.open(QIODevice::ReadOnly)) b = f.readAll();
        coverType = b.startsWith("\x89PNG") ? "image/png" : "image/jpeg";
        if (b.size() > 2'000'000) {
            const QImage i = QImage::fromData(b);
            QBuffer out;
            out.open(QIODevice::WriteOnly);
            if (!i.isNull() && i.scaled(1400, 1400, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(&out, "JPEG", 92)) { b = out.data(); coverType = "image/jpeg"; }
        }
        cover.assign(b.begin(), b.end());
    }
    std::vector<Tags> tags;
    std::vector<QString> files;
    for (int i = 0; i < n; ++i) {
        const Song& q = m_album.songs()[static_cast<size_t>(i)];
        Tags t;
        t.title = q.title;
        t.artist = q.artist.empty() ? m_album.artist : q.artist;
        t.album = m_album.title;
        t.albumArtist = m_album.artist;
        t.year = m_album.year;
        t.genre = m_album.genre;
        t.isrc = q.isrc;
        t.track = i + 1;
        t.tracks = n;
        t.cover = cover;
        t.coverType = coverType;
        tags.push_back(t);
        files.push_back(QStringLiteral("%1 %2").arg(i + 1, 2, 10, QLatin1Char('0')).arg(q.title.empty() ? tr("Song %1").arg(i + 1) : safeName(QString::fromStdString(q.title))).trimmed());
    }
    std::vector<Output> outputs;
    const auto set = [&](const QString& sub, FileKind kind, int rate, bool withTails) {
        Output o;
        o.kind = kind;
        o.rate = rate;
        o.tails = withTails;
        o.tags = tags;
        QDir().mkpath(into.filePath(sub));
        for (const QString& f : files) o.files.push_back(into.filePath(sub + QLatin1Char('/') + f + QLatin1Char('.') + QLatin1String(ending(kind))).toStdString());
        outputs.push_back(std::move(o));
    };
    if (web->isChecked()) {
        const int k = format->currentIndex();
        set(tr("Platforms"), k == 3 ? FileKind::Flac24 : k == 2 ? FileKind::Wav16 : FileKind::Wav24, k == 1 || k == 2 ? 44100 : 48000, tails->isChecked());
    }
    if (mp3->isChecked()) set(QStringLiteral("MP3"), FileKind::Mp3, 44100, true);
    if (cd->isChecked()) {
        QDir().mkpath(into.filePath(QStringLiteral("CD")));
        Output o;
        o.kind = FileKind::Wav16;
        o.rate = 44100;
        o.files = {into.filePath(QStringLiteral("CD/album.wav")).toStdString()};      // plain letters: every burning program finds it
        outputs.push_back(std::move(o));
    }
    std::vector<Checked> checked;
    std::string error;
    bool ok = false;
    Mastered master(m_album);
    std::vector<bool> known;
    for (const Song& q : m_album.songs()) known.push_back(q.measured);
    const bool went = Dialogs::work(this, title, tr("Mastering..."), [&](std::atomic<double>& progress, std::atomic<bool>& cancel) {
        for (int i = 0; i < n; ++i) if (!known[static_cast<size_t>(i)]) {
            const auto m = master.measure(i, &cancel);
            if (!m.ok) return;
            master.setMeasure(i, m);
        }
        ok = deliver(master, outputs, checked, &progress, &cancel, error);
    });
    if (!went || !ok) QDir(made).removeRecursively();        // a folder this made, nothing else in it
    if (!went) return;
    if (!ok) return Dialogs::warning(this, title, tr("The file could not be written: %1").arg(QString::fromStdString(error)));
    const auto write = [&](const QString& path, const QByteArray& b) { QFile f(into.filePath(path)); return f.open(QIODevice::WriteOnly) && f.write(b) == b.size(); };
    if (cd->isChecked()) {
        std::vector<CueTrack> tracks;
        for (int i = 0; i < n; ++i) {
            const Tags& t = tags[static_cast<size_t>(i)];
            const int64_t start = m_album.start(i) / Album::kSector * 588;
            const int64_t before = i ? std::min(start, (m_album.end(i - 1) + Album::kSector - 1) / Album::kSector * 588) : 0;
            tracks.push_back({t.title, t.artist, t.isrc, before, start});
        }
        ok = write(QStringLiteral("CD/album.cue"), QByteArray::fromStdString(cueSheet("album.wav", m_album.title, m_album.artist, tracks)));
    }
    if (!cover.empty()) write(QStringLiteral("cover.") + QLatin1String(coverType == "image/png" ? "png" : "jpg"), QByteArray(reinterpret_cast<const char*>(cover.data()), static_cast<qsizetype>(cover.size())));
    QString report = QStringLiteral("%1 - %2\n%3   %4\n\n").arg(QString::fromStdString(m_album.artist), QString::fromStdString(m_album.title), minutes(seconds), QStringLiteral("SectorRig %1").arg(QStringLiteral(SECTORRIG_VERSION_LABEL)));
    report += tr("Measured on the master as it was written (ITU-R BS.1770-4):") + QLatin1Char('\n');
    double loudest = -120, top = -120;
    for (int i = 0; i < n; ++i) {
        const Checked& c = checked[static_cast<size_t>(i)];
        loudest = std::max(loudest, c.lufs);
        top = std::max(top, c.peak);
        report += QStringLiteral("%1   %2   %3 LUFS   %4 dBTP   %5\n").arg(files[static_cast<size_t>(i)], minutes(c.seconds), one(c.lufs), one(c.peak), QString::fromStdString(tags[static_cast<size_t>(i)].isrc));
    }
    ok = write(tr("Report") + QStringLiteral(".txt"), report.toUtf8()) && ok;
    if (!ok) return Dialogs::warning(this, title, tr("The file could not be written: %1").arg(QDir::toNativeSeparators(made)));
    if (Dialogs::confirm(this, title, tr("The album is in %1\nLoudest song: %2 LUFS. Highest true peak: %3 dB.").arg(QDir::toNativeSeparators(made), one(loudest), one(top)), tr("Show in folder")))
        QDesktopServices::openUrl(QUrl::fromLocalFile(made));
}
