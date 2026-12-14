// SPDX-License-Identifier: GPL-3.0-or-later
#include "SfzLibraryDialog.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressBar>
#include <QPushButton>
#include <QStorageInfo>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <map>

#include "Dialogs.h"
#include "SoundPanel.h"
#include "audio/Engine.h"
#include "core/Version.h"

using rt::audio::Engine;
using rt::audio::SfzCatalogEntry;
using rt::audio::Sound;

namespace {

enum Column { kName, kSize, kLicense, kState };
constexpr int kIndexRole = Qt::UserRole + 1;   // the catalogue entry of an instrument's row

QString sizeText(qint64 bytes) {
    const double mib = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mib >= 1024.0) return SfzLibraryDialog::tr("%1 GB").arg(QLocale().toString(mib / 1024.0, 'f', 1));
    return SfzLibraryDialog::tr("%1 MB").arg(QLocale().toString(std::max(1.0, mib), 'f', 0));
}

// An existing folder at or above PATH, for the free space of where it will be.
QString existingAncestor(QString path) {
    while (!path.isEmpty() && !QFileInfo::exists(path)) {
        const QString up = QFileInfo(path).path();
        if (up == path) break;
        path = up;
    }
    return path;
}

} // namespace

SfzLibraryDialog::SfzLibraryDialog(Engine* engine, QWidget* parent) : QDialog(parent), m_engine(engine) {
    setWindowTitle(tr("Library of SFZ instruments"));
    resize(820, 600);
    m_catalogue = rt::audio::loadSfzCatalog(&m_catalogueError);

    auto* lay = new QVBoxLayout(this);
    auto* intro = new QLabel(
        tr("Free sampled instruments, made and shared by their authors. Check the ones you want and install them: each "
           "one is downloaded from its authors' repository, checked, then added to the list of sounds in its family. "
           "The light selection holds the small instruments; the large ones (grand pianos, orchestra) take several "
           "hundred megabytes each."));
    intro->setWordWrap(true);
    lay->addWidget(intro);

    auto* folderRow = new QHBoxLayout;
    m_folder = new QLabel;
    m_folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_folder->setWordWrap(true);
    m_change = new QPushButton(tr("C&hange..."));
    m_change->setToolTip(tr("Where new instruments are installed. Those already installed stay where they are."));
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(m_change);
    lay->addLayout(folderRow);

    m_tree = new QTreeWidget;
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({tr("Instrument"), tr("Size"), tr("Licence"), tr("State")});
    m_tree->header()->setSectionResizeMode(kName, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(kSize, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(kLicense, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(kState, QHeaderView::ResizeToContents);
    m_tree->header()->setStretchLastSection(false);
    lay->addWidget(m_tree, 1);

    m_details = new QLabel;
    m_details->setWordWrap(true);
    m_details->setOpenExternalLinks(true);
    m_details->setTextFormat(Qt::RichText);
    m_details->setMinimumHeight(m_details->fontMetrics().lineSpacing() * 3);
    m_details->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    lay->addWidget(m_details);

    auto* checkRow = new QHBoxLayout;
    m_light = new QPushButton(tr("&Light selection"));
    m_all = new QPushButton(tr("&Everything"));
    m_none = new QPushButton(tr("N&one"));
    checkRow->addWidget(m_light);
    checkRow->addWidget(m_all);
    checkRow->addWidget(m_none);
    checkRow->addStretch(1);
    m_summary = new QLabel;
    checkRow->addWidget(m_summary);
    lay->addLayout(checkRow);

    m_bar = new QProgressBar;
    m_bar->setRange(0, 1000);
    m_bar->hide();
    lay->addWidget(m_bar);
    m_state = new QLabel;
    m_state->setWordWrap(true);
    lay->addWidget(m_state);

    auto* buttons = new QDialogButtonBox;
    m_install = buttons->addButton(tr("&Install"), QDialogButtonBox::ActionRole);
    m_install->setToolTip(tr("Installs the checked instruments that are not installed yet, and updates the others."));
    m_remove = buttons->addButton(tr("&Remove"), QDialogButtonBox::ActionRole);
    m_remove->setToolTip(tr("Takes the checked instruments out of the list of sounds and deletes their files."));
    m_cancel = buttons->addButton(tr("&Stop"), QDialogButtonBox::ActionRole);
    m_cancel->hide();
    buttons->addButton(QDialogButtonBox::Close);
    lay->addWidget(buttons);

    m_net = new QNetworkAccessManager(this);
    m_poll.setInterval(150);

    connect(m_change, &QPushButton::clicked, this, &SfzLibraryDialog::chooseFolder);
    connect(m_light, &QPushButton::clicked, this, [this] { checkWhere([](const SfzCatalogEntry& e) { return e.light; }); });
    connect(m_all, &QPushButton::clicked, this, [this] { checkWhere([](const SfzCatalogEntry&) { return true; }); });
    connect(m_none, &QPushButton::clicked, this, [this] { checkWhere([](const SfzCatalogEntry&) { return false; }); });
    connect(m_install, &QPushButton::clicked, this, &SfzLibraryDialog::install);
    connect(m_remove, &QPushButton::clicked, this, &SfzLibraryDialog::remove);
    connect(m_cancel, &QPushButton::clicked, this, &SfzLibraryDialog::cancel);
    connect(buttons, &QDialogButtonBox::rejected, this, &SfzLibraryDialog::reject);
    connect(m_tree, &QTreeWidget::itemChanged, this, [this] { if (!m_filling) updateSummary(); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &SfzLibraryDialog::showDetails);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (m_current < 0) return;
        const SfzCatalogEntry& e = m_catalogue[m_current];
        const qint64 now = m_unpackedBytes.load();
        const double part = e.installedBytes > 0 ? std::min(1.0, static_cast<double>(now) / static_cast<double>(e.installedBytes)) : 0.0;
        m_bar->setValue(static_cast<int>(1000.0 * (static_cast<double>(m_doneBytes) + e.installedBytes * (0.5 + 0.5 * part)) /
                                         static_cast<double>(std::max<qint64>(1, m_totalBytes))));
        m_state->setText(tr("Checking and installing %1 (%2 of %3)...").arg(e.name, sizeText(now), sizeText(e.installedBytes)));
    });

    fill();
}

SfzLibraryDialog::~SfzLibraryDialog() {
    // Quitting while it works: stopped, its pieces left for the next time (deleted then).
    m_stop = true;
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
    }
    if (m_unpacker) {
        m_unpacker->disconnect(this);
        m_unpacker->wait();
        delete m_unpacker;
    }
    if (m_zip) {
        m_zip->close();
        m_zip->remove();
        delete m_zip;
    }
}

void SfzLibraryDialog::reject() {
    if (m_active) {
        hide();   // the work goes on
        return;
    }
    QDialog::reject();
}

void SfzLibraryDialog::fill() {
    m_filling = true;
    m_tree->clear();
    m_items.clear();
    if (m_catalogue.isEmpty()) {
        m_state->setText(m_catalogueError.isEmpty() ? tr("The catalogue of instruments is empty.") : m_catalogueError);
        for (QPushButton* b : {m_light, m_all, m_none, m_install, m_remove}) b->setEnabled(false);
    }
    // By family (of an instrument's first program), in the order of the list of sounds; by name within one.
    std::map<int, QList<int>> byFamily;
    for (int i = 0; i < m_catalogue.size(); ++i) byFamily[m_catalogue[i].programs.front().family] << i;
    for (int i = 0; i < m_catalogue.size(); ++i) m_items << nullptr;
    for (auto& [family, list] : byFamily) {
        std::sort(list.begin(), list.end(), [this](int a, int b) { return m_catalogue[a].name.localeAwareCompare(m_catalogue[b].name) < 0; });
        auto* top = new QTreeWidgetItem(m_tree, QStringList(SoundPanel::sfzFamilyName(family)));
        top->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        top->setCheckState(kName, Qt::Unchecked);
        top->setFirstColumnSpanned(false);
        qint64 bytes = 0;
        for (int i : list) {
            const SfzCatalogEntry& e = m_catalogue[i];
            auto* it = new QTreeWidgetItem(top);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            it->setCheckState(kName, Qt::Unchecked);
            it->setData(kName, kIndexRole, i);
            QString name = e.name;
            if (e.programs.size() > 1) name += tr(" (%1 sounds)").arg(e.programs.size());
            it->setText(kName, name);
            it->setText(kSize, sizeText(e.installedBytes));
            it->setTextAlignment(kSize, Qt::AlignRight | Qt::AlignVCenter);
            it->setText(kLicense, e.license);
            QStringList sounds;
            for (const auto& p : e.programs) sounds << p.name + QStringLiteral(" (") + SoundPanel::sfzFamilyName(p.family) + QLatin1Char(')');
            it->setToolTip(kName, tr("By %1").arg(e.author) + QStringLiteral("\n") + sounds.join(QLatin1Char('\n')));
            m_items[i] = it;
            bytes += e.installedBytes;
        }
        top->setText(kSize, sizeText(bytes));
        top->setTextAlignment(kSize, Qt::AlignRight | Qt::AlignVCenter);
    }
    m_tree->expandAll();
    m_filling = false;
    refreshStates();
}

QString SfzLibraryDialog::folderOf(int index) const {
    return QDir(m_active ? m_library : rt::audio::sfzLibraryFolder()).filePath(m_catalogue[index].id);
}

void SfzLibraryDialog::refreshStates() {
    m_folder->setText(tr("Folder: %1").arg(QDir::toNativeSeparators(m_active ? m_library : rt::audio::sfzLibraryFolder())));
    m_filling = true;
    for (int i = 0; i < m_catalogue.size(); ++i) {
        const rt::audio::SfzInstalled in = rt::audio::sfzInstalled(folderOf(i));
        QString state;
        if (in.present) state = in.commit == m_catalogue[i].commit ? tr("Installed") : tr("Update available");
        if (i == m_current) state = tr("Installing...");
        m_items[i]->setText(kState, state);
        QFont f = m_items[i]->font(kName);
        f.setBold(in.present);
        m_items[i]->setFont(kName, f);
    }
    m_filling = false;
    updateSummary();
}

QList<int> SfzLibraryDialog::checked() const {
    QList<int> out;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i]->checkState(kName) == Qt::Checked) out << i;
    return out;
}

