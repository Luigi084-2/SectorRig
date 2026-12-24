// SPDX-License-Identifier: GPL-3.0-or-later
#include "UpdateInfo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace rt::core {

int Version::compare(const Version& o) const {
    if (major != o.major) return major < o.major ? -1 : 1;
    if (minor != o.minor) return minor < o.minor ? -1 : 1;
    if (patch != o.patch) return patch < o.patch ? -1 : 1;
    return 0;
}

QString Version::toString() const { return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch); }

Version parseVersion(const QString& text) {
    static const QRegularExpression re(QStringLiteral("^\\s*[vV]?(\\d+)\\.(\\d+)\\.(\\d+)(?:[-+ ].*)?$"));
    const auto m = re.match(text);
    Version v;
    if (!m.hasMatch()) return v;
    v.major = m.captured(1).toInt();
    v.minor = m.captured(2).toInt();
    v.patch = m.captured(3).toInt();
    return v;
}

bool parseRelease(const QByteArray& json, Platform platform, ReleaseInfo& out, QString* error) {
    auto fail = [&](const QString& m) {
        if (error) *error = m;
        return false;
    };
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (!doc.isObject()) return fail(QStringLiteral("unreadable answer (%1)").arg(pe.errorString()));
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("draft")).toBool()) return fail(QStringLiteral("draft release"));
    ReleaseInfo r;
    r.tag = o.value(QStringLiteral("tag_name")).toString();
    r.version = parseVersion(r.tag);
    if (!r.version.valid()) return fail(QStringLiteral("unreadable version number: \"%1\"").arg(r.tag));
    r.title = o.value(QStringLiteral("name")).toString(r.tag);
    r.notes = o.value(QStringLiteral("body")).toString();
    r.pageUrl = o.value(QStringLiteral("html_url")).toString();
    for (const QJsonValue& a : o.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject ao = a.toObject();
        const QString name = ao.value(QStringLiteral("name")).toString();
        bool match = false, instead = false;       // INSTEAD: while the right one is missing
        switch (platform) {
        case Platform::Windows:
            match = name.startsWith(QStringLiteral("SectorRig-Setup-"), Qt::CaseInsensitive) && name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive);
            break;
        case Platform::Linux: match = name.endsWith(QStringLiteral("-x86_64.AppImage")); break;
        case Platform::MacOS:
            instead = name.endsWith(QStringLiteral("-macos-intel.dmg"), Qt::CaseInsensitive);     // Rosetta 2 runs it too
            match = instead || name.endsWith(QStringLiteral("-macos-universal.dmg"), Qt::CaseInsensitive);
            break;
        }
        if (!match || (instead && !r.assetName.isEmpty())) continue;
        r.assetName = name;
        r.assetUrl = ao.value(QStringLiteral("browser_download_url")).toString();
        r.assetSize = static_cast<qint64>(ao.value(QStringLiteral("size")).toDouble());
        if (!instead) break;
    }
    out = r;
    return true;
}

} // namespace rt::core
