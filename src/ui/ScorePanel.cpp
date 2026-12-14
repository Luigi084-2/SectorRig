// SPDX-License-Identifier: GPL-3.0-or-later
#include "ScorePanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>

#include "Dialogs.h"
#include "FreeLibraryDialog.h"
#include "FallingView.h"
#include "StaffView.h"

using rt::score::Score;
using rt::score::ScoreFiles;

namespace {
// The level filter: everything, a level, or the user's own pieces.
enum Filter { All, Beginner, Intermediate, Advanced, Mine };
} // namespace

ScorePanel::ScorePanel(rt::audio::Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine) {
    setAcceptDrops(true);
    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Horizontal);
    outer->addWidget(split);

    // The list.
    auto* listBox = new QWidget;
    auto* ll = new QVBoxLayout(listBox);
    ll->setContentsMargins(0, 0, 0, 0);
    auto* filterRow = new QHBoxLayout;
    m_levelLabel = new QLabel;
    m_level = new QComboBox;
    m_levelLabel->setBuddy(m_level);
    filterRow->addWidget(m_levelLabel);
    filterRow->addWidget(m_level, 1);
    ll->addLayout(filterRow);
    auto* genreRow = new QHBoxLayout;
    m_genreLabel = new QLabel;
    m_genre = new QComboBox;
    m_genreLabel->setBuddy(m_genre);
    genreRow->addWidget(m_genreLabel);
    genreRow->addWidget(m_genre, 1);
    ll->addLayout(genreRow);
    m_search = new QLineEdit;
    m_search->setClearButtonEnabled(true);
    ll->addWidget(m_search);
    m_list = new QListWidget;
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // long names shortened, not scrolled
    m_list->setTextElideMode(Qt::ElideRight);
    m_list->setUniformItemSizes(true);   // thousands of pieces listed quickly
    ll->addWidget(m_list, 1);
    m_libraries = new QPushButton;
    ll->addWidget(m_libraries);
    auto* importRow = new QHBoxLayout;
    m_import = new QPushButton;
    m_remove = new QPushButton;
    importRow->addWidget(m_import, 1);
    importRow->addWidget(m_remove);
    ll->addLayout(importRow);
    m_importFolder = new QPushButton;
    ll->addWidget(m_importFolder);
    split->addWidget(listBox);

    // The piece.
    auto* pieceBox = new QWidget;
    auto* pl = new QVBoxLayout(pieceBox);
    pl->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    if (tf.pointSizeF() > 0) tf.setPointSizeF(tf.pointSizeF() * 1.2);
    m_title->setFont(tf);
    pl->addWidget(m_title);
    auto* controls = new QHBoxLayout;
    m_play = new QPushButton;
    m_rewind = new QPushButton;
    m_hear = new QCheckBox;
    m_countIn = new QCheckBox;
    m_tempoLabel = new QLabel;
    m_tempo = new QSpinBox;
    m_tempo->setRange(25, 200);
    m_tempo->setSingleStep(5);
    m_tempo->setSuffix(QStringLiteral(" %"));
    m_tempoLabel->setBuddy(m_tempo);
    m_view = new QComboBox;
    m_where = new QLabel;
    QFont bold = m_play->font();
    bold.setBold(true);
    m_play->setFont(bold);
    controls->addWidget(m_play);
    controls->addWidget(m_rewind);
    controls->addWidget(m_hear);
    controls->addWidget(m_countIn);
    controls->addSpacing(8);
    controls->addWidget(m_tempoLabel);
    controls->addWidget(m_tempo);
    controls->addSpacing(8);
    controls->addWidget(m_view);
    controls->addStretch(1);
    controls->addWidget(m_where);
    pl->addLayout(controls);
    m_stack = new QStackedWidget;
    m_staff = new StaffView;
    m_falling = new FallingView;
    m_stack->addWidget(m_staff);
    m_stack->addWidget(m_falling);
    pl->addWidget(m_stack, 1);
    split->addWidget(pieceBox);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 4);
    split->setSizes({220, 800});

    // The last choices.
    QSettings s;
    s.beginGroup(QStringLiteral("scores"));
    m_hear->setChecked(s.value(QStringLiteral("hear"), true).toBool());
    m_countIn->setChecked(s.value(QStringLiteral("countIn"), true).toBool());
    m_tempo->setValue(s.value(QStringLiteral("tempo"), 100).toInt());
    const int view = s.value(QStringLiteral("view"), 0).toInt();
    const int filter = s.value(QStringLiteral("filter"), All).toInt();
    const QString last = s.value(QStringLiteral("piece")).toString();
    const QString lastGenre = s.value(QStringLiteral("genre")).toString();
    s.endGroup();

    retranslate();
    m_view->setCurrentIndex(std::clamp(view, 0, 1));
    m_stack->setCurrentIndex(m_view->currentIndex());
    m_level->setCurrentIndex(std::clamp(filter, 0, static_cast<int>(Mine)));
    m_genre->addItem(QString(), lastGenre);   // chosen again once the list is read
    m_genre->setCurrentIndex(0);

    connect(m_level, &QComboBox::currentIndexChanged, this, [this] {
        if (m_updating) return;
        reloadList(m_path);
        saveSettings();
    });
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (m_updating || !item) return;
        choose(item->data(Qt::UserRole).toString());
    });
    connect(m_genre, &QComboBox::currentIndexChanged, this, [this] {
        if (m_updating) return;
        reloadList(m_path);
        saveSettings();
    });
    m_searchDelay = new QTimer(this);   // the list filtered once the typing pauses
    m_searchDelay->setSingleShot(true);
    m_searchDelay->setInterval(250);
    connect(m_searchDelay, &QTimer::timeout, this, [this] { reloadList(m_path); });
    connect(m_search, &QLineEdit::textChanged, m_searchDelay, qOverload<>(&QTimer::start));
    connect(m_list, &QListWidget::customContextMenuRequested, this, &ScorePanel::listMenu);
    connect(m_libraries, &QPushButton::clicked, this, &ScorePanel::openFreeLibraries);
    connect(m_import, &QPushButton::clicked, this, &ScorePanel::askImport);
    connect(m_importFolder, &QPushButton::clicked, this, &ScorePanel::askImportFolder);
    connect(m_remove, &QPushButton::clicked, this, &ScorePanel::removeCurrent);
    connect(m_play, &QPushButton::clicked, this, &ScorePanel::playOrStop);
    connect(m_rewind, &QPushButton::clicked, this, [this] { seek(0); });
    connect(m_countIn, &QCheckBox::toggled, this, &ScorePanel::saveSettings);
    connect(m_hear, &QCheckBox::toggled, this, [this](bool on) {
        m_engine->setScoreAudible(on);
        saveSettings();
    });
    connect(m_tempo, &QSpinBox::valueChanged, this, [this] {
        if (m_engine->scorePlaying()) seek(m_engine->scoreBeat());   // goes on at the new tempo
        saveSettings();
    });
    connect(m_view, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (m_updating) return;
        m_stack->setCurrentIndex(i);
        saveSettings();
    });
    connect(m_staff, &StaffView::seekRequested, this, &ScorePanel::seek);
    connect(m_falling, &FallingView::seekRequested, this, &ScorePanel::seek);
    connect(m_engine, &rt::audio::Engine::scoreFinished, this, [this] {
        m_beat = 0;
        m_staff->setBeat(0, true);
        tick();
    });
    m_timer = new QTimer(this);
    m_timer->setInterval(30);
    connect(m_timer, &QTimer::timeout, this, &ScorePanel::tick);
    m_timer->start();

    reloadList(last);
}