void SfzLibraryDialog::checkWhere(bool (*which)(const SfzCatalogEntry&)) {
    m_filling = true;
    for (int i = 0; i < m_items.size(); ++i) m_items[i]->setCheckState(kName, which(m_catalogue[i]) ? Qt::Checked : Qt::Unchecked);
    m_filling = false;
    updateSummary();
}

void SfzLibraryDialog::updateSummary() {
    const QList<int> c = checked();
    qint64 bytes = 0;
    int toInstall = 0, installed = 0;
    for (int i : c) {
        const rt::audio::SfzInstalled in = rt::audio::sfzInstalled(folderOf(i));
        if (in.present) ++installed;
        if (!in.present || in.commit != m_catalogue[i].commit) {
            ++toInstall;
            bytes += m_catalogue[i].installedBytes;
        }
    }
    m_summary->setText(c.isEmpty() ? tr("Nothing checked.")
                                   : tr("Checked: %1 instruments, %2 to install.").arg(c.size()).arg(sizeText(bytes)));
    m_install->setEnabled(!m_active && toInstall > 0);
    m_remove->setEnabled(!m_active && installed > 0);
}

void SfzLibraryDialog::showDetails() {
    QTreeWidgetItem* it = m_tree->currentItem();
    if (!it || !it->data(kName, kIndexRole).isValid()) {
        m_details->clear();
        return;
    }
    const SfzCatalogEntry& e = m_catalogue[it->data(kName, kIndexRole).toInt()];
    QString html = QStringLiteral("<b>%1</b> — %2<br>").arg(e.name.toHtmlEscaped(), tr("by %1").arg(e.author.toHtmlEscaped()));
    html += tr("Licence: %1").arg(e.licenseUrl.isEmpty() ? e.license.toHtmlEscaped()
                                                          : QStringLiteral("<a href=\"%1\">%2</a>").arg(e.licenseUrl.toHtmlEscaped(), e.license.toHtmlEscaped()));
    if (!e.homepage.isEmpty())
        html += QStringLiteral(" · <a href=\"%1\">%2</a>").arg(e.homepage.toHtmlEscaped(), tr("its page"));
    if (!e.attribution.isEmpty()) html += QStringLiteral("<br>") + tr("Credit to give when sharing what you make with it: %1").arg(e.attribution.toHtmlEscaped());
    m_details->setText(html);
}

