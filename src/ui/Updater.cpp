// SPDX-License-Identifier: GPL-3.0-or-later
#include "Updater.h"

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "Dialogs.h"
#include "core/Version.h"

using rt::core::Platform;
using rt::core::ReleaseInfo;

namespace {

Platform currentPlatform() {
#if defined(Q_OS_WIN)
    return Platform::Windows;
#elif defined(Q_OS_MACOS)
    return Platform::MacOS;
#else
    return Platform::Linux;
#endif
}

QUrl releaseUrl() {
    const QByteArray env = qgetenv("RITOURNELLE_UPDATE_URL");
    if (!env.isEmpty()) return QUrl(QString::fromUtf8(env));
    return QUrl(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(QLatin1String(rt::core::kRepository)));
}

QNetworkRequest request(const QUrl& url) {
    QNetworkRequest rq(url);
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Ritournelle/" RITOURNELLE_VERSION_STRING));
    rq.setRawHeader("Accept", "application/vnd.github+json");
    rq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    rq.setTransferTimeout(30000);
    return rq;
}

QString shortNotes(QString notes) {
    notes = notes.trimmed();
    if (notes.size() > 1200) notes = notes.left(1200) + QStringLiteral("\n…");
    return notes;
}

} // namespace

Updater::Updater(QWidget* window, std::function<bool()> beforeQuit)
    : QObject(window), m_window(window), m_beforeQuit(std::move(beforeQuit)), m_net(new QNetworkAccessManager(this)) {}

// As in CMakeLists.txt: v0.0.14 -> "alpha 0.14"; v0.1.0 -> "beta 0.1", v0.1.2 -> "beta 0.1.2"; from 1.0 on,
// v1.0.0 -> "1.0", v1.2.3 -> "1.2.3".
QString Updater::label(const rt::core::Version& v) const {
    if (v.major == 0 && v.minor == 0) return QStringLiteral("alpha 0.%1").arg(v.patch, 2, 10, QLatin1Char('0'));
    if (v.major == 0)
        return v.patch == 0 ? QStringLiteral("beta 0.%1").arg(v.minor) : QStringLiteral("beta 0.%1.%2").arg(v.minor).arg(v.patch);
    return v.patch == 0 ? QStringLiteral("%1.%2").arg(v.major).arg(v.minor) : v.toString();
}

bool Updater::autoCheckEnabled() { return QSettings().value(QStringLiteral("update/autoCheck"), true).toBool(); }
void Updater::setAutoCheckEnabled(bool on) { QSettings().setValue(QStringLiteral("update/autoCheck"), on); }

void Updater::checkAtStartup() {
    if (!autoCheckEnabled()) return;
    check(true);
}

void Updater::check(bool silent) {
    if (m_busy) return;
    m_busy = true;
    QNetworkReply* reply = m_net->get(request(releaseUrl()));
    connect(reply, &QNetworkReply::finished, this, [this, reply, silent] {
        reply->deleteLater();
        m_busy = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || status != 200) {
            if (!silent) {
                const QString why = status == 404 ? tr("no version has been published yet.") : reply->errorString();
                Dialogs::warning(m_window, tr("Updates"), tr("Could not check for updates: %1").arg(why));
            }
            return;
        }
        QSettings().setValue(QStringLiteral("update/lastCheck"), QDateTime::currentDateTime());
        onRelease(reply->readAll(), silent);
    });
}

