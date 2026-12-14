// SPDX-License-Identifier: GPL-3.0-or-later
#include "SfzDialog.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

#include "audio/Engine.h"
#include "audio/SfzLibrary.h"
#include "Dialogs.h"
#include "SoundPanel.h"

using rt::audio::Engine;
using rt::audio::Sound;

namespace {

// Where the file dialogs open: the folder used last, else the user's music.
QString lastFolder() {
    const QString f = QSettings().value(QStringLiteral("sfzFiles/lastFolder")).toString();
    return !f.isEmpty() && QDir(f).exists() ? f : QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
}

void rememberFolder(const QString& folder) { QSettings().setValue(QStringLiteral("sfzFiles/lastFolder"), folder); }

constexpr int kFolderMax = 1000;   // .sfz files taken from one folder

} // namespace

SfzDialog::SfzDialog(Engine* engine, QWidget* parent) : QDialog(parent), m_engine(engine) {
    setWindowTitle(tr("SFZ instruments"));
    resize(720, 420);
    auto* lay = new QVBoxLayout(this);
    auto* intro = new QLabel(
        tr("Sampled instruments in the SFZ format: a .sfz file and its sound files. Once added, each one is a sound of "
           "the list, at the head of its family; its family is guessed from its name, and can be changed here. Free "
           "instruments can be found on <a href=\"https://sfzinstruments.github.io\">sfzinstruments.github.io</a>: "
           "check the licence of each one before sharing what you make with it."));
    intro->setWordWrap(true);
    intro->setOpenExternalLinks(true);
    intro->setTextFormat(Qt::RichText);
    lay->addWidget(intro);

    m_table = new QTableWidget(0, 4);
    m_table->setHorizontalHeaderLabels({tr("Instrument"), tr("Family"), tr("Level"), tr("File")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_table->horizontalHeaderItem(2)->setToolTip(
        tr("Louder or softer, to sit level with the other sounds. The instruments of the library come set; heard at "
           "once on the keys."));
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lay->addWidget(m_table, 1);

    auto* row = new QHBoxLayout;
    auto* addFiles = new QPushButton(tr("Add &files..."));
    auto* addFolder = new QPushButton(tr("Add a f&older..."));
    m_remove = new QPushButton(tr("&Remove"));
    m_remove->setToolTip(tr("Takes the instrument out of Ritournelle's list; its files stay where they are."));
    auto* library = new QPushButton(tr("Free &instruments..."));
    library->setToolTip(tr("The library of free instruments: installed in one click, sorted by family."));
    row->addWidget(library);
    row->addWidget(addFiles);
    row->addWidget(addFolder);
    row->addStretch(1);
    row->addWidget(m_remove);
    lay->addLayout(row);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    lay->addWidget(buttons);

    connect(library, &QPushButton::clicked, this, [this] {
        m_libraryWanted = true;
        accept();
    });
    connect(addFiles, &QPushButton::clicked, this, &SfzDialog::addFiles);
    connect(addFolder, &QPushButton::clicked, this, &SfzDialog::addFolder);
    connect(m_remove, &QPushButton::clicked, this, &SfzDialog::removeSelected);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_table, &QTableWidget::itemSelectionChanged, this,
            [this] { m_remove->setEnabled(!m_table->selectionModel()->selectedRows().isEmpty()); });
    connect(m_engine, &Engine::sfzChanged, this, &SfzDialog::fill);
    fill();
}

void SfzDialog::fill() {
    if (m_filling) return;
    m_filling = true;
    const auto& list = m_engine->sfzInstruments();
    m_table->setRowCount(static_cast<int>(list.size()));
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        const Sound& s = list[static_cast<size_t>(i)];
        const QString file = QFile::decodeName(s.sfz.c_str());
        m_table->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(s.name)));
        auto* family = new QComboBox;
        for (int f = 0; f <= Sound::kDrumKitCategory; ++f) family->addItem(SoundPanel::sfzFamilyName(f), f);
        family->setCurrentIndex(family->findData(s.family));
        connect(family, &QComboBox::activated, this, [this, family, file] {
            // Found by its file: the rows may have moved since.
            const auto& now = m_engine->sfzInstruments();
            for (int k = 0; k < static_cast<int>(now.size()); ++k)
                if (QFile::decodeName(now[static_cast<size_t>(k)].sfz.c_str()) == file) m_engine->setSfzFamily(k, family->currentData().toInt());
        });
        m_table->setCellWidget(i, 1, family);
        auto* level = new QDoubleSpinBox;
        level->setRange(-24.0, 24.0);
        level->setSingleStep(1.0);
        level->setDecimals(1);
        level->setSuffix(tr(" dB"));
        level->setValue(static_cast<double>(s.gainDb));
        level->setKeyboardTracking(false);
        connect(level, &QDoubleSpinBox::valueChanged, this, [this, file](double db) {
            const auto& now = m_engine->sfzInstruments();
            m_filling = true;   // the table stays as it is (this box is being used)
            for (int k = 0; k < static_cast<int>(now.size()); ++k)
                if (QFile::decodeName(now[static_cast<size_t>(k)].sfz.c_str()) == file) m_engine->setSfzGain(k, db);
            m_filling = false;
        });
        m_table->setCellWidget(i, 2, level);
        auto* path = new QTableWidgetItem(QDir::toNativeSeparators(file));
        path->setToolTip(QDir::toNativeSeparators(file));
        if (!QFile::exists(file)) path->setForeground(Qt::red);
        m_table->setItem(i, 3, path);
    }
    m_remove->setEnabled(!m_table->selectionModel()->selectedRows().isEmpty());
    m_filling = false;
}

void SfzDialog::addFiles() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add SFZ instruments"), lastFolder(),
                                                            tr("SFZ instruments (*.sfz)"));
    if (files.isEmpty()) return;
    rememberFolder(QFileInfo(files.front()).absolutePath());
    added(m_engine->addSfz(files), static_cast<int>(files.size()));
}

void SfzDialog::addFolder() {
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Add the SFZ instruments of a folder"), lastFolder());
    if (folder.isEmpty()) return;
    rememberFolder(folder);
    QStringList files;
    for (const std::string& f : rt::audio::findSfzFiles(QDir(folder).absolutePath().toStdString(), kFolderMax))
        files << QString::fromStdString(f);
    if (files.isEmpty()) {
        Dialogs::information(this, tr("SFZ instruments"), tr("There is no .sfz file in this folder or its subfolders."));
        return;
    }
    added(m_engine->addSfz(files), static_cast<int>(files.size()));
}

void SfzDialog::added(int count, int offered) {
    if (count == offered) return;   // the list shows them
    Dialogs::information(this, tr("SFZ instruments"),
                         count == 0 ? tr("These instruments are already in the list.")
                                    : tr("Instruments added: %1. The others were already in the list.").arg(count));
}

void SfzDialog::removeSelected() {
    QList<int> rows;
    for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) rows << i.row();
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int r : rows) m_engine->removeSfz(r);
}