void SfzLibraryDialog::chooseFolder() {
    const QString f = QFileDialog::getExistingDirectory(this, tr("Folder of the SFZ instruments"), rt::audio::sfzLibraryFolder());
    if (f.isEmpty()) return;
    rt::audio::setSfzLibraryFolder(QDir(f).absolutePath());
    refreshStates();
}

// ------------------------------------------------------------------------------------------- the work

void SfzLibraryDialog::setActive(bool active) {
    m_active = active;
    for (QPushButton* b : {m_change, m_light, m_all, m_none}) b->setEnabled(!active);
    // The checks stay as they are while it works (the list can still be scrolled and read).
    m_filling = true;
    QList<QTreeWidgetItem*> all = m_items;
    for (int t = 0; t < m_tree->topLevelItemCount(); ++t) all << m_tree->topLevelItem(t);
    for (QTreeWidgetItem* it : all) {
        const Qt::ItemFlags fl = it->flags();
        it->setFlags(active ? fl & ~Qt::ItemIsUserCheckable : fl | Qt::ItemIsUserCheckable);
    }
    m_filling = false;
    m_cancel->setVisible(active);
    m_bar->setVisible(active);
    updateSummary();
}

void SfzLibraryDialog::install() {
    m_todo.clear();
    m_totalBytes = 0;
    qint64 largest = 0;
    m_library = rt::audio::sfzLibraryFolder();
    for (int i : checked()) {
        const rt::audio::SfzInstalled in = rt::audio::sfzInstalled(QDir(m_library).filePath(m_catalogue[i].id));
        if (in.present && in.commit == m_catalogue[i].commit) continue;
        m_todo << i;
        m_totalBytes += m_catalogue[i].installedBytes;
        largest = std::max(largest, m_catalogue[i].installedBytes);
    }
    if (m_todo.isEmpty()) return;
    // Room for all of them, and for the zip of the largest beside it while it is unpacked.
    if (!QDir().mkpath(m_library)) {
        Dialogs::warning(this, windowTitle(), tr("The folder %1 cannot be made.").arg(QDir::toNativeSeparators(m_library)));
        return;
    }
    const QStorageInfo disk(existingAncestor(m_library));
    const qint64 need = m_totalBytes + largest + (64ll << 20);
    if (disk.isValid() && disk.bytesAvailable() >= 0 && disk.bytesAvailable() < need) {
        Dialogs::warning(this, windowTitle(),
                         tr("There is not enough room on the disk: %1 needed, %2 free. Check fewer instruments, or "
                            "choose another folder.").arg(sizeText(need), sizeText(disk.bytesAvailable())));
        return;
    }
    // Pieces left by an installation that was stopped.
    QDirIterator left(m_library, {QStringLiteral("*.part")}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    while (left.hasNext()) {
        const QFileInfo fi(left.next());
        if (fi.isDir()) QDir(fi.filePath()).removeRecursively();
        else QFile::remove(fi.filePath());
    }
    m_doneBytes = 0;
    m_installed = 0;
    m_errors.clear();
    m_stop = false;
    setActive(true);
    m_bar->setValue(0);
    next();
}

void SfzLibraryDialog::next() {
    if (m_stop) {
        finish(tr("Stopped."));
        return;
    }
    if (m_todo.isEmpty()) {
        finish(QString());
        return;
    }
    m_current = m_todo.takeFirst();
    refreshStates();
    const SfzCatalogEntry& e = m_catalogue[m_current];
    m_received = 0;
    m_writeFailed = false;
    m_unpackedBytes = 0;
    m_zip = new QFile(QDir(m_library).filePath(e.id + QStringLiteral(".zip.part")));
    if (!m_zip->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_errors << tr("%1: %2 cannot be written.").arg(e.name, QDir::toNativeSeparators(m_zip->fileName()));
        delete m_zip;
        m_zip = nullptr;
        m_doneBytes += e.installedBytes;
        QTimer::singleShot(0, this, &SfzLibraryDialog::next);
        return;
    }
    QNetworkRequest rq{QUrl(e.url)};
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Ritournelle/" RITOURNELLE_VERSION_STRING));
    rq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    rq.setTransferTimeout(60000);   // a minute without anything received
    m_reply = m_net->get(rq);
    m_state->setText(tr("Downloading %1...").arg(e.name));
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        const QByteArray data = m_reply->readAll();
        if (m_writeFailed) return;
        if (m_zip->write(data) != data.size()) {
            m_writeFailed = true;
            m_reply->abort();
            return;
        }
        m_received += data.size();
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        const SfzCatalogEntry& e = m_catalogue[m_current];
        // GitHub often gives no total: the installed size stands for it (samples barely shrink in a zip).
        const double part = total > 0 ? static_cast<double>(got) / static_cast<double>(total)
                                      : std::min(0.95, static_cast<double>(got) / static_cast<double>(std::max<qint64>(1, e.installedBytes)));
        m_bar->setValue(static_cast<int>(1000.0 * (static_cast<double>(m_doneBytes) + e.installedBytes * 0.5 * part) /
                                         static_cast<double>(std::max<qint64>(1, m_totalBytes))));
        m_state->setText(total > 0 ? tr("Downloading %1 (%2 of %3)...").arg(e.name, sizeText(got), sizeText(total))
                                   : tr("Downloading %1 (%2)...").arg(e.name, sizeText(got)));
    });
    connect(m_reply, &QNetworkReply::finished, this, &SfzLibraryDialog::downloaded);
}