void Updater::onRelease(const QByteArray& data, bool silent) {
    ReleaseInfo r;
    QString err;
    if (!rt::core::parseRelease(data, currentPlatform(), r, &err)) {
        if (!silent) Dialogs::warning(m_window, tr("Updates"), tr("The server's answer could not be read: %1").arg(err));
        return;
    }
    const rt::core::Version local = rt::core::parseVersion(QStringLiteral(RITOURNELLE_VERSION_STRING));
    if (!rt::core::isNewer(r.version, local)) {
        if (!silent)
            Dialogs::information(m_window, tr("Updates"),
                                 tr("Ritournelle is up to date (version %1).").arg(QStringLiteral(RITOURNELLE_VERSION_LABEL)));
        return;
    }
    QSettings settings;
    const bool skipped = settings.value(QStringLiteral("update/skipped")).toString() == r.tag;
    if (silent && skipped) return;

    QDialog dlg(m_window);
    dlg.setWindowTitle(tr("Update available"));
    dlg.setMinimumWidth(520);
    auto* lay = new QVBoxLayout(&dlg);
    lay->addWidget(new QLabel(tr("<b>Ritournelle %1</b> is available.<br>You have version %2.")
                                  .arg(label(r.version), QStringLiteral(RITOURNELLE_VERSION_LABEL))));
    if (!r.notes.isEmpty()) {
        lay->addWidget(new QLabel(tr("What's new:")));
        auto* notes = new QTextBrowser;
        notes->setOpenExternalLinks(true);
        notes->setMarkdown(shortNotes(r.notes));
        notes->setMinimumHeight(220);
        lay->addWidget(notes, 1);
    }
    lay->addWidget(new QLabel(r.assetUrl.isEmpty() ? tr("Open the download page?")
                                                   : tr("Install now? Ritournelle will close and start again.")));
    auto* skip = new QCheckBox(tr("Skip this version (do not offer it again at start-up)"));
    skip->setChecked(skipped);
    lay->addWidget(skip);
    auto* buttons = new QDialogButtonBox;
    QPushButton* yes = buttons->addButton(r.assetUrl.isEmpty() ? tr("Open the page") : tr("Install"), QDialogButtonBox::AcceptRole);
    QPushButton* later = buttons->addButton(skipped ? tr("Close") : tr("Later"), QDialogButtonBox::RejectRole);
    yes->setDefault(true);
    yes->setEnabled(!skipped);
    // Ticked: installing makes no sense any more, only "Close" remains.
    connect(skip, &QCheckBox::toggled, &dlg, [this, yes, later](bool on) {
        yes->setEnabled(!on);
        later->setText(on ? tr("Close") : tr("Later"));
    });
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(buttons);
    const bool accepted = dlg.exec() == QDialog::Accepted;
    if (skip->isChecked()) settings.setValue(QStringLiteral("update/skipped"), r.tag);
    else if (skipped) settings.remove(QStringLiteral("update/skipped"));
    if (!accepted || skip->isChecked()) return;
    install(r);
}