bool ScorePanel::canImport(const QString& path) {
    const QFileInfo fi(path);
    return fi.isDir() || ScoreFiles::extensions().contains(fi.suffix().toLower());
}

void ScorePanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void ScorePanel::retranslate() {
    m_updating = true;
    m_levelLabel->setText(tr("&Show:"));
    const int filter = m_level->currentIndex();
    m_level->clear();
    m_level->addItems({tr("Every piece"), tr("Beginner"), tr("Intermediate"), tr("Advanced"), tr("My pieces")});
    m_level->setCurrentIndex(std::max(0, filter));
    m_genreLabel->setText(tr("&Genre:"));
    m_search->setPlaceholderText(tr("Search a title or a composer"));
    m_libraries->setText(tr("Free libraries..."));
    m_libraries->setToolTip(tr("Receive a whole free library of pieces into your pieces (public domain and Creative Commons)"));
    m_import->setText(tr("&Import a piece..."));
    m_import->setToolTip(tr("A MIDI (.mid) or MusicXML (.musicxml, .mxl) file. You can also drop it on the window. "
                            "It stays in Ritournelle, updates included."));
    m_importFolder->setText(tr("Import a &folder..."));
    m_importFolder->setToolTip(tr("Every piece of a folder and its sub-folders (MIDI, karaoke, MusicXML), filed by genre when the "
                                  "folders are named like one (Rock, Pop, Film...). You can also drop the folder on the window."));
    m_remove->setText(tr("Remove"));
    m_remove->setToolTip(tr("Removes the selected piece from your pieces (only the ones you imported)"));
    m_rewind->setText(tr("From the start"));
    m_hear->setText(tr("&Hear it"));
    m_hear->setToolTip(tr("Played with the sound of the keys; unticked, the piece scrolls silently and the keys to play light up."));
    m_countIn->setText(tr("&Count-in"));
    m_countIn->setToolTip(tr("A bar of metronome before the piece starts, to be ready to play along"));
    m_tempoLabel->setText(tr("&Tempo:"));
    const int view = m_view->currentIndex();
    m_view->clear();
    m_view->addItems({tr("Score"), tr("Falling notes")});
    m_view->setCurrentIndex(std::max(0, view));
    m_updating = false;
    reloadList(m_path);
    tick();
}