void SfzLibraryDialog::downloaded() {
    QNetworkReply* reply = m_reply;
    m_reply = nullptr;
    reply->deleteLater();
    const SfzCatalogEntry& e = m_catalogue[m_current];
    if (reply->bytesAvailable() > 0 && !m_writeFailed) {
        const QByteArray rest = reply->readAll();
        if (m_zip->write(rest) != rest.size()) m_writeFailed = true;
    }
    m_zip->close();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QString error;
    if (m_stop) error = tr("stopped");
    else if (m_writeFailed) error = tr("the disk is full, or the folder cannot be written");
    else if (reply->error() != QNetworkReply::NoError) error = reply->errorString();
    else if (reply->url().scheme().startsWith(QStringLiteral("http")) && status != 200) error = tr("the server answered %1").arg(status);
    if (!error.isEmpty()) {
        m_zip->remove();
        delete m_zip;
        m_zip = nullptr;
        unpacked(false, error);
        return;
    }
    // Unpacked and checked in a thread: an instrument can be a few gigabytes.
    const QString zip = m_zip->fileName();
    const QString library = m_library;
    auto* ok = new bool(false);
    auto* why = new QString;
    m_unpacker = QThread::create([this, e, zip, library, ok, why] {
        *ok = rt::audio::installSfzInstrument(e, zip, library, why, [this](qint64 b) { m_unpackedBytes = b; }, &m_stop);
        QFile::remove(zip);
    });
    connect(m_unpacker, &QThread::finished, this, [this, ok, why] {
        m_unpacker->deleteLater();
        m_unpacker = nullptr;
        m_poll.stop();
        delete m_zip;
        m_zip = nullptr;
        const bool done = *ok;
        const QString error = *why;
        delete ok;
        delete why;
        unpacked(done, error);
    });
    m_poll.start();
    m_unpacker->start();
}