void Updater::install(const ReleaseInfo& r) {
    // Local build (no AppImage) or no file for this platform: the page of the release.
    const bool appImage = currentPlatform() == Platform::Linux && !qEnvironmentVariableIsEmpty("APPIMAGE");
    if (r.assetUrl.isEmpty() || (currentPlatform() == Platform::Linux && !appImage)) {
        QDesktopServices::openUrl(QUrl(r.pageUrl.isEmpty() ? QString::fromLatin1(rt::core::kWebsite) : r.pageUrl));
        return;
    }
    QString target;
    if (appImage) {
        const QFileInfo cur(QString::fromLocal8Bit(qgetenv("APPIMAGE")));
        target = cur.dir().filePath(r.assetName);
        if (!QFileInfo(cur.absolutePath()).isWritable()) {
            Dialogs::warning(m_window, tr("Update"),
                             tr("The folder of Ritournelle (%1) cannot be written to: download the new version from the page that will open.")
                                 .arg(QDir::toNativeSeparators(cur.absolutePath())));
            QDesktopServices::openUrl(QUrl(r.pageUrl));
            return;
        }
    } else if (currentPlatform() == Platform::MacOS) {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (dir.isEmpty() || !QFileInfo(dir).isWritable()) dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        target = QDir(dir).filePath(r.assetName);
    } else {
        target = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath(r.assetName);
    }

    auto* progress = new QProgressDialog(tr("Downloading Ritournelle %1...").arg(label(r.version)), tr("Cancel"), 0, 100, m_window);
    progress->setWindowTitle(tr("Update"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setValue(0);
    auto* file = new QSaveFile(target + QStringLiteral(".part"), progress);
    if (!file->open(QIODevice::WriteOnly)) {
        Dialogs::warning(m_window, tr("Update"), tr("Could not write %1: %2").arg(QDir::toNativeSeparators(target), file->errorString()));
        progress->deleteLater();
        return;
    }
    QNetworkRequest rq = request(QUrl(r.assetUrl));
    rq.setRawHeader("Accept", "application/octet-stream");
    rq.setTransferTimeout(120000);
    QNetworkReply* reply = m_net->get(rq);
    connect(reply, &QNetworkReply::readyRead, file, [reply, file] { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, progress, [progress, r](qint64 got, qint64 total) {
        if (total <= 0) total = r.assetSize;
        if (total > 0) progress->setValue(static_cast<int>(100 * got / total));
    });
    connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, progress, r, target] {
        reply->deleteLater();
        file->write(reply->readAll());
        const bool ok = reply->error() == QNetworkReply::NoError &&
                        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
        const qint64 size = file->size();
        if (!ok || (r.assetSize > 0 && size != r.assetSize)) {
            file->cancelWriting();
            const bool canceled = reply->error() == QNetworkReply::OperationCanceledError;
            progress->deleteLater();
            if (!canceled)
                Dialogs::warning(m_window, tr("Update"),
                                 tr("Incomplete download (%1). Nothing was changed.")
                                     .arg(ok ? tr("%1 bytes received out of %2").arg(size).arg(r.assetSize) : reply->errorString()));
            return;
        }
        // QSaveFile writes to a temporary file then renames it: the final file only exists once complete.
        if (!file->commit()) {
            progress->deleteLater();
            Dialogs::warning(m_window, tr("Update"), tr("The download could not be saved."));
            return;
        }
        progress->deleteLater();
        QFile::remove(target);
        if (!QFile::rename(target + QStringLiteral(".part"), target)) {
            Dialogs::warning(m_window, tr("Update"), tr("Could not rename the downloaded file to %1.").arg(QDir::toNativeSeparators(target)));
            return;
        }
        finishDownload(r, target);
    });
}

void Updater::finishDownload(const ReleaseInfo& r, const QString& file) {
    if (m_beforeQuit && !m_beforeQuit()) {
        Dialogs::information(m_window, tr("Update"), tr("Installation postponed. The file is ready: %1").arg(QDir::toNativeSeparators(file)));
        return;
    }
    if (currentPlatform() == Platform::MacOS) {
        // The Finder mounts the disk image; the user drags Ritournelle onto Applications (replace).
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file))) {
            Dialogs::warning(m_window, tr("Update"), tr("New version downloaded: %1\nOpen it from the Finder.").arg(file));
            return;
        }
        Dialogs::information(m_window, tr("Update"),
                             tr("The disk image of Ritournelle %1 is open in the Finder.\n\nRitournelle will now close: drag the new "
                                "Ritournelle onto the Applications folder (choose \"Replace\"), then start it again.")
                                 .arg(label(r.version)));
        QApplication::quit();
        return;
    }
    if (currentPlatform() == Platform::Windows) {
        // ShellExecute (through openUrl): Windows asks for the installer's permission.
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file))) {
            Dialogs::warning(m_window, tr("Update"), tr("Could not start the installer: %1").arg(QDir::toNativeSeparators(file)));
            return;
        }
    } else {
        QFile::setPermissions(file, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                                        QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::ExeOther);
        const QString old = QString::fromLocal8Bit(qgetenv("APPIMAGE"));
        if (!QProcess::startDetached(file, {})) {
            Dialogs::warning(m_window, tr("Update"), tr("New version downloaded but it could not be started: %1").arg(file));
            return;
        }
        if (!old.isEmpty() && QFileInfo(old).absoluteFilePath() != QFileInfo(file).absoluteFilePath()) QFile::remove(old);
    }
    QApplication::quit();
}