void ScorePanel::saveSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("scores"));
    s.setValue(QStringLiteral("hear"), m_hear->isChecked());
    s.setValue(QStringLiteral("countIn"), m_countIn->isChecked());
    s.setValue(QStringLiteral("tempo"), m_tempo->value());
    s.setValue(QStringLiteral("view"), m_view->currentIndex());
    s.setValue(QStringLiteral("filter"), m_level->currentIndex());
    s.setValue(QStringLiteral("genre"), m_genre->currentData().toString());
    s.setValue(QStringLiteral("piece"), m_path);
}

QString ScorePanel::genreName(const QString& key) {
    static const struct {
        const char* key;
        const char* name;
    } names[] = {{"Pop", QT_TR_NOOP("Pop")},         {"Rock", QT_TR_NOOP("Rock")},          {"Electro", QT_TR_NOOP("Electro")},
                 {"Hip-hop", QT_TR_NOOP("Hip-hop")}, {"Jazz", QT_TR_NOOP("Jazz")},          {"Blues", QT_TR_NOOP("Blues")},
                 {"Soul", QT_TR_NOOP("Soul")},       {"Film", QT_TR_NOOP("Film music")},    {"Video games", QT_TR_NOOP("Video games")},
                 {"Classical", QT_TR_NOOP("Classical")}, {"Baroque", QT_TR_NOOP("Baroque")}, {"Romantic", QT_TR_NOOP("Romantic")},
                 {"Folk", QT_TR_NOOP("Folk and traditional")}, {"Christmas", QT_TR_NOOP("Christmas")}, {"Hymn", QT_TR_NOOP("Hymns")},
                 {"Other", QT_TR_NOOP("Other")}};
    for (const auto& n : names)
        if (key == QLatin1String(n.key)) return tr(n.name);
    return key;
}

void ScorePanel::refreshList(const QString& select) {
    m_stale = true;
    reloadList(select);
}

