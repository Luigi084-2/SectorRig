// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QString>

namespace rt::core {

// Updates published on GitHub (Releases of the public repository). No network here: parsing and comparison only.
// Convention: git tag "v<MAJOR>.<MINOR>.<PATCH>" = CMake version (v0.0.14 = alpha 0.14).

inline const char* kRepository = "Luigi084-2/SectorRig";
inline const char* kWebsite = "https://github.com/Luigi084-2/SectorRig";

enum class Platform { Windows, Linux, MacOS };

struct Version {
    int major = -1, minor = 0, patch = 0;
    bool valid() const { return major >= 0; }
    int compare(const Version& o) const;   // <0, 0, >0
    QString toString() const;
};

// "v0.0.14", "0.0.14", "v0.0.14-alpha" -> 0.0.14; invalid otherwise.
Version parseVersion(const QString& text);

struct ReleaseInfo {
    Version version;
    QString tag;
    QString title;
    QString notes;          // release notes (markdown)
    QString pageUrl;        // web page of the release
    QString assetName;      // file for this platform (empty when absent)
    QString assetUrl;
    qint64 assetSize = 0;
};

// Parses the answer of the GitHub API "releases/latest". False (and a message) when unreadable.
bool parseRelease(const QByteArray& json, Platform platform, ReleaseInfo& out, QString* error = nullptr);

// True when "remote" is newer than "local".
inline bool isNewer(const Version& remote, const Version& local) { return remote.valid() && remote.compare(local) > 0; }

} // namespace rt::core
