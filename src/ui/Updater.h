// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QPointer>
#include <functional>

#include "core/UpdateInfo.h"

class QNetworkAccessManager;
class QWidget;

// Checks for and installs updates (GitHub Releases of the public repository), as VLCAD does.
// Windows: downloads the installer and starts it (Windows asks for permission), then SectorRig quits.
// Linux (AppImage): downloads the new AppImage next to the old one, makes it executable, removes the old
// one and starts the new one. macOS: the disk image goes to Downloads and is opened in the Finder.
// Other cases (a local build): opens the download page.
// The address checked can be replaced with the environment variable SECTORRIG_UPDATE_URL (tests).
class Updater : public QObject {
    Q_OBJECT
public:
    // beforeQuit: called before quitting to install; false = cancel.
    Updater(QWidget* window, std::function<bool()> beforeQuit);

    // silent: automatic check at start-up (no message when up to date or offline).
    void check(bool silent);
    static bool autoCheckEnabled();
    static void setAutoCheckEnabled(bool on);
    void checkAtStartup();

private:
    void onRelease(const QByteArray& data, bool silent);
    void install(const rt::core::ReleaseInfo& r);
    void finishDownload(const rt::core::ReleaseInfo& r, const QString& file);
    QString label(const rt::core::Version& v) const;

    QPointer<QWidget> m_window;
    std::function<bool()> m_beforeQuit;
    QNetworkAccessManager* m_net = nullptr;
    bool m_busy = false;
};