void ScorePanel::reloadList(const QString& select) {
    m_updating = true;
    if (m_stale) {
        m_entries = ScoreFiles::library();
        m_stale = false;
    }
    m_list->clear();
    const int filter = m_level->currentIndex();
    // The genres there are, every time (a library received adds some).
    const QString genreWanted = m_genre->currentData().toString();
    QStringList genres;
    for (const auto& e : m_entries)
        if (!e.genre.isEmpty() && !genres.contains(e.genre)) genres << e.genre;
    std::sort(genres.begin(), genres.end(), [](const QString& a, const QString& b) { return QString::localeAwareCompare(genreName(a), genreName(b)) < 0; });
    m_genre->clear();
    m_genre->addItem(tr("Every genre"), QString());
    for (const QString& g : genres) m_genre->addItem(genreName(g), g);
    const int gi = m_genre->findData(genreWanted);
    m_genre->setCurrentIndex(gi < 0 ? 0 : gi);
    const QString genre = m_genre->currentData().toString();
    const QString search = m_search->text().trimmed();
    static const char* levelNames[4] = {"", QT_TR_NOOP("Beginner"), QT_TR_NOOP("Intermediate"), QT_TR_NOOP("Advanced")};
    QListWidgetItem* chosen = nullptr;
    int shown = 0;
    for (const auto& e : m_entries) {
        const bool levelOk = filter == All || (filter == Mine && !e.builtIn) || (filter >= Beginner && filter <= Advanced && e.level == filter);
        if (!levelOk || (!genre.isEmpty() && e.genre != genre)) continue;
        if (!search.isEmpty() && !e.title.contains(search, Qt::CaseInsensitive) && !e.composer.contains(search, Qt::CaseInsensitive)) continue;
        QStringList details;
        if (!e.composer.isEmpty()) details << e.composer;
        if (!e.genre.isEmpty()) details << genreName(e.genre);
        if (e.level >= 1 && e.level <= 3) details << tr(levelNames[e.level]);
        if (!e.builtIn && e.source.isEmpty()) details << tr("my piece");
        auto* item = new QListWidgetItem(e.title + QStringLiteral("\n") + details.join(QStringLiteral(" \u2022 ")), m_list);
        item->setData(Qt::UserRole, e.path);
        QString tip = e.builtIn ? tr("Public domain, arranged for Ritournelle") : QFileInfo(e.path).fileName();
        if (!e.source.isEmpty()) tip = tr("From %1 (%2)").arg(e.source, e.licence.isEmpty() ? tr("licence not given") : e.licence);
        item->setToolTip(tip);
        if (e.path == select) chosen = item;
        ++shown;
    }
    m_search->setToolTip(tr("%1 pieces shown").arg(shown));
    if (chosen) m_list->setCurrentItem(chosen);
    m_updating = false;
    if (chosen && select != m_path) choose(select);
    if (!chosen && m_path.isEmpty() && m_list->count() > 0 && select.isEmpty()) {
        m_list->setCurrentRow(0);   // a first piece, shown
    }
    m_remove->setEnabled(!m_path.isEmpty() && !m_path.startsWith(QStringLiteral(":/")));
}

void ScorePanel::choose(const QString& path) {
    if (path.isEmpty() || path == m_path) return;
    m_engine->scoreStop();
    auto s = std::make_unique<Score>();
    QString error;
    if (!ScoreFiles::load(path, *s, error)) {
        Dialogs::warning(this, tr("Scores"), tr("This piece cannot be read: %1").arg(error));
        return;
    }
    m_score = std::move(s);
    m_path = path;
    m_beat = 0;
    m_staff->setScore(m_score.get());
    m_falling->setScore(m_score.get());
    QString title = QString::fromStdString(m_score->title);
    if (!m_score->composer.empty()) title += QStringLiteral(" — ") + QString::fromStdString(m_score->composer);
    m_title->setText(title);
    m_remove->setEnabled(!path.startsWith(QStringLiteral(":/")));
    saveSettings();
    tick();
}

void ScorePanel::playOrStop() {
    if (!m_score) return;
    if (m_engine->scorePlaying()) {
        m_engine->scoreStop();
        m_beat = m_engine->scoreBeat();
    } else {
        if (m_beat >= m_score->endBeat()) m_beat = 0;
        m_engine->scorePlay(*m_score, m_beat, m_tempo->value() / 100.0, m_hear->isChecked(), m_countIn->isChecked());
    }
    tick();
}

void ScorePanel::seek(double beat) {
    if (!m_score) return;
    m_beat = std::clamp(beat, 0.0, m_score->endBeat());
    if (m_engine->scorePlaying()) m_engine->scorePlay(*m_score, m_beat, m_tempo->value() / 100.0, m_hear->isChecked());
    m_staff->setBeat(m_beat, true);
    tick();
}

