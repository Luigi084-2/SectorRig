// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QBuffer>
#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QIODevice>
#include <QString>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// What the pages of the album and of the vinyls share.

inline QString minutes(double s) { const auto n = static_cast<long long>(std::max(0.0, s)); return QStringLiteral("%1:%2").arg(n / 60).arg(n % 60, 2, 10, QLatin1Char('0')); }

inline QString safeName(QString name) {                    // of a file, for every system
    for (QChar& c : name) if (QStringLiteral("<>:\"/\\|?*").contains(c) || c.unicode() < 32) c = QLatin1Char('_');
    name = name.trimmed().left(100);
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) name.chop(1);
    return name;
}

// A cover for the files: as it is when it is small enough, else 1400 across.
inline std::vector<uint8_t> coverFrom(const std::string& path, std::string& type) {
    if (path.empty()) return {};
    QFile f(QString::fromStdString(path));
    QByteArray b;
    if (f.open(QIODevice::ReadOnly)) b = f.readAll();
    type = b.startsWith("\x89PNG") ? "image/png" : "image/jpeg";
    if (b.size() > 2'000'000) {
        const QImage i = QImage::fromData(b);
        QBuffer out;
        out.open(QIODevice::WriteOnly);
        if (!i.isNull() && i.scaled(1400, 1400, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(&out, "JPEG", 92)) { b = out.data(); type = "image/jpeg"; }
    }
    return {b.begin(), b.end()};
}