void SfzLibraryDialog::unpacked(bool ok, const QString& error) {
    const SfzCatalogEntry& e = m_catalogue[m_current];
    if (ok) {
        ++m_installed;
        addToSounds(m_current);
    } else if (!m_stop) {
        // The usual case said in the user's language; the others are technical (a damaged archive...).
        const QString why = error.startsWith(QStringLiteral("what was received"))
                                ? tr("what was received is not what the catalogue checked (damaged download?)")
                                : error;
        m_errors << tr("%1: %2").arg(e.name, why);
    }
    m_doneBytes += e.installedBytes;
    m_current = -1;
    next();
}

void SfzLibraryDialog::addToSounds(int index) {
    const SfzCatalogEntry& e = m_catalogue[index];
    const QDir folder(QDir(m_library).filePath(e.id));
    std::vector<Sound> sounds;
    for (const auto& p : e.programs) {
        Sound s;
        s.sfz = QFile::encodeName(folder.absoluteFilePath(p.file)).toStdString();
        s.name = p.name.toStdString();
        s.family = p.family;
        s.gainDb = static_cast<float>(p.gainDb);
        sounds.push_back(s);
    }
    m_engine->addSfzSounds(sounds);
}

void SfzLibraryDialog::cancel() {
    m_stop = true;
    if (m_reply) m_reply->abort();   // finished follows, then next() stops
}

void SfzLibraryDialog::finish(const QString& message) {
    m_current = -1;
    setActive(false);
    refreshStates();
    QString text = message;
    if (text.isEmpty()) text = tr("Instruments installed: %1. They are in the list of sounds, at the head of their family.").arg(m_installed);
    if (!m_errors.isEmpty()) text += QStringLiteral("\n") + tr("Not installed:") + QStringLiteral("\n") + m_errors.join(QLatin1Char('\n'));
    m_state->setText(text);
    if (!isVisible() && !m_errors.isEmpty()) {
        show();
        raise();
    }
}

void SfzLibraryDialog::remove() {
    QList<int> which;
    QStringList names;
    for (int i : checked())
        if (rt::audio::sfzInstalled(folderOf(i)).present) {
            which << i;
            names << m_catalogue[i].name;
        }
    if (which.isEmpty()) return;
    if (!Dialogs::confirm(this, windowTitle(),
                          tr("Remove these instruments? They leave the list of sounds and their files are deleted.\n\n%1").arg(names.join(QLatin1Char('\n'))),
                          tr("Remove")))
        return;
    QStringList failed;
    for (int i : which) {
        const QString folder = folderOf(i);
        m_engine->removeSfzIn(folder);
        if (!QDir(folder).removeRecursively()) failed << m_catalogue[i].name;
    }
    refreshStates();
    m_state->setText(failed.isEmpty() ? tr("Instruments removed: %1.").arg(which.size())
                                      : tr("Some files could not be deleted (in use?): %1").arg(failed.join(QStringLiteral(", "))));
}