void ScorePanel::tick() {
    const bool playing = m_engine->scorePlaying();
    // Stopping keeps the place: it is a pause, and Play goes on from there.
    const bool paused = !playing && m_score && m_beat > 0 && m_beat < m_score->endBeat();
    m_play->setText(playing ? tr("Pause") : paused ? tr("Resume") : tr("Play"));
    m_play->setToolTip(tr("Space bar"));
    m_play->setEnabled(m_score != nullptr);
    m_rewind->setEnabled(m_score != nullptr);
    if (!m_score) {
        m_where->clear();
        m_title->setText(tr("Choose a piece in the list, or import one."));
        return;
    }
    if (playing) m_beat = m_engine->scoreBeat();
    if (playing || m_beat != m_shownBeat) {
        m_staff->setBeat(m_beat, playing);
        m_falling->setBeat(m_beat);
        m_shownBeat = m_beat;
    }
    const double bar = m_score->barBeats();
    const int counting = playing ? m_engine->scoreCountIn() : 0;
    if (counting > 0) m_where->setText(tr("Count-in: %1 / %2").arg(counting).arg(m_engine->scoreCountInLength()));
    else m_where->setText(tr("Bar %1 of %2").arg(std::min(m_score->barCount(), static_cast<int>(m_beat / bar) + 1)).arg(m_score->barCount()));
    // The keys to play now, for the MiniLab drawn.
    QSet<int> keys;
    if (playing)
        for (const auto& n : m_score->notes)
            if (m_beat >= n.start && m_beat < n.start + n.length) keys.insert(n.key);
    if (keys != m_guide) {
        m_guide = keys;
        emit guideChanged(keys);
    }
}

void ScorePanel::setShowNames(bool on) { m_falling->setShowNames(on); }

void ScorePanel::askImport() {
    QString start = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (start.isEmpty()) start = QDir::homePath();
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Import a piece"), start,
                                                            tr("Scores (%1)").arg(ScoreFiles::fileFilter()));
    if (!files.isEmpty()) importFiles(files);
}

void ScorePanel::importFiles(const QStringList& paths) {
    QString last;
    QStringList problems;
    for (const QString& p : paths) {
        if (QFileInfo(p).isDir()) {   // a folder dropped: all of it
            importFolder(p);
            continue;
        }
        QString stored, error;
        if (ScoreFiles::import(p, stored, error)) last = stored;
        else problems << QStringLiteral("%1: %2").arg(QFileInfo(p).fileName(), error);
    }
    if (!problems.isEmpty()) Dialogs::warning(this, tr("Import a piece"), tr("Not imported:\n%1").arg(problems.join(QLatin1Char('\n'))));
    if (!last.isEmpty()) showMine(last);
}

void ScorePanel::showMine(const QString& select) {
    // Shown at once, among the user's pieces, whatever genre and search were chosen.
    m_updating = true;
    if (m_level->currentIndex() != All) m_level->setCurrentIndex(Mine);
    m_genre->setCurrentIndex(0);
    m_search->clear();
    m_updating = false;
    m_searchDelay->stop();
    refreshList(select);
    if (!select.isEmpty()) choose(select);
}

void ScorePanel::askImportFolder() {
    QString start = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (start.isEmpty()) start = QDir::homePath();
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Import a folder of pieces"), start);
    if (!folder.isEmpty()) importFolder(folder);
}

void ScorePanel::importFolder(const QString& folder) {
    int imported = 0, already = 0, unreadable = 0;
    bool stopped = false;
    {
        ScoreFiles::FolderImport job(folder);
        QProgressDialog progress(tr("Looking for pieces in %1...").arg(QDir::toNativeSeparators(folder)), tr("Stop"), 0, 0, this);
        progress.setWindowTitle(tr("Import a folder of pieces"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(0);
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        progress.setValue(0);
        QCoreApplication::processEvents();
        const QStringList files = job.files();
        if (files.isEmpty()) {
            progress.close();
            Dialogs::information(this, tr("Import a folder of pieces"),
                                 tr("No piece found in %1 (MIDI .mid, .midi, .kar or MusicXML files).").arg(QDir::toNativeSeparators(folder)));
            return;
        }
        progress.setRange(0, static_cast<int>(files.size()));
        for (qsizetype i = 0; i < files.size(); ++i) {
            if (i % 10 == 0) {
                progress.setLabelText(tr("%1 of %2 pieces: %3").arg(i + 1).arg(files.size()).arg(QFileInfo(files[i]).completeBaseName()));
                progress.setValue(static_cast<int>(i));   // modal: the window's events processed here
            }
            if (progress.wasCanceled()) {
                stopped = true;
                break;
            }
            QString error;
            switch (job.add(files[i], error)) {
            case ScoreFiles::FolderImport::Imported:
                ++imported;
                break;
            case ScoreFiles::FolderImport::AlreadyThere:
                ++already;
                break;
            case ScoreFiles::FolderImport::Unreadable:
                ++unreadable;
                break;
            }
        }
        job.finish();
        progress.close();
    }
    QStringList lines;
    lines << (stopped ? tr("Stopped: %1 pieces imported.") : tr("%1 pieces imported.")).arg(imported);
    if (already > 0) lines << tr("%1 were already in your pieces.").arg(already);
    if (unreadable > 0) lines << tr("%1 could not be read (no notes, or not a score), left out.").arg(unreadable);
    if (imported > 0) lines << tr("Right click on a piece to change its genre.");
    Dialogs::information(this, tr("Import a folder of pieces"), lines.join(QLatin1Char('\n')));
    if (imported > 0) showMine(QString());
}

void ScorePanel::listMenu(const QPoint& pos) {
    QListWidgetItem* item = m_list->itemAt(pos);
    if (!item) return;
    const QString path = item->data(Qt::UserRole).toString();
    if (path.startsWith(QStringLiteral(":/"))) return;   // shipped: nothing to change
    ScoreFiles::Entry info = ScoreFiles::info(path);
    QMenu menu(this);
    QMenu* genres = menu.addMenu(tr("Genre"));
    for (const QString& g : ScoreFiles::genreKeys()) {
        QAction* a = genres->addAction(genreName(g));
        a->setCheckable(true);
        a->setChecked(info.genre == g);
        a->setData(g);
    }
    QAction* remove = menu.addAction(tr("Remove from my pieces"));
    QAction* chosen = menu.exec(m_list->viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == remove) {
        m_list->setCurrentItem(item);
        choose(path);
        removeCurrent();
        return;
    }
    if (info.title.isEmpty()) {   // not known yet: read once
        Score s;
        QString error;
        if (ScoreFiles::load(path, s, error)) {
            info.title = QString::fromStdString(s.title);
            info.composer = QString::fromStdString(s.composer);
            info.level = s.level ? s.level : rt::score::estimateLevel(s);
        }
    }
    info.genre = chosen->data().toString();
    ScoreFiles::setInfo(path, info);
    refreshList(m_path);
}

void ScorePanel::openFreeLibraries() {
    FreeLibraryDialog d(this);
    d.exec();
    if (d.received() > 0) refreshList(m_path);
}

void ScorePanel::removeCurrent() {
    if (m_path.isEmpty() || m_path.startsWith(QStringLiteral(":/"))) return;
    if (!Dialogs::confirm(this, tr("Scores"), tr("Remove \"%1\" from your pieces?").arg(m_title->text()), tr("Remove"))) return;
    m_engine->scoreStop();
    ScoreFiles::remove(m_path);
    m_score.reset();
    m_path.clear();
    m_staff->setScore(nullptr);
    m_falling->setScore(nullptr);
    refreshList();
    tick();
}

void ScorePanel::dragEnterEvent(QDragEnterEvent* e) {
    if (!e->mimeData()->hasUrls()) return;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile() && canImport(u.toLocalFile())) {
            e->acceptProposedAction();
            return;
        }
}

void ScorePanel::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile() && canImport(u.toLocalFile())) files << u.toLocalFile();
    if (!files.isEmpty()) {
        e->acceptProposedAction();
        importFiles(files);
    }
}
